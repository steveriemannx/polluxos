#ifndef EXAMPLES_POLLUXDESK_WIFI_WIFI_DATA_H_
#define EXAMPLES_POLLUXDESK_WIFI_WIFI_DATA_H_

// Wi-Fi readings and commands.
//
// Everything that touches the radio goes through wpa_supplicant's control
// interface, which is also why none of this needs root:
//
//     wpa_supplicant runs as root and owns the radio.  wpa_cli talks to it over
//     a unix socket in /var/run/wpa_supplicant, and access to that socket is a
//     matter of file permissions, not privilege.  So the app asks
//     wpa_supplicant to scan or to join a network, and wpa_supplicant does the
//     privileged part.  This is the same split NetworkManager and friends use.
//
// Scanning is part of that split for a reason: net80211's scan cache, which
// `ifconfig <iface> list scan` prints, can only be refreshed by root.  A
// window that reads it shows the access points the boot-time association left
// behind, however often it is asked to rescan.  The window first reads
// `ifconfig <iface>` for the cheap status poll, and falls back to the cache
// only when there is no control interface to ask.
//
// The socket only exists if wpa_supplicant was started with a ctrl_interface
// configured; the FreeBSD way of starting it from rc.conf does not do that by
// default.  HaveControlInterface() reports whether it is there, and the window
// says so plainly when it is not.
//
// No dui types here, so the whole layer can be exercised by a small program on
// its own.

#include <string>
#include <vector>

namespace wifi {

/** One access point as the scan reported it. */
struct Network
{
    std::string ssid;
    std::string bssid;
    int  channel = 0;
    int  signalDbm = 0;         // -50 is a good signal, -85 is a bad one
    bool secured = false;       // WPA/WPA2/WPA3, or WEP
    std::string security;       // "WPA2", "WPA3", "WPA", "WEP", "开放"
    bool saved = false;         // there is a network block for it already
    int  networkId = -1;        // its wpa_supplicant id when saved
    bool connected = false;     // this is the one we are on
};

/** What the interface is doing right now. */
struct Status
{
    bool connected = false;
    bool haveControl = false;   // the wpa_supplicant control socket is usable
    bool controlDenied = false; // the socket is there but this user may not use
                                // it -- a group membership problem, not a
                                // missing configuration
    std::string ssid;
    std::string ipAddress;
    std::string bssid;
    std::string state;          // COMPLETED, 4WAY_HANDSHAKE, DISCONNECTED, ...
    int  signalDbm = 0;
};

class Wifi
{
public:
    Wifi();

    /** The wireless interface to work on: the first native wlan* device, or
     *  an external wpa_supplicant socket when there is no native one. */
    const std::string& Interface() const { return m_interface; }

    /** True when the wireless interface is exposed through an external
     *  wpa_supplicant control socket (e.g. Wifibox), rather than a native
     *  wlan(4) device visible in the host ifconfig. */
    bool IsExternal() const { return m_external; }

    /** True when wpa_cli can talk to wpa_supplicant, which is what decides
     *  whether the window can change anything or only report. */
    bool HaveControlInterface() const;

    /** True when the control socket exists at all.  Combined with
     *  HaveControlInterface() this tells the two read-only cases apart: a
     *  socket that is missing means wpa_supplicant was never configured for
     *  one, while a socket that is there but unusable means this user is not
     *  in the group that owns it -- different problems, different fixes. */
    bool ControlSocketExists() const;

    /** Access points in range, strongest first.
     *
     *  When wpa_supplicant's control interface is available the scan is
     *  requested through it and the results are read from the daemon -- that
     *  is the only way a plain user can make the radio scan at all (net80211's
     *  cache, which `ifconfig <iface> list scan` prints, is filled only by
     *  root).  Without the control interface the cache is read instead, which
     *  may be stale but is all that is on offer.  A scan takes a moment, so
     *  callers run it off the refresh path that paints the window. */
    bool Scan(std::vector<Network>& out, std::string& error,
              bool triggerScan = true);

    /** Current connection, and the saved networks the scan turned up. */
    void ReadStatus(Status& out);

    /** True when the wireless link is associated *and* has an address.
     *
     *  One `ifconfig` call: no wpa_cli round trip and no control socket, so
     *  the shell's menu-bar glyph can poll it.  That is the question the glyph
     *  has to answer -- whether this machine is on a network -- and it is not
     *  the same as "there is a wlan device", which is all a static icon can
     *  say. */
    bool LinkUp();

    /** Join a network, creating or updating its entry.
     *
     *  An empty @p psk means "use the key already stored", which is what makes
     *  reconnecting to a saved network work without asking for the password
     *  again; for a network that is not saved yet, a secured one needs one.
     *  A false return means the request could not be made at all; a true one
     *  means wpa_supplicant accepted it, and the caller has to watch
     *  Status::state to see whether the handshake then succeeded -- and, once
     *  it has, call SaveConfig() to keep the result. */
    bool Connect(const std::string& ssid, const std::string& psk, bool secured,
                 std::string& error);

    /** Write the current configuration to wpa_supplicant's config file.
     *
     *  Separate from Connect() on purpose: what is worth keeping is the
     *  network that turned out to work, and a key that has not been through a
     *  successful handshake has not earned its place in the file yet. */
    bool SaveConfig(std::string& error);

    /** Drop the current connection.  The interface stays up but loses its
     *  address, so on a machine reached over Wi-Fi this is the same as pulling
     *  the cable. */
    bool Disconnect(std::string& error);

    /** Forget a saved network. */
    bool Forget(const std::string& ssid, std::string& error);

private:
    /** Run one wpa_cli command and return its reply.  The command goes in on
     *  the child's standard input rather than on its command line, so a
     *  password never appears in the process table. */
    bool WpaCli(const std::string& command, std::string& response, std::string& error);

    /** Ask wpa_supplicant for a scan and wait for it to finish.
     *
     *  `ifconfig <iface> scan` cannot be used: only root may start a scan,
     *  and ifconfig silently prints the cache on refusal.  The daemon runs as
     *  root, so the request goes to it over the control interface.  Returns
     *  false when the daemon never reported the scan as finished; its cached
     *  results may still be worth reading then. */
    bool TriggerScan(std::string& error);

    /** The wpa_supplicant network id for an SSID, or -1. */
    int FindNetwork(const std::string& ssid);

    std::string m_interface;
    bool m_external = false;   // selected from an external wpa_supplicant socket
};

/** The SSID and key of a saved network, quoted the way wpa_cli expects. */
std::string QuoteWpaValue(const std::string& value);

/** Whether an `ifconfig <iface>` listing shows a link that is carrying the
 *  network: associated with an access point and holding an address.
 *
 *  The reading is a free function of the listing so it can be exercised
 *  without a radio; Wifi::LinkUp() feeds it the real output. */
bool LinkUpFromIfconfig(const std::string& ifconfigListing);

}  // namespace wifi

#endif  // EXAMPLES_POLLUXDESK_WIFI_WIFI_DATA_H_
