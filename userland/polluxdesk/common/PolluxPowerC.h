#pragma once

// Power management primitives shared by the C compositor and the C++ desktop.
//
// This header deliberately uses only C types: the compositor is plain C and
// has to answer "is the charger plugged in?" on its one-second idle timer,
// while the shell and the settings app need the same ACPI readings and the
// same doorbell to the root helper.  Keeping one copy means a machine cannot
// end up with the compositor thinking it is on AC while the menu bar says it
// is on battery.
//
// Two independent pieces live here:
//
//   * ACPI readings, straight from sysctl.  No fork, no popen, and therefore
//     safe to call from the compositor's event loop every second.
//   * the pollux-powerd request FIFO.  The daemon is the only component that
//     runs as root; this side only formats one line and writes it.
//
// The daemon protocol is intentionally tiny:
//
//     <token>|<op>|<arg>\n
//
// with op one of ping, suspend, hibernate, shutdown.  The token is echoed in
// <dir>/status so a caller can match an answer, although the desktop normally
// fires and forgets -- the machine is about to stop running its event loop.

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <time.h>
#include <unistd.h>

#ifdef __cplusplus
extern "C" {
#endif

// ---------------------------------------------------------------------------
// ACPI readings
// ---------------------------------------------------------------------------
// Returns 1 and stores the integer when the sysctl exists, 0 otherwise.  A
// desktop with no battery simply has no hw.acpi.battery.* nodes, and that is a
// normal answer, not an error.
static inline int pollux_acpi_int(const char *name, int *value)
{
	int v = 0;
	size_t len = sizeof(v);
	if (sysctlbyname(name, &v, &len, NULL, 0) != 0 || len != sizeof(v)) {
		return 0;
	}
	if (value != NULL) {
		*value = v;
	}
	return 1;
}

// 1 = AC adapter connected, 0 = on battery, -1 = unknown (no ACPI battery or
// the sysctl is unavailable).
static inline int pollux_acpi_acline(void)
{
	int value = 0;
	if (!pollux_acpi_int("hw.acpi.acline", &value)) {
		return -1;
	}
	return value != 0 ? 1 : 0;
}

// Remaining charge in percent, or -1 when the machine has no battery.
static inline int pollux_acpi_battery_life(void)
{
	int value = 0;
	if (!pollux_acpi_int("hw.acpi.battery.life", &value)) {
		return -1;
	}
	if (value < 0 || value > 100) {
		return -1;
	}
	return value;
}

// Remaining time in minutes; FreeBSD reports -1 for "calculating" and 0 for
// "unknown", so callers should treat anything <= 0 as unavailable.
static inline int pollux_acpi_battery_time(void)
{
	int value = 0;
	if (!pollux_acpi_int("hw.acpi.battery.time", &value)) {
		return -1;
	}
	return value;
}

// FreeBSD's bitmask (see sys/dev/acpica/acpiio.h):
//   0x01 discharging, 0x02 charging, 0x04 critical, 0 high/full.
static inline int pollux_acpi_battery_state(void)
{
	int value = 0;
	if (!pollux_acpi_int("hw.acpi.battery.state", &value)) {
		return 0;
	}
	return value;
}

// True when hw.acpi.supported_sleep_state contains "S<state>".
static inline int pollux_acpi_sleep_state_supported(int state)
{
	char supported[64];
	size_t len = sizeof(supported) - 1;
	char needle[8];
	if (sysctlbyname("hw.acpi.supported_sleep_state", supported, &len,
			NULL, 0) != 0) {
		return 0;
	}
	supported[len < sizeof(supported) ? len : sizeof(supported) - 1] = '\0';
	snprintf(needle, sizeof(needle), "S%d", state);
	return strstr(supported, needle) != NULL;
}

// ---------------------------------------------------------------------------
// pollux-powerd client
// ---------------------------------------------------------------------------
static inline const char *pollux_power_dir(void)
{
	const char *dir = getenv("POLLUX_POWERD_DIR");
	return (dir != NULL && dir[0] != '\0') ? dir : "/var/run/pollux-powerd";
}

static inline int pollux_power_path(char *out, size_t size, const char *leaf)
{
	const int n = snprintf(out, size, "%s/%s", pollux_power_dir(), leaf);
	return n > 0 && (size_t)n < size;
}

// The service advertises itself by publishing the FIFO.  A stale FIFO left by
// a crashed daemon still passes this check, but then the write below fails and
// the caller reports the same "not running" condition.
static inline int pollux_power_service_running(void)
{
	char path[256];
	struct stat st;
	if (!pollux_power_path(path, sizeof(path), "request")) {
		return 0;
	}
	return stat(path, &st) == 0 && S_ISFIFO(st.st_mode);
}

// Send one request.  Returns 1 when the whole line reached the daemon and 0
// when it is not running (or the FIFO disappeared between the retries).  The
// token is optional; when given it is filled with what the daemon will echo.
static inline int pollux_power_send(const char *op, const char *arg,
	char *token, size_t token_size)
{
	char local_token[64];
	char path[256];
	char line[512];
	char *out_token = token;
	size_t out_size = token_size;

	if (out_token == NULL || out_size == 0) {
		out_token = local_token;
		out_size = sizeof(local_token);
	}
	out_token[0] = '\0';

	if (op == NULL || op[0] == '\0') {
		return 0;
	}
	if (arg == NULL) {
		arg = "";
	}

	snprintf(out_token, out_size, "%ld.%lld.%u",
		(long)getpid(), (long long)time(NULL),
		(unsigned)time(NULL) ^ (unsigned)getpid());
	const int length = snprintf(line, sizeof(line), "%s|%s|%s\n",
		out_token, op, arg);
	if (length <= 0 || (size_t)length >= sizeof(line)) {
		return 0;
	}
	if (!pollux_power_path(path, sizeof(path), "request")) {
		return 0;
	}

	// The daemon keeps the read end open read-write, so a reader is normally
	// present and the first attempt succeeds.  The retries cover the instant
	// while the service is being restarted, and are short enough not to
	// stall the compositor's event loop for a noticeable time.
	int fd = -1;
	for (int attempt = 0; attempt < 3 && fd < 0; ++attempt) {
		fd = open(path, O_WRONLY | O_NONBLOCK);
		if (fd < 0) {
			struct timespec pause = { 0, 10000000 };   // 10 ms
			nanosleep(&pause, NULL);
		}
	}
	if (fd < 0) {
		return 0;
	}

	const char *p = line;
	size_t left = (size_t)length;
	while (left > 0) {
		const ssize_t written = write(fd, p, left);
		if (written <= 0) {
			close(fd);
			return 0;
		}
		p += written;
		left -= (size_t)written;
	}
	close(fd);
	return 1;
}

static inline int pollux_power_request(const char *op)
{
	return pollux_power_send(op, "", NULL, 0);
}

#ifdef __cplusplus
}   // extern "C"
#endif
