#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

// Which card paths the web server and WebDAV refuse to touch.
//
// The web server used to test only the LAST component of a requested path, on the
// theory that a protected item is always the thing being named. It is not: a request
// for "/.crosspoint/wifi.json" names "wifi.json", which passed, and that file holds
// every saved WiFi password, obfuscated with a key any LAN peer can derive from the
// device's MAC address. opds.json and koreader.json were exposed the same way, and the
// plugin write endpoints could overwrite anything under /.crosspoint. The server has
// no authentication, so that was every client on the network while File Transfer ran.
//
// The rules, applied to every segment:
//  - The credential stores and the firmware's rename note are never reachable, whatever the settings.
//  - The system folders the file manager never lists are never reachable.
//  - Dot-prefixed names are refused everywhere unless the user has turned on hidden
//    files; then a dot FOLDER may be walked through (to clear caches under
//    /.crosspoint, say), but an item that is itself dot-named still cannot be read,
//    written, renamed, moved or deleted. That last rule is what stops /.crosspoint
//    itself being renamed or moved, which would carry the credential stores out from
//    under the denylist.
//
// Two spellings reach an entry without naming it, and both are closed here:
//  - SdFat trims a name before opening it: leading spaces, trailing dots and spaces
//    (FatFile::parsePathName). " .crosspoint" and ".crosspoint." open ".crosspoint",
//    so every segment is checked as SdFat will see it.
//  - On FAT, a name that fails to match an entry's long name is compared with the
//    entry's generated 8.3 alias (the short-entry compare in FatFile::open), so
//    "CROSSP~1" opens ".crosspoint". No spelling rule maps an alias back to its long
//    name, so the caller resolves alias-shaped segments on the card and a request
//    that spells an entry by its alias is refused outright: nothing legitimate does.
//
// Upstream closed the same exposure for the three credential files (crosspoint-reader
// PR #3824, Justin Mitchell / @itsthisjustin). The SdFat trimming and 8.3-alias
// observations are theirs, as is the credential denylist; the per-segment rule for
// every protected folder, the hidden-files opt-in and the on-card alias resolution are
// ours, and WebDAV now shares the same checks.
namespace ProtectedPaths {

inline constexpr const char* HIDDEN_ITEMS[] = {"System Volume Information", "XTCache"};

// The stores whose secrets are obfuscated with a device key: those files must never
// leave the device. Prefix-matched, so a sibling written next to one (a temp or backup
// copy) is covered too. Mirrors WifiCredentialStore, OpdsServerStore,
// KOReaderCredentialStore and LcpStore (library passphrases, as the keys they make).
inline constexpr const char* CREDENTIAL_FILES[] = {"/.crosspoint/wifi.json", "/.crosspoint/opds.json",
                                                   "/.crosspoint/koreader.json", "/.crosspoint/lcp.json"};

// Files only the firmware may touch, refused to every request like the credential stores: the note of an unfinished
// rename (FileReplace::kNotePath). The next boot renames and removes what it names, wherever that is.
inline constexpr const char* FIRMWARE_ONLY_FILES[] = {"/.crosspoint/renaming"};

// What fences the plugins in: the hosts the user approved for each (PluginReach::kApprovalsPath). A
// plugin may keep a token or config file at any path its device.json names, but not this one: reading
// it hands over every plugin's approvals, and writing it would approve the plugin's own hosts. Refused
// to plugins only (isProtectedPluginPath()); the user's own requests reach it as any file in
// /.crosspoint. Prefix-matched like the credential stores, which covers the .tmp and .old copies its
// save leaves in passing.
inline constexpr const char* PLUGIN_FENCE_FILES[] = {"/.crosspoint/plugin-hosts.json"};

// What the request does with the path, which decides how its LAST segment is judged.
enum class Target : uint8_t {
  Directory,  // listed, or written into: every segment is a folder walked through
  Item,       // read, written, renamed, moved or deleted: its own name must be ordinary
};

inline char asciiLower(const char c) { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c; }

inline bool equalsIgnoreCase(const std::string_view a, const std::string_view b) {
  if (a.size() != b.size()) return false;
  for (size_t i = 0; i < a.size(); i++) {
    if (asciiLower(a[i]) != asciiLower(b[i])) return false;
  }
  return true;
}

// FAT names are case-insensitive, so the comparisons below are too.
inline bool startsWithIgnoreCase(const std::string_view s, const std::string_view prefix) {
  return s.size() >= prefix.size() && equalsIgnoreCase(s.substr(0, prefix.size()), prefix);
}

// The name SdFat opens for a requested path segment.
inline std::string_view effectiveName(const std::string_view segment) {
  size_t first = 0;
  while (first < segment.size() && segment[first] == ' ') first++;
  size_t last = segment.size();
  while (last > first && (segment[last - 1] == '.' || segment[last - 1] == ' ')) last--;
  return segment.substr(first, last - first);
}

inline bool isDotName(const std::string_view name) { return !name.empty() && name.front() == '.'; }

// macOS Finder/Spotlight/trash metadata left on FAT/exFAT cards: never real books, firmware images,
// or user files, even when Show Hidden Files is enabled.
inline constexpr const char* MACOS_METADATA_ITEMS[] = {".DS_Store", ".Trashes", ".Spotlight-V100", ".fseventsd",
                                                       ".TemporaryItems"};

inline bool isMacOsMetadata(const std::string_view name) {
  if (startsWithIgnoreCase(name, "._")) return true;
  for (const char* item : MACOS_METADATA_ITEMS) {
    if (equalsIgnoreCase(name, item)) return true;
  }
  return false;
}

inline bool isSystemName(const std::string_view name) {
  for (const char* hidden : HIDDEN_ITEMS) {
    if (equalsIgnoreCase(name, hidden)) return true;
  }
  return false;
}

// An item the file manager treats as protected by name alone: dot-prefixed, or one of
// the system folders. What the listing hides and what the item rule above refuses.
inline bool isProtectedName(const std::string_view name) { return isDotName(name) || isSystemName(name); }

// Never where books are kept: the firmware's own folder (its caches, settings and the credential
// stores), macOS metadata files/folders, and the system folders. The book listings and the library
// index leave them out even with hidden files shown, at any depth -- a cache's copies and leftovers
// are not the reader's books.
inline bool holdsNoBooks(const std::string_view name) {
  return isSystemName(name) || equalsIgnoreCase(name, ".crosspoint") || isMacOsMetadata(name);
}

inline bool isHexDigit(const char c) {
  return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'F') || (c >= 'a' && c <= 'f');
}

// Shaped like a generated 8.3 alias, in a name that fits 8.3: a '~' followed by a digit
// (the ~1, ~2, ... that Windows, Linux and SdFat try first), or by exactly four hex
// digits that end the base. SdFat gives a name whose ~1 is taken "CRO~A3F2", high nibble
// first (FatFile::makeUniqueSfn), so 6 in 16 such tails start with a letter. Every tilde
// counts, not just the first: a long name's own '~' stays in its alias, before the tail
// (".~lock.novel.odt#" is "~LOCK_~1.ODT"). Only a filter for which segments are worth
// resolving on the card -- a real file may be named like this, and resolution is what
// tells the two apart.
// The hex tail is from CrossInk cd40105b by Julia Nguyen (@uxjulia).
inline bool looksLikeShortAlias(const std::string_view name) {
  const size_t dot = name.find('.');
  if (dot != std::string_view::npos && name.find('.', dot + 1) != std::string_view::npos) return false;
  const size_t base = dot == std::string_view::npos ? name.size() : dot;
  const size_t ext = dot == std::string_view::npos ? 0 : name.size() - dot - 1;
  if (base > 8 || ext > 3) return false;
  for (size_t tilde = name.find('~'); tilde != std::string_view::npos; tilde = name.find('~', tilde + 1)) {
    if (tilde + 1 < name.size() && name[tilde + 1] >= '0' && name[tilde + 1] <= '9') return true;
    if (tilde + 5 == base && isHexDigit(name[tilde + 1]) && isHexDigit(name[tilde + 2]) &&
        isHexDigit(name[tilde + 3]) && isHexDigit(name[tilde + 4])) {
      return true;
    }
  }
  return false;
}

inline bool isCredentialPath(const std::string_view canonical) {
  for (const char* file : CREDENTIAL_FILES) {
    if (startsWithIgnoreCase(canonical, file)) return true;
  }
  return false;
}

inline bool isFirmwareOnlyPath(const std::string_view canonical) {
  for (const char* file : FIRMWARE_ONLY_FILES) {
    if (startsWithIgnoreCase(canonical, file)) return true;
  }
  return false;
}

inline bool isPluginFencePath(const std::string_view canonical) {
  for (const char* file : PLUGIN_FENCE_FILES) {
    if (startsWithIgnoreCase(canonical, file)) return true;
  }
  return false;
}

namespace detail {

// The walk of isProtectedPath() and isProtectedPluginPath(): true when a segment alone refuses
// `path`; otherwise `canonical` is the path as SdFat opens it and `lastName` its last segment that
// names something.
template <typename SpelledByAlias>
bool refusedSegment(const std::string_view path, const bool allowHidden, SpelledByAlias& spelledByAlias,
                    std::string& canonical, std::string_view& lastName) {
  canonical.reserve(path.size() + 1);
  size_t pos = 0;
  while (pos < path.size()) {
    if (path[pos] == '/') {
      pos++;
      continue;
    }
    size_t end = path.find('/', pos);
    if (end == std::string_view::npos) end = path.size();
    const std::string_view name = effectiveName(path.substr(pos, end - pos));
    pos = end + 1;
    // A segment that trims to nothing is not a name to SdFat: a trailing one is
    // skipped like a separator ("/.crosspoint/ " opens "/.crosspoint"), any other
    // fails the open. Either way it names nothing, so the item rule (isProtectedPath())
    // must judge the last segment that DOES name something.
    if (name.empty()) continue;

    if (isSystemName(name)) return true;
    if (isDotName(name) && !allowHidden) return true;
    if (looksLikeShortAlias(name) && spelledByAlias(path.substr(0, end), name)) return true;

    canonical += '/';
    canonical.append(name.data(), name.size());
    lastName = name;
  }
  return false;
}

}  // namespace detail

// True when `path` must be refused. `path` should already have "." and ".." resolved
// (normalizeWebPath / FsHelpers::normalisePath); this adds what SdFat does on top.
//
// `spelledByAlias(prefix, name)` is asked about every alias-shaped segment, with
// `prefix` the requested path up to and including that segment. It answers whether an
// entry exists there whose real name is NOT `name` -- i.e. whether the request reached
// it through its 8.3 alias. Host tests pass a fake; the firmware asks the card.
template <typename SpelledByAlias>
bool isProtectedPath(const std::string_view path, const Target target, const bool allowHidden,
                     SpelledByAlias&& spelledByAlias) {
  std::string canonical;
  std::string_view lastName;
  if (detail::refusedSegment(path, allowHidden, spelledByAlias, canonical, lastName)) return true;
  if (target == Target::Item && isDotName(lastName)) return true;
  return isCredentialPath(canonical) || isFirmwareOnlyPath(canonical);
}

// True when a plugin may not read or write `path` as a file of its own (a device.json's
// token.file or config.file, isProtectedPluginFile()). Judged as a folder walked through with
// hidden names allowed, which keeps every rule but the two about dot names (a token at
// /.crosspoint/.readest-token.json), and refused as well for the PLUGIN_FENCE_FILES.
template <typename SpelledByAlias>
bool isProtectedPluginPath(const std::string_view path, SpelledByAlias&& spelledByAlias) {
  std::string canonical;
  std::string_view lastName;
  if (detail::refusedSegment(path, true, spelledByAlias, canonical, lastName)) return true;
  return isCredentialPath(canonical) || isFirmwareOnlyPath(canonical) || isPluginFencePath(canonical);
}

}  // namespace ProtectedPaths
