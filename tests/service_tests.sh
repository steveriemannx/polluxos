#!/bin/sh
# Portable integration tests for the two privileged desktop services. Mock
# commands are injected through the documented POLLUX_* override variables,
# so these tests never suspend, shut down, set the clock or edit the host.
set -eu

ROOT="$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)"
POWERD="$ROOT/overlay/usr/local/sbin/pollux-powerd"
TIMED="$ROOT/overlay/usr/local/sbin/pollux-timed"
TMP="$(mktemp -d "${TMPDIR:-/tmp}/pollux-service-tests.XXXXXX")"
pids=""

cleanup() {
    for pid in $pids; do
        kill "$pid" 2>/dev/null || true
        wait "$pid" 2>/dev/null || true
    done
    rm -rf "$TMP"
}
trap cleanup EXIT INT TERM HUP

fail() {
    echo "FAIL: $*" >&2
    exit 1
}

start_service() {
    # $1 = script, remaining args are environment assignments handled by caller.
    "$1" &
    pid=$!
    pids="$pids $pid"
    LAST_PID=$pid
}

wait_for_path() {
    path="$1"
    waited=0
    while [ ! -e "$path" ] && [ "$waited" -lt 100 ]; do
        sleep 0.05
        waited=$((waited + 1))
    done
    [ -e "$path" ] || fail "timed out waiting for $path"
}

send_request() {
    fifo="$1"
    line="$2"
    printf '%s\n' "$line" > "$fifo"
}

wait_answer() {
    status="$1"
    token="$2"
    waited=0
    while [ "$waited" -lt 100 ]; do
        if [ -f "$status" ]; then
            answer="$(grep "^$token|" "$status" 2>/dev/null | head -1 || true)"
            if [ -n "$answer" ]; then
                printf '%s\n' "$answer"
                return 0
            fi
        fi
        sleep 0.05
        waited=$((waited + 1))
    done
    fail "timed out waiting for answer to $token"
}

expect_prefix() {
    answer="$1"
    prefix="$2"
    case "$answer" in
        "$prefix"*) ;;
        *) fail "expected prefix '$prefix', got '$answer'" ;;
    esac
}

stop_service() {
    pid="$1"
    kill -TERM "$pid" 2>/dev/null || true
    waited=0
    while kill -0 "$pid" 2>/dev/null && [ "$waited" -lt 100 ]; do
        sleep 0.05
        waited=$((waited + 1))
    done
    kill -KILL "$pid" 2>/dev/null || true
    wait "$pid" 2>/dev/null || true
}

mkdir -p "$TMP/bin"
cat > "$TMP/bin/mock-sysctl" <<'MOCK'
#!/bin/sh
case "$*" in
    "-n hw.acpi.supported_sleep_state")
        printf '%s\n' "${MOCK_SLEEP_STATES-S3 S4 S5}"
        ;;
    "-n dev.cpu.0.freq")
        cat "$MOCK_FREQ_STATE" 2>/dev/null || echo 2900
        ;;
    "-n dev.cpu.0.freq_levels")
        echo "2900/3534 1400/1277"
        ;;
    "-n hw.acpi.video.lcd0.brightness")
        cat "$MOCK_BACKLIGHT_STATE" 2>/dev/null || echo 80
        ;;
    dev.cpu.0.freq=*)
        printf '%s\n' "${*#dev.cpu.0.freq=}" > "$MOCK_FREQ_STATE"
        printf '%s\n' "$*" >> "$MOCK_LOG"
        ;;
    hw.acpi.video.lcd0.brightness=*)
        printf '%s\n' "${*#hw.acpi.video.lcd0.brightness=}" > "$MOCK_BACKLIGHT_STATE"
        printf '%s\n' "$*" >> "$MOCK_LOG"
        ;;
esac
exit 0
MOCK
cat > "$TMP/bin/mock-backlight" <<'MOCK'
#!/bin/sh
if [ "$1" = "-q" ]; then
    cat "$MOCK_BACKLIGHT_STATE" 2>/dev/null || echo 80
else
    printf '%s\n' "$1" > "$MOCK_BACKLIGHT_STATE"
    printf 'backlight=%s\n' "$1" >> "$MOCK_LOG"
fi
exit 0
MOCK
cat > "$TMP/bin/mock-acpiconf" <<'MOCK'
#!/bin/sh
printf 'acpiconf %s\n' "$*" >> "$MOCK_LOG"
exit 0
MOCK
cat > "$TMP/bin/mock-shutdown" <<'MOCK'
#!/bin/sh
printf 'shutdown %s\n' "$*" >> "$MOCK_LOG"
exit 0
MOCK
cat > "$TMP/bin/mock-date" <<'MOCK'
#!/bin/sh
printf 'date %s\n' "$*" >> "$MOCK_LOG"
case "$1" in
    -r) printf '209901011200.00\n' ;;
    -u) exit 0 ;;
esac
exit 0
MOCK
cat > "$TMP/bin/mock-sntp" <<'MOCK'
#!/bin/sh
printf 'sntp %s\n' "$*" >> "$MOCK_LOG"
if [ -f "$MOCK_SNTP_FAIL" ]; then
    exit 1
fi
exit 0
MOCK
chmod +x "$TMP/bin"/*

# --- pollux-powerd -------------------------------------------------------
POWER_DIR="$TMP/power"
POWER_LOG="$TMP/power.log"
POWER_FREQ="$TMP/power.freq"
POWER_BRIGHT="$TMP/power.brightness"
mkdir -p "$TMP/power-env"
printf '2900\n' > "$POWER_FREQ"
printf '80\n' > "$POWER_BRIGHT"
export MOCK_LOG="$POWER_LOG" MOCK_FREQ_STATE="$POWER_FREQ" MOCK_BACKLIGHT_STATE="$POWER_BRIGHT"

# Dry-run mode: all fixed operations answer ok without side effects.
POLLUX_POWERD_DIR="$POWER_DIR" \
POLLUX_POWERD_DRY_RUN=1 \
POLLUX_POWERD_SYSCTL="$TMP/bin/mock-sysctl" \
POLLUX_POWERD_BACKLIGHT="$TMP/bin/mock-backlight" \
POLLUX_POWERD_ACPICONF="$TMP/bin/mock-acpiconf" \
POLLUX_POWERD_SHUTDOWN="$TMP/bin/mock-shutdown" \
    "$POWERD" &
POWER_DRY_PID=$!
pids="$pids $POWER_DRY_PID"
wait_for_path "$POWER_DIR/request"
send_request "$POWER_DIR/request" "dry1|ping"
expect_prefix "$(wait_answer "$POWER_DIR/status" dry1)" "dry1|ok|"
send_request "$POWER_DIR/request" "dry2|suspend"
expect_prefix "$(wait_answer "$POWER_DIR/status" dry2)" "dry2|ok|"
send_request "$POWER_DIR/request" "dry3|hibernate"
expect_prefix "$(wait_answer "$POWER_DIR/status" dry3)" "dry3|ok|"
send_request "$POWER_DIR/request" "dry4|shutdown"
expect_prefix "$(wait_answer "$POWER_DIR/status" dry4)" "dry4|ok|"
send_request "$POWER_DIR/request" "dry5|lowpower"
expect_prefix "$(wait_answer "$POWER_DIR/status" dry5)" "dry5|err|"
send_request "$POWER_DIR/request" "dry6|unknown"
expect_prefix "$(wait_answer "$POWER_DIR/status" dry6)" "dry6|err|"
# Malformed requests are ignored: invalid token, long line.
send_request "$POWER_DIR/request" "bad/token|ping"
send_request "$POWER_DIR/request" "$(awk 'BEGIN { for (i = 0; i < 600; i++) printf "x" }')|ping"
send_request "$POWER_DIR/request" "dry7|ping"
expect_prefix "$(wait_answer "$POWER_DIR/status" dry7)" "dry7|ok|"
[ ! -s "$POWER_LOG" ] || fail "dry-run powerd touched system commands"
stop_service "$POWER_DRY_PID"

# Real operations against mock commands.
: > "$POWER_LOG"
printf '80\n' > "$POWER_BRIGHT"
printf '2900\n' > "$POWER_FREQ"
POLLUX_POWERD_DIR="$POWER_DIR" \
POLLUX_POWERD_DRY_RUN=0 \
POLLUX_POWERD_SYSCTL="$TMP/bin/mock-sysctl" \
POLLUX_POWERD_BACKLIGHT="$TMP/bin/mock-backlight" \
POLLUX_POWERD_ACPICONF="$TMP/bin/mock-acpiconf" \
POLLUX_POWERD_SHUTDOWN="$TMP/bin/mock-shutdown" \
    "$POWERD" &
POWER_PID=$!
pids="$pids $POWER_PID"
wait_for_path "$POWER_DIR/request"
send_request "$POWER_DIR/request" "real1|suspend"
expect_prefix "$(wait_answer "$POWER_DIR/status" real1)" "real1|ok|"
send_request "$POWER_DIR/request" "real2|hibernate"
expect_prefix "$(wait_answer "$POWER_DIR/status" real2)" "real2|ok|"
send_request "$POWER_DIR/request" "real3|shutdown"
expect_prefix "$(wait_answer "$POWER_DIR/status" real3)" "real3|ok|"
send_request "$POWER_DIR/request" "real4|lowpower|on"
expect_prefix "$(wait_answer "$POWER_DIR/status" real4)" "real4|ok|"
[ "$(cat "$POWER_BRIGHT")" = "48" ] || fail "lowpower did not lower brightness"
[ "$(cat "$POWER_FREQ")" = "1400" ] || fail "lowpower did not lower CPU frequency"
send_request "$POWER_DIR/request" "real5|lowpower|off"
expect_prefix "$(wait_answer "$POWER_DIR/status" real5)" "real5|ok|"
[ "$(cat "$POWER_BRIGHT")" = "80" ] || fail "lowpower off did not restore brightness"
[ "$(cat "$POWER_FREQ")" = "2900" ] || fail "lowpower off did not restore frequency"
grep -q 'acpiconf -s 3' "$POWER_LOG" || fail "suspend command was not invoked"
grep -q 'shutdown -p now' "$POWER_LOG" || fail "shutdown command was not invoked"
# Low power state is restored on service termination.
send_request "$POWER_DIR/request" "real6|lowpower|on"
expect_prefix "$(wait_answer "$POWER_DIR/status" real6)" "real6|ok|"
stop_service "$POWER_PID"
[ "$(cat "$POWER_BRIGHT")" = "80" ] || fail "SIGTERM did not restore brightness"
[ "$(cat "$POWER_FREQ")" = "2900" ] || fail "SIGTERM did not restore frequency"
pids="$(printf '%s\n' $pids | grep -v "^$POWER_PID$" || true)"

# Unsupported sleep state is reported without invoking acpiconf.
: > "$POWER_LOG"
POLLUX_POWERD_DIR="$POWER_DIR" \
POLLUX_POWERD_DRY_RUN=0 \
POLLUX_POWERD_SYSCTL="$TMP/bin/mock-sysctl" \
POLLUX_POWERD_BACKLIGHT="$TMP/bin/mock-backlight" \
POLLUX_POWERD_ACPICONF="$TMP/bin/mock-acpiconf" \
POLLUX_POWERD_SHUTDOWN="$TMP/bin/mock-shutdown" \
MOCK_SLEEP_STATES="" \
    "$POWERD" &
POWER_NOSLEEP_PID=$!
pids="$pids $POWER_NOSLEEP_PID"
wait_for_path "$POWER_DIR/request"
send_request "$POWER_DIR/request" "nosleep1|suspend"
expect_prefix "$(wait_answer "$POWER_DIR/status" nosleep1)" "nosleep1|err|"
stop_service "$POWER_NOSLEEP_PID"

# --- pollux-timed --------------------------------------------------------
TIMED_DIR="$TMP/timed"
TIMED_LOG="$TMP/timed.log"
ZONE_DIR="$TMP/zoneinfo"
LOCALTIME="$TMP/localtime"
ZONE_DB="$TMP/zoneinfo.db"
SNTP_FAIL="$TMP/sntp.fail"
mkdir -p "$ZONE_DIR/Asia"
printf 'TZIF-mock\n' > "$ZONE_DIR/Asia/Shanghai"
export MOCK_LOG="$TIMED_LOG" MOCK_SNTP_FAIL="$SNTP_FAIL"

POLLUX_TIMED_DIR="$TIMED_DIR" \
POLLUX_TIMED_ZONEINFO="$ZONE_DIR" \
POLLUX_TIMED_LOCALTIME="$LOCALTIME" \
POLLUX_TIMED_ZONEINFO_DB="$ZONE_DB" \
POLLUX_TIMED_DATE="$TMP/bin/mock-date" \
POLLUX_TIMED_SNTP="$TMP/bin/mock-sntp" \
    "$TIMED" &
TIMED_PID=$!
pids="$pids $TIMED_PID"
wait_for_path "$TIMED_DIR/request"
send_request "$TIMED_DIR/request" "time1|ping"
expect_prefix "$(wait_answer "$TIMED_DIR/status" time1)" "time1|ok|"
send_request "$TIMED_DIR/request" "time2|set|946684800"
expect_prefix "$(wait_answer "$TIMED_DIR/status" time2)" "time2|ok|"
grep -q 'date -u 209901011200.00' "$TIMED_LOG" || fail "set clock did not call date"
send_request "$TIMED_DIR/request" "time3|set|946684799"
expect_prefix "$(wait_answer "$TIMED_DIR/status" time3)" "time3|err|"
send_request "$TIMED_DIR/request" "time4|set|abc"
expect_prefix "$(wait_answer "$TIMED_DIR/status" time4)" "time4|err|"
send_request "$TIMED_DIR/request" "time5|zone|Asia/Shanghai"
expect_prefix "$(wait_answer "$TIMED_DIR/status" time5)" "time5|ok|"
[ "$(cat "$LOCALTIME")" = "TZIF-mock" ] || fail "zone file was not installed"
[ "$(cat "$ZONE_DB")" = "Asia/Shanghai" ] || fail "zone database was not updated"
send_request "$TIMED_DIR/request" "time6|zone|../etc/passwd"
expect_prefix "$(wait_answer "$TIMED_DIR/status" time6)" "time6|err|"
send_request "$TIMED_DIR/request" "time7|zone|NoSuch/Zone"
expect_prefix "$(wait_answer "$TIMED_DIR/status" time7)" "time7|err|"
send_request "$TIMED_DIR/request" "time8|ntp"
expect_prefix "$(wait_answer "$TIMED_DIR/status" time8)" "time8|ok|"
: > "$SNTP_FAIL"
send_request "$TIMED_DIR/request" "time9|ntp"
expect_prefix "$(wait_answer "$TIMED_DIR/status" time9)" "time9|err|"
send_request "$TIMED_DIR/request" "time10|unknown"
expect_prefix "$(wait_answer "$TIMED_DIR/status" time10)" "time10|err|"
send_request "$TIMED_DIR/request" "bad/token|ping"
send_request "$TIMED_DIR/request" "time11|ping"
expect_prefix "$(wait_answer "$TIMED_DIR/status" time11)" "time11|ok|"
stop_service "$TIMED_PID"

echo "service tests passed"
