#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

/// The serial test API over Wi-Fi, for a reader whose USB port gives nothing (a locked X4). Only in a build with
/// NETWORK_TEST_API (env:default_netapi). docs/serial-test-api.md, "Over the network", is the reference.
///
/// One TCP connection on port 8135 carries what the USB port carries: CMD: lines in, replies and log lines out, and
/// the binary pieces of SCREENSHOT and FS. TCP and not UDP because these are one stream of bytes whose order and
/// completeness every command relies on.
///
/// Closed until a key is set: /net-test.key in the card's root (network_test::keyFrom()) moves into NVS at the next
/// boot and the file goes, so the web server cannot hand it out. A file that says "off" removes the key. Whoever
/// connects gets a random number and must answer with its HMAC-SHA256 under the key; the key itself is never sent. What
/// follows is not encrypted: the log names networks and books, so this is for a network you trust.
///
/// While a key is set the port keeps the reader on its last Wi-Fi network, except where a screen uses Wi-Fi itself.
/// Wi-Fi takes about 60 KB of heap. A C3 has that only without its second framebuffer, which stays released for as long
/// (X3, 2026-12-30: 12 KB free and a largest block of 5 KB on Home with both). So on an X3 or X4 pages come without
/// anti-aliasing and refresh as they do in a tight build, memory figures are not those of a reader on USB, and no board
/// light-sleeps.
///
/// What is left is still too little to lay a chapter out (46 KB, "Not enough memory"). The reader asks for the rest
/// (stepAside()): Wi-Fi goes off, the chapter is laid out, and the port joins again once the reader is quiet. The host
/// logs in anew. Before the connection ends it gets NET_ASIDE:1 when a CMD:IDLE runs, whose answer waits for the login,
/// and else NET_ASIDE:0. The port goes between two commands: any other that has no answer by then was not taken.
/// Everything but stepAside() runs on the loop task.
class GfxRenderer;

namespace NetworkTestPort {

constexpr uint16_t kPort = 8135;

#if NETWORK_TEST_API
/// Once from setup(), with the card mounted.
void begin(GfxRenderer& renderer);

/// Once per loop pass: the radio, the connection and the waiting log lines. True when a command line came in, in
/// `line`; none is read while `mayRead` is false.
bool service(bool mayRead, std::string& line);

/// A host is logged in: the reader does not go to sleep by itself.
bool connected();

/// The radio is on for this port: a screen change does not end the Wi-Fi session.
bool holdsRadio();

/// Render task: a chapter is about to be laid out. True on a C3 while the port has the radio on: draw nothing and lay
/// nothing out, the port goes and then asks for another render.
bool stepAside();

/// Between that and the host's next login (or half a minute, when none comes).
bool aside();

/// Before a restart or a sleep that a command asked for: lets the last reply out and closes the connection.
void finish();

// The connection's bytes, for the API's output and its uploads (SerialTestWire.h).
/// How many bytes the network took; 0 when it takes none just now. With no host there all of them, unsent.
size_t write(const uint8_t* data, size_t len);
int available();
int peek();
int read();
size_t read(uint8_t* out, size_t len);
/// The log lines that wait go out, so that a reply follows what was logged before it.
void sendLog();
/// The host has stopped reading: the connection is closed, so the next one starts clean.
void drop(const char* why);
#else
inline void begin(GfxRenderer&) {}
inline bool service(bool, std::string&) { return false; }
inline bool connected() { return false; }
inline bool holdsRadio() { return false; }
inline bool stepAside() { return false; }
inline bool aside() { return false; }
inline void finish() {}
#endif

}  // namespace NetworkTestPort
