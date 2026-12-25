#pragma once

// Sends TCP over Wi-Fi with the IPv4 Don't Fragment flag, as desktop and phone systems do. lwIP leaves it clear and has
// no option for it.
//
// Phone hotspots on IPv6-only mobile networks translate our IPv4 to IPv6 (464XLAT), and there packets without the flag
// can get lost: the reporter of crosspoint-reader #3610 saw DNS and NTP work on such a hotspot while every TCP
// connection timed out, and a Windows PC fail the same way once its sockets cleared the flag.
//
// Ported from crosspoint-reader/crosspoint-reader PR #3612
// ("fix: set Don't Fragment on outgoing TCP for phone hotspots", Doxxxxxx).
namespace TcpDontFragment {

// Once, from setup(): from then on every joined network gets it, whoever joins. The reader's own hotspot does not.
void applyToEveryJoin();

}  // namespace TcpDontFragment
