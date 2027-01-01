#pragma once

#include <I18n.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

// The rows the Options menu (FileContextMenuActivity) offers for a file, apart from the screen that lists them: what
// can be done with it depends on what it is and on the list it was chosen in.
namespace FileMenuRows {

// The list the menu was opened on. Recents and Index (the Library's New and Authors) have a fixed order and list books
// from all over the card: no sort, no hidden-files toggle, no search. Home is no list: nothing about how one is shown.
// The Remove of Recents and Home takes a book off the recents rather than off the card.
enum class ListSource : uint8_t { Folder, Recents, Index, Home };

struct Offers {
  ListSource source = ListSource::Folder;
  bool fetchAndOpen = false;  // KOReader sync is set up
  bool goToFolder = false;    // the list shows books from elsewhere on the card
  // New folder and Move to folder, and Remove for a file the reader cannot open. Off in the firmware picker.
  bool fileManagement = true;
};

struct Rows {
  std::array<StrId, 12> ids{};
  size_t count = 0;

  const StrId* begin() const { return ids.data(); }
  const StrId* end() const { return ids.data() + count; }
};

// In display order, each row named by its label.
[[nodiscard]] Rows forFile(std::string_view path, const Offers& offers);

}  // namespace FileMenuRows
