#include "WifiData.h"

#include "PolluxSettings.h"

#include <dirent.h>
#include <poll.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>

namespace wifi {
namespace {

const char* kWpaCli = "/usr/sbin/wpa_cli";

// How long a scan is given to report back.  A full sweep of 2.4 GHz plus
// 5 GHz takes a couple of seconds; a daemon that never answers at all has to
// be given up on rather than leave the window saying "正在扫描…" forever.
const int kScanWaitMs = 8000;

std::string Trim(const std::string& text)
{
    const size_t begin = text.find_first_not_of(" \t\r\n");
    if (begin == std::string::npos) {
        return std::string();
    }
    const size_t end = text.find_last_not_of(" \t\r\n");
    return text.substr(begin, end - begin + 1);
}

/** The reply to our command, picked out of everything wpa_cli printed.
 *
 *  Interactive wpa_cli introduces itself first -- version, copyright, licence,
 *  "Interactive mode" -- and echoes every command back after a "> " prompt, so
 *  its output is <banner> "> <command>" <reply> "> quit" ...  The reply is
 *  what sits between the first prompt and the next one.
 *
 *  It has to be read that way round.  Taking everything but the prompts (which
 *  is what this did) leaves the banner glued to the front of the answer, so
 *  "did it say OK?" was never true and every command looked like a failure --
 *  the window said "无法连接: wpa_cli v2.10", which is the version line being
 *  reported as the reason.  Reading between the prompts also drops the echoed
 *  command, which matters for the one command that carries a password.
 */
std::string ReplyFrom(const std::string& raw)
{
    std::string out;
    bool sawPrompt = false;
    bool inReply = false;
    size_t start = 0;
    while (start <= raw.size()) {
        size_t end = raw.find('\n', start);
        if (end == std::string::npos) {
            end = raw.size();
        }
        const std::string line = Trim(raw.substr(start, end - start));
        start = end + 1;

        // A prompt is ">" on its own, or "> " with the command echoed after
        // it.  The trailing prompt ends with carriage returns, hence the trim.
        const bool prompt = !line.empty() && line[0] == '>' &&
                            (line.size() == 1 || line[1] == ' ');
        if (prompt) {
            if (inReply) {
                break;      // the reply ended where the next prompt began
            }
            inReply = true; // this is the prompt our command was typed at
            sawPrompt = true;
            continue;
        }
        if (!inReply) {
            continue;       // still the banner
        }
        if (!out.empty()) {
            out += '\n';
        }
        out += line;
    }
    if (!sawPrompt) {
        // No prompts at all, so this is not the interactive wpa_cli the rest
        // of this assumes: take its output as the reply rather than inventing
        // a failure out of it.
        return Trim(raw);
    }
    return out;
}

// The scan listing is column-aligned under a header, and an SSID may contain
// spaces, so the columns are located from the header once and sliced by
// position rather than split on whitespace.
struct ScanColumns
{
    size_t ssid = 0, bssid = 0, chan = 0, rate = 0, signal = 0, caps = 0;
    bool valid = false;
};

ScanColumns FindScanColumns(const std::string& header)
{
    ScanColumns columns;
    const char* names[] = { "SSID", "BSSID", "CHAN", "RATE", "S:N", "CAPS" };
    size_t* targets[] = { &columns.ssid, &columns.bssid, &columns.chan,
                          &columns.rate, &columns.signal, &columns.caps };
    for (int i = 0; i < 6; ++i) {
        const size_t at = header.find(names[i]);
        if (at == std::string::npos) {
            return columns;
        }
        *targets[i] = at;
    }
    columns.valid = columns.ssid < columns.bssid && columns.bssid < columns.chan &&
                    columns.chan < columns.rate && columns.rate < columns.signal &&
                    columns.signal < columns.caps;
    return columns;
}

std::string Slice(const std::string& line, size_t from, size_t to)
{
    if (from >= line.size()) {
        return std::string();
    }
    if (to == std::string::npos || to > line.size()) {
        to = line.size();
    }
    return Trim(line.substr(from, to - from));
}

/** RSN is WPA2, and WPA3 announces itself by name in the capabilities.
 *
 *  Two listings feed this: net80211's (`list scan`), which prints "RSN" and
 *  "EP" in its CAPS column, and wpa_supplicant's (`scan_results`), which
 *  prints "[WPA2-PSK-CCMP][ESS]" and "[WEP]" in its flags column.  WPA2 has to
 *  be looked for before WPA, or every WPA2 network would be called WPA. */
std::string SecurityName(const std::string& caps)
{
    if (caps.find("SAE") != std::string::npos) {
        return "WPA3";
    }
    if (caps.find("RSN") != std::string::npos ||
        caps.find("WPA2") != std::string::npos) {
        return "WPA2";
    }
    if (caps.find("WPA") != std::string::npos) {
        return "WPA";
    }
    if (caps.find("WEP") != std::string::npos ||
        caps.find("EP") != std::string::npos ||
        caps.find("PRIVACY") != std::string::npos) {
        return "WEP";
    }
    return "开放";
}

bool IsSecured(const std::string& security)
{
    return security != "开放";
}

void SplitWhitespace(const std::string& text, std::vector<std::string>& out)
{
    size_t at = 0;
    while (at < text.size()) {
        while (at < text.size() && (text[at] == ' ' || text[at] == '\t')) {
            ++at;
        }
        size_t end = at;
        while (end < text.size() && text[end] != ' ' && text[end] != '\t') {
            ++end;
        }
        if (end > at) {
            out.push_back(text.substr(at, end - at));
        }
        at = end;
    }
}

/** Keep one row per SSID, the one with the strongest signal.
 *
 *  The same name can be advertised by several access points (a mesh, or a
 *  router with one radio per band), and the window has one line to give it.
 */
void AddNetwork(std::vector<Network>& out, const Network& network)
{
    for (Network& existing : out) {
        if (existing.ssid == network.ssid) {
            if (network.signalDbm > existing.signalDbm) {
                existing = network;
            }
            return;
        }
    }
    out.push_back(network);
}

/** The channel a scan result's frequency is on.
 *
 *  wpa_supplicant reports MHz, net80211 reports a channel number, and the
 *  window shows the latter.  Each band counts from its own base: 2.4 GHz in
 *  5 MHz steps from 2407 (channel 14 sits alone at 2484), 5 GHz from 5000,
 *  and 6 GHz from 5950.
 */
int ChannelFromFrequency(int mhz)
{
    if (mhz == 2484) {
        return 14;
    }
    if (mhz >= 2412 && mhz <= 2472) {
        return (mhz - 2407) / 5;
    }
    if (mhz >= 5000 && mhz <= 5895) {
        return (mhz - 5000) / 5;
    }
    if (mhz >= 5955 && mhz <= 7115) {
        return (mhz - 5950) / 5;
    }
    return 0;
}

/** One row of `wpa_cli scan_results`.
 *
 *  The listing is tab-separated -- BSSID, frequency, signal, flags, SSID --
 *  under a heading, and the SSID comes last precisely so it may contain
 *  spaces.  Only the heading tells the rows apart from the rest of wpa_cli's
 *  chatter, so the rows are read after it and stop at the next prompt.
 *
 *  Returns false when there is no heading at all, which is wpa_cli saying
 *  something else (an error, or an interface with no control socket) rather
 *  than "no networks in range".
 */
bool ParseWpaScanResults(const std::string& listing, std::vector<Network>& out)
{
    bool sawHeading = false;
    size_t start = 0;
    while (start < listing.size()) {
        size_t end = listing.find('\n', start);
        if (end == std::string::npos) {
            end = listing.size();
        }
        const std::string line = listing.substr(start, end - start);
        start = end + 1;

        if (!sawHeading) {
            if (line.find("bssid / frequency / signal level / flags / ssid") !=
                std::string::npos) {
                sawHeading = true;
            }
            continue;
        }
        // The listing ends where wpa_cli asks for the next command.
        if (!line.empty() && line[0] == '>') {
            break;
        }

        std::vector<std::string> fields;
        size_t at = 0;
        while (true) {
            const size_t tab = line.find('\t', at);
            if (tab == std::string::npos) {
                fields.push_back(line.substr(at));
                break;
            }
            fields.push_back(line.substr(at, tab - at));
            at = tab + 1;
        }
        if (fields.size() < 5) {
            continue;
        }

        Network network;
        network.bssid = Trim(fields[0]);
        if (network.bssid.empty()) {
            continue;
        }
        network.channel = ChannelFromFrequency(std::atoi(fields[1].c_str()));
        network.signalDbm = std::atoi(fields[2].c_str());
        network.security = SecurityName(fields[3]);
        network.secured = IsSecured(network.security);

        // Only the first four tabs are separators; what follows is the name.
        network.ssid = fields[4];
        for (size_t i = 5; i < fields.size(); ++i) {
            network.ssid += '\t';
            network.ssid += fields[i];
        }
        if (network.ssid.empty()) {
            continue;   // a hidden network has no name to show or join
        }

        AddNetwork(out, network);
    }
    return sawHeading;
}

/** Read a `ifconfig <iface> list scan` listing.
 *
 *  This is net80211's cache, not a scan: see Wifi::Scan().  It is the only
 *  listing available on a machine whose wpa_supplicant has no control
 *  interface, so it still has to be read correctly.
 *
 *  The listing is column-aligned under a header, and an SSID may contain
 *  spaces, so the columns are located from the header once and sliced by
 *  position rather than split on whitespace.
 */
void ParseIfconfigScan(const std::string& listing, std::vector<Network>& out)
{
    size_t start = 0;
    ScanColumns columns;
    while (start < listing.size()) {
        size_t end = listing.find('\n', start);
        if (end == std::string::npos) {
            end = listing.size();
        }
        const std::string line = listing.substr(start, end - start);
        start = end + 1;

        if (line.find("SSID/MESH ID") != std::string::npos) {
            columns = FindScanColumns(line);
            continue;
        }
        if (!columns.valid || line.empty()) {
            continue;
        }

        Network network;
        network.ssid = Slice(line, columns.ssid, columns.bssid);
        if (network.ssid.empty()) {
            continue;   // a hidden network has no name to show or join
        }

        // Everything after the SSID column is whitespace-separated and none
        // of it contains a space: bssid, channel, rate, signal:noise, the
        // beacon interval, then the capability flags.  These are read as
        // fields rather than by the header's columns because the columns do
        // not actually line up -- the signal value sits two characters left
        // of its heading, and slicing there produced "-96" for a signal of
        // -50.
        std::vector<std::string> fields;
        SplitWhitespace(line.substr(columns.bssid), fields);
        if (fields.size() < 5) {
            continue;
        }
        network.bssid = fields[0];
        network.channel = std::atoi(fields[1].c_str());
        const size_t colon = fields[3].find(':');
        network.signalDbm = std::atoi(fields[3].substr(0, colon).c_str());

        std::string caps;
        for (size_t i = 5; i < fields.size(); ++i) {
            caps += fields[i];
            caps += ' ';
        }
        network.security = SecurityName(caps);
        network.secured = IsSecured(network.security);

        AddNetwork(out, network);
    }
}

/** Read from @p fd until @p done says the output is complete, or time is up.
 *
 *  wpa_cli reports the end of a scan as an asynchronous event, so reading
 *  until end-of-file would either miss it (the file only ends at quit) or
 *  hang when the daemon has nothing to say.  The deadline is what turns "the
 *  scan never finished" into an answer the window can show.
 */
template <typename Done>
bool ReadUntil(int fd, std::string& text, int timeoutMs, Done done)
{
    struct timespec began;
    ::clock_gettime(CLOCK_MONOTONIC, &began);

    char buffer[512];
    while (true) {
        struct timespec now;
        ::clock_gettime(CLOCK_MONOTONIC, &now);
        const long elapsed =
            static_cast<long>(now.tv_sec - began.tv_sec) * 1000 +
            (now.tv_nsec - began.tv_nsec) / 1000000;
        const int remaining = timeoutMs - static_cast<int>(elapsed);
        if (remaining <= 0) {
            return done(text);
        }

        struct pollfd pfd;
        pfd.fd = fd;
        pfd.events = POLLIN;
        pfd.revents = 0;
        const int ready = ::poll(&pfd, 1, remaining);
        if (ready < 0) {
            if (errno == EINTR) {
                continue;
            }
            return false;
        }
        if (ready == 0) {
            return done(text);
        }

        const ssize_t count = ::read(fd, buffer, sizeof(buffer));
        if (count <= 0) {
            return done(text);
        }
        text.append(buffer, static_cast<size_t>(count));
        if (done(text)) {
            return true;
        }
    }
}

/** Write a whole command to the child without dying of SIGPIPE.
 *
 *  wpa_cli is short-lived: when it has stopped (or never started), the write
 *  end of its pipe has no reader and `write` raises SIGPIPE, whose default
 *  action would take the desktop down with it.  A failed write is just the
 *  child saying it is gone; the read side then reports that.
 */
void WriteCommand(int fd, const std::string& command)
{
    struct sigaction ignore;
    struct sigaction previous;
    std::memset(&ignore, 0, sizeof(ignore));
    ignore.sa_handler = SIG_IGN;
    ::sigemptyset(&ignore.sa_mask);
    ::sigaction(SIGPIPE, &ignore, &previous);

    size_t written = 0;
    while (written < command.size()) {
        const ssize_t count =
            ::write(fd, command.data() + written, command.size() - written);
        if (count < 0) {
            if (errno == EINTR) {
                continue;
            }
            break;
        }
        written += static_cast<size_t>(count);
    }

    ::sigaction(SIGPIPE, &previous, nullptr);
}

}  // namespace

std::string QuoteWpaValue(const std::string& value)
{
    // wpa_cli's own parser reads these, not a shell, but it understands the
    // same backslash escapes inside double quotes.
    std::string quoted = "\"";
    for (char ch : value) {
        if (ch == '"' || ch == '\\') {
            quoted += '\\';
        }
        quoted += ch;
    }
    quoted += '"';
    return quoted;
}

namespace {

// True when some line of the listing starts with @p prefix once its leading
// whitespace is skipped.  `ifconfig` prints one field per line, and an SSID
// may contain spaces, so the fields have to be matched line by line: a
// network called "inet 10.0.0.1" would otherwise read as an address.
bool HasFieldLine(const std::string& listing, const char* prefix)
{
    const size_t length = std::strlen(prefix);
    size_t start = 0;
    while (start < listing.size()) {
        size_t end = listing.find('\n', start);
        if (end == std::string::npos) {
            end = listing.size();
        }
        size_t at = start;
        while (at < end && (listing[at] == '\t' || listing[at] == ' ')) {
            ++at;
        }
        if (end - at >= length && listing.compare(at, length, prefix) == 0) {
            return true;
        }
        start = end + 1;
    }
    return false;
}

}  // namespace

bool LinkUpFromIfconfig(const std::string& ifconfigListing)
{
    // FreeBSD's net80211 prints "status: associated" while the station is on
    // an access point, and every IPv4 address as "inet <address> ...".  Both
    // have to be there:
    //
    //   - associated without an address is the gap between the handshake and
    //     DHCP, which is exactly the state a boot that never finished joining
    //     sits in;
    //   - an address with no association is stale, which happens after the
    //     access point goes away -- the interface keeps its old inet line
    //     until dhclient gives it up.
    //
    // "inet " does not match "inet6 ", so a link-local IPv6 address alone
    // does not count as reachable.
    return HasFieldLine(ifconfigListing, "status: associated") &&
           HasFieldLine(ifconfigListing, "inet ");
}

bool Wifi::LinkUp()
{
    if (m_interface.empty()) {
        return false;
    }
    if (m_external) {
        // This interface lives behind a control socket rather than in the
        // host's ifconfig list.  wpa_supplicant reports state=COMPLETED and
        // the DHCP address; that is the same question the native path asks.
        Status status;
        ReadStatus(status);
        return status.connected;
    }
    return LinkUpFromIfconfig(
        pollux::Run(("ifconfig " + m_interface + " 2>/dev/null").c_str()));
}

Wifi::Wifi()
{
    // The first wireless interface.  A machine can have more than one; the
    // window is about the one that is up, which is the first the system
    // listed.
    const std::string interfaces = pollux::Run("ifconfig -l");
    size_t start = 0;
    while (start < interfaces.size()) {
        size_t end = interfaces.find_first_of(" \t\n", start);
        if (end == std::string::npos) {
            end = interfaces.size();
        }
        const std::string name = interfaces.substr(start, end - start);
        if (name.compare(0, 4, "wlan") == 0) {
            m_interface = name;
            break;
        }
        start = end + 1;
    }
    if (m_interface.empty()) {
        // No native wlan(4) interface.  Some setups (e.g. Wifibox) expose the
        // radio only through an external wpa_supplicant control socket in
        // /var/run/wpa_supplicant.  Use such a socket when its interface is
        // not present in the host's ifconfig list; this is not tied to one
        // interface name or to Wifibox being installed.
        DIR *dir = ::opendir("/var/run/wpa_supplicant");
        if (dir != nullptr) {
            struct dirent *entry;
            while ((entry = ::readdir(dir)) != nullptr) {
                const std::string name = entry->d_name;
                if (name.empty() || name.compare(0, 8, "p2p-dev-") == 0) {
                    continue;
                }
                const std::string path = "/var/run/wpa_supplicant/" + name;
                struct stat info;
                if (::stat(path.c_str(), &info) != 0 ||
                    !S_ISSOCK(info.st_mode) ||
                    ::access(path.c_str(), R_OK | W_OK) != 0) {
                    continue;
                }
                m_interface = name;
                m_external = true;
                break;
            }
            ::closedir(dir);
        }
    }
}

bool Wifi::ControlSocketExists() const
{
    if (m_interface.empty()) {
        return false;
    }
    const std::string path = "/var/run/wpa_supplicant/" + m_interface;
    struct stat info;
    return ::stat(path.c_str(), &info) == 0 && S_ISSOCK(info.st_mode);
}

bool Wifi::HaveControlInterface() const
{
    if (!ControlSocketExists()) {
        return false;
    }
    // The socket exists; whether this user may use it is a permission
    // question, and that is what a failed command reports.
    const std::string path = "/var/run/wpa_supplicant/" + m_interface;
    return ::access(path.c_str(), R_OK | W_OK) == 0;
}

bool Wifi::WpaCli(const std::string& command, std::string& response, std::string& error)
{
    response.clear();
    if (m_interface.empty()) {
        error = "没有无线网卡";
        return false;
    }

    int toChild[2] = { -1, -1 };
    int fromChild[2] = { -1, -1 };
    if (::pipe(toChild) != 0 || ::pipe(fromChild) != 0) {
        error = "pipe() 失败";
        return false;
    }

    const pid_t pid = ::fork();
    if (pid < 0) {
        ::close(toChild[0]); ::close(toChild[1]);
        ::close(fromChild[0]); ::close(fromChild[1]);
        error = "fork() 失败";
        return false;
    }
    if (pid == 0) {
        ::dup2(toChild[0], STDIN_FILENO);
        ::dup2(fromChild[1], STDOUT_FILENO);
        ::dup2(fromChild[1], STDERR_FILENO);
        ::close(toChild[0]); ::close(toChild[1]);
        ::close(fromChild[0]); ::close(fromChild[1]);
        ::execl(kWpaCli, "wpa_cli", "-i", m_interface.c_str(),
                static_cast<char*>(nullptr));
        ::_exit(127);
    }

    ::close(toChild[0]);
    ::close(fromChild[1]);

    // The command goes in on standard input, so a password never shows up in
    // the process table the way it would as an argument.
    WriteCommand(toChild[1], command + "\nquit\n");
    ::close(toChild[1]);

    // Do not let a daemon that is still starting up hold the caller for
    // dozens of seconds.  At boot wpa_supplicant may have created its socket
    // before it can answer; the menu bar paints its first WiFi glyph on a
    // 250 ms tick, so an unbounded wpa_cli read delayed the whole top bar by
    // 20+ seconds while the dock was already visible.
    const int timeoutMs = 800;
    struct timespec began;
    ::clock_gettime(CLOCK_MONOTONIC, &began);
    char buffer[512];
    bool timedOut = false;
    for (;;) {
        struct timespec now;
        ::clock_gettime(CLOCK_MONOTONIC, &now);
        const long elapsed =
            static_cast<long>(now.tv_sec - began.tv_sec) * 1000 +
            (now.tv_nsec - began.tv_nsec) / 1000000;
        const int remaining = timeoutMs - static_cast<int>(elapsed);
        if (remaining <= 0) {
            timedOut = true;
            break;
        }
        struct pollfd pfd;
        pfd.fd = fromChild[0];
        pfd.events = POLLIN;
        pfd.revents = 0;
        const int ready = ::poll(&pfd, 1, remaining);
        if (ready < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (ready == 0) {
            timedOut = true;
            break;
        }
        const ssize_t count = ::read(fromChild[0], buffer, sizeof(buffer));
        if (count <= 0) break;
        response.append(buffer, static_cast<size_t>(count));
    }

    int status = 0;
    if (timedOut) {
        ::kill(pid, SIGKILL);
    }
    ::waitpid(pid, &status, 0);
    ::close(fromChild[0]);

    if (timedOut) {
        error = "wpa_supplicant 响应超时";
        return false;
    }
    response = ReplyFrom(response);
    if (WIFEXITED(status) && WEXITSTATUS(status) == 127) {
        error = "找不到 wpa_cli";
        return false;
    }
    if (response.empty()) {
        error = "wpa_supplicant 没有回应";
        return false;
    }
    return true;
}

bool Wifi::TriggerScan(std::string& error)
{
    if (m_interface.empty()) {
        error = "没有无线网卡";
        return false;
    }

    int toChild[2] = { -1, -1 };
    int fromChild[2] = { -1, -1 };
    if (::pipe(toChild) != 0 || ::pipe(fromChild) != 0) {
        error = "pipe() 失败";
        return false;
    }

    const pid_t pid = ::fork();
    if (pid < 0) {
        ::close(toChild[0]); ::close(toChild[1]);
        ::close(fromChild[0]); ::close(fromChild[1]);
        error = "fork() 失败";
        return false;
    }
    if (pid == 0) {
        ::dup2(toChild[0], STDIN_FILENO);
        ::dup2(fromChild[1], STDOUT_FILENO);
        ::dup2(fromChild[1], STDERR_FILENO);
        ::close(toChild[0]); ::close(toChild[1]);
        ::close(fromChild[0]); ::close(fromChild[1]);
        ::execl(kWpaCli, "wpa_cli", "-i", m_interface.c_str(),
                static_cast<char*>(nullptr));
        ::_exit(127);
    }

    ::close(toChild[0]);
    ::close(fromChild[1]);

    // The one wpa_cli session does both halves of the wait: it sends the
    // request and then stays attached, so the daemon's asynchronous
    // "scan finished" event lands here instead of being missed between two
    // short-lived processes.
    WriteCommand(toChild[1], "scan\n");

    std::string response;
    const bool answered = ReadUntil(fromChild[0], response, kScanWaitMs,
        [](const std::string& text) {
            if (text.find("CTRL-EVENT-SCAN-RESULTS") != std::string::npos) {
                return true;
            }
            // A plain "FAIL" means the request was refused and no event is
            // coming; "FAIL-BUSY" means a scan is already running, whose
            // event is exactly what is being waited for.
            size_t start = 0;
            while (start < text.size()) {
                size_t end = text.find('\n', start);
                if (end == std::string::npos) {
                    end = text.size();
                }
                if (Trim(text.substr(start, end - start)) == "FAIL") {
                    return true;
                }
                start = end + 1;
            }
            return false;
        });

    WriteCommand(toChild[1], "quit\n");
    ::close(toChild[1]);

    char buffer[512];
    ssize_t count = 0;
    while ((count = ::read(fromChild[0], buffer, sizeof(buffer))) > 0) {
    }
    ::close(fromChild[0]);

    int status = 0;
    ::waitpid(pid, &status, 0);

    if (!answered) {
        error = "扫描超时";
        return false;
    }
    return true;
}

int Wifi::FindNetwork(const std::string& ssid)
{
    std::string response, error;
    if (!WpaCli("list_networks", response, error)) {
        return -1;
    }
    size_t start = 0;
    while (start < response.size()) {
        size_t end = response.find('\n', start);
        if (end == std::string::npos) {
            end = response.size();
        }
        const std::string line = response.substr(start, end - start);
        // "id<TAB>ssid<TAB>bssid<TAB>flags"; the first line is a heading.
        const size_t firstTab = line.find('\t');
        const size_t secondTab = firstTab == std::string::npos
                                     ? std::string::npos
                                     : line.find('\t', firstTab + 1);
        if (firstTab != std::string::npos && secondTab != std::string::npos) {
            const std::string idText = line.substr(0, firstTab);
            const std::string name = line.substr(firstTab + 1, secondTab - firstTab - 1);
            if (name == ssid && !idText.empty() &&
                idText.find_first_not_of("0123456789") == std::string::npos) {
                return std::atoi(idText.c_str());
            }
        }
        start = end + 1;
    }
    return -1;
}

bool Wifi::Scan(std::vector<Network>& out, std::string& error,
                 bool triggerScan)
{
    out.clear();
    if (m_interface.empty()) {
        error = "没有无线网卡";
        return false;
    }

    // Reading `ifconfig <iface> list scan` is not scanning.  That command
    // prints net80211's cache, and filling the cache needs root: ifconfig's
    // own source has the comment "only root can trigger a scan" next to the
    // request it makes for `ifconfig <iface> scan`, and it swallows the
    // refusal.  So the window, running as the desktop user, showed whatever
    // the boot-time association left behind -- usually the one access point
    // the machine is on, and nothing at all after a disconnect -- however
    // often 重新扫描 was pressed.
    //
    // wpa_supplicant owns the radio and runs as root, so asking it is the way
    // a plain user gets a real scan.  Its results are also the ones that
    // matter, since it is what will do the joining.
    bool listed = false;
    if (HaveControlInterface()) {
        if (triggerScan) {
            std::string triggerError;
            TriggerScan(triggerError);  // a timeout still leaves the cache to read
        }
        std::string listing, listError;
        if (WpaCli("scan_results", listing, listError)) {
            listed = ParseWpaScanResults(listing, out);
        }
    }

    if (!listed) {
        // No usable control interface, or the daemon would not answer: fall
        // back to net80211's cache.  It may be stale, but it is what this
        // window always used to read, and on a machine that cannot be asked
        // to scan it is still better than an empty list.
        const std::string listing =
            pollux::Run(("ifconfig " + m_interface + " list scan").c_str());
        if (listing.empty()) {
            error = "扫描没有返回结果";
            return false;
        }

        ParseIfconfigScan(listing, out);
    }

    if (out.empty()) {
        error = "没有扫描到网络";
        return false;
    }

    // Mark the saved ones so the window can tell "join" from "update".
    std::string response, listError;
    if (HaveControlInterface() && WpaCli("list_networks", response, listError)) {
        size_t lineStart = 0;
        while (lineStart < response.size()) {
            size_t lineEnd = response.find('\n', lineStart);
            if (lineEnd == std::string::npos) {
                lineEnd = response.size();
            }
            const std::string line = response.substr(lineStart, lineEnd - lineStart);
            const size_t firstTab = line.find('\t');
            const size_t secondTab = firstTab == std::string::npos
                                         ? std::string::npos
                                         : line.find('\t', firstTab + 1);
            if (firstTab != std::string::npos && secondTab != std::string::npos) {
                const std::string name = line.substr(firstTab + 1, secondTab - firstTab - 1);
                for (Network& network : out) {
                    if (network.ssid == name) {
                        network.saved = true;
                        network.networkId = std::atoi(line.substr(0, firstTab).c_str());
                    }
                }
            }
            lineStart = lineEnd + 1;
        }
    }

    // Strongest first, which is the order a person looks for their own network
    // in.
    for (size_t i = 0; i + 1 < out.size(); ++i) {
        for (size_t j = i + 1; j < out.size(); ++j) {
            if (out[j].signalDbm > out[i].signalDbm) {
                std::swap(out[i], out[j]);
            }
        }
    }
    return true;
}

void Wifi::ReadStatus(Status& out)
{
    out = Status();
    out.haveControl = HaveControlInterface();
    out.controlDenied = !out.haveControl && ControlSocketExists();
    if (m_interface.empty()) {
        return;
    }

    std::string config;
    if (!m_external) {
        config = pollux::Run(("ifconfig " + m_interface + " 2>/dev/null").c_str());
    }

    // The association line reads:
    //     ssid Redmi channel 11 (2462 MHz 11g) bssid ...
    const size_t ssidAt = config.find("ssid ");
    if (ssidAt != std::string::npos) {
        const size_t nameAt = ssidAt + 5;
        const size_t nameEnd = config.find(" channel ", nameAt);
        if (nameEnd != std::string::npos) {
            out.ssid = config.substr(nameAt, nameEnd - nameAt);
        }
        const size_t bssidAt = config.find("bssid ", nameAt);
        if (bssidAt != std::string::npos) {
            out.bssid = config.substr(bssidAt + 6, 17);
        }
    }

    const size_t inetAt = config.find("inet ");
    if (inetAt != std::string::npos) {
        const size_t ipAt = inetAt + 5;
        const size_t ipEnd = config.find_first_of(" \t\n", ipAt);
        out.ipAddress = config.substr(ipAt, ipEnd - ipAt);
    }
    out.connected = !out.ssid.empty() && !out.ipAddress.empty();

    if (!out.haveControl) {
        return;
    }

    std::string response, error;
    if (!WpaCli("status", response, error)) {
        return;
    }
    size_t start = 0;
    while (start < response.size()) {
        size_t end = response.find('\n', start);
        if (end == std::string::npos) {
            end = response.size();
        }
        const std::string line = response.substr(start, end - start);
        const size_t equals = line.find('=');
        if (equals != std::string::npos) {
            const std::string key = line.substr(0, equals);
            const std::string value = line.substr(equals + 1);
            if (key == "wpa_state") {
                out.state = value;
            } else if (key == "ssid" && out.ssid.empty()) {
                out.ssid = value;
            } else if (key == "bssid" && out.bssid.empty()) {
                out.bssid = value;
            } else if (key == "ip_address" && out.ipAddress.empty()) {
                out.ipAddress = value;
            }
        }
        start = end + 1;
    }
    if (out.state == "COMPLETED" && !out.ssid.empty() && !out.ipAddress.empty()) {
        out.connected = true;
    }

    std::string signalResponse;
    if (WpaCli("signal_poll", signalResponse, error)) {
        const size_t rssiAt = signalResponse.find("RSSI=");
        if (rssiAt != std::string::npos) {
            out.signalDbm = std::atoi(signalResponse.substr(rssiAt + 5).c_str());
        }
    }
}

bool Wifi::Connect(const std::string& ssid, const std::string& psk, bool secured,
                   std::string& error)
{
    if (!HaveControlInterface()) {
        error = "wpa_supplicant 控制接口不可用";
        return false;
    }
    if (ssid.empty()) {
        error = "网络名为空";
        return false;
    }

    std::string response;
    int id = FindNetwork(ssid);
    if (id < 0) {
        if (secured && psk.empty()) {
            error = "这个网络需要密码";
            return false;
        }
        if (!WpaCli("add_network", response, error)) {
            return false;
        }
        // The reply is the new block's number and nothing else, so check it
        // rather than trusting std::atoi: a reply of "FAIL" would come out as
        // 0, and network 0 is a real network -- one a failure would then
        // quietly rewrite instead of reporting.
        if (response.empty() ||
            response.find_first_not_of("0123456789") != std::string::npos) {
            error = "add_network 没有返回编号：" + response;
            return false;
        }
        id = std::atoi(response.c_str());
        if (!WpaCli("set_network " + std::to_string(id) + " ssid " +
                        QuoteWpaValue(ssid), response, error)) {
            return false;
        }
        if (response != "OK") {
            error = response;
            return false;
        }
    }

    if (!psk.empty()) {
        // Setting the key is what makes this the "the password changed" path
        // as well as the "first time" one: wpa_supplicant replaces the stored
        // one.
        if (!WpaCli("set_network " + std::to_string(id) + " psk " +
                        QuoteWpaValue(psk), response, error)) {
            return false;
        }
        if (response != "OK") {
            error = response;
            return false;
        }
    } else if (!secured) {
        // An open network: no key at all, and the key management says so.
        WpaCli("set_network " + std::to_string(id) + " key_mgmt NONE", response, error);
    }

    // Enable first, then select: selecting a network disables the others, so
    // without the enable a later switch back to a network used before would
    // find it switched off.
    WpaCli("enable_network " + std::to_string(id), response, error);
    if (!WpaCli("select_network " + std::to_string(id), response, error)) {
        return false;
    }
    if (response != "OK") {
        error = response;
        return false;
    }
    // Deliberately not saved here: select_network says nothing about whether
    // the handshake will succeed, and a key that has not been through one has
    // not earned its place in the file.  The caller saves once the connection
    // is actually up.  (A daemon with update_config=1 writes its configuration
    // at select time on its own account -- see enable-control-interface.sh --
    // so this is the window's half of that promise, not the whole of it.)
    return true;
}

bool Wifi::SaveConfig(std::string& error)
{
    if (!HaveControlInterface()) {
        error = "wpa_supplicant 控制接口不可用";
        return false;
    }
    std::string response;
    if (!WpaCli("save_config", response, error)) {
        return false;
    }
    if (response != "OK") {
        error = response;
        return false;
    }
    return true;
}

bool Wifi::Disconnect(std::string& error)
{
    if (!HaveControlInterface()) {
        error = "wpa_supplicant 控制接口不可用";
        return false;
    }
    std::string response;
    if (!WpaCli("disconnect", response, error)) {
        return false;
    }
    if (response != "OK") {
        error = response;
        return false;
    }
    return true;
}

bool Wifi::Forget(const std::string& ssid, std::string& error)
{
    if (!HaveControlInterface()) {
        error = "wpa_supplicant 控制接口不可用";
        return false;
    }
    const int id = FindNetwork(ssid);
    if (id < 0) {
        error = "没有保存过这个网络";
        return false;
    }
    std::string response;
    if (!WpaCli("remove_network " + std::to_string(id), response, error)) {
        return false;
    }
    if (response != "OK") {
        error = response;
        return false;
    }
    WpaCli("save_config", response, error);
    return true;
}

}  // namespace wifi
