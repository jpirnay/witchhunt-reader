#pragma once

#include <optional>
#include <string>

// What a web edit of a saved Wi-Fi network stores.
namespace WifiNetworkEdit {

// The password an edit stores for the network it renames from storedSsid to ssid (or leaves as is). A
// posted password is stored as posted; an empty one is an open network. With none posted the stored one
// is kept, but only when the network keeps its name: the API never returns a password, so an edit that
// renames the network could not see that the reader would offer that password to whatever network
// carries the new name, which a rogue access point can then attack offline.
inline std::string password(const std::string& storedSsid, const std::string& storedPassword, const std::string& ssid,
                            const std::optional<std::string>& posted) {
  if (posted) return *posted;
  return ssid == storedSsid ? storedPassword : std::string();
}

}  // namespace WifiNetworkEdit
