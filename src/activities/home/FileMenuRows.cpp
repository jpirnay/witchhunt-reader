#include "FileMenuRows.h"

#include <FsHelpers.h>

namespace FileMenuRows {

Rows forFile(const std::string_view path, const Offers& offers) {
  Rows rows;
  const auto add = [&rows](const StrId id) {
    if (rows.count < rows.ids.size()) rows.ids[rows.count++] = id;
  };

  const bool isBin = FsHelpers::checkFileExtension(path, ".bin");
  const bool isEpub = FsHelpers::hasEpubExtension(path);
  const bool isXtc = FsHelpers::hasXtcExtension(path);
  const bool isTxt = FsHelpers::hasTextBookExtension(path);
  const bool isImage =
      FsHelpers::hasBmpExtension(path) || FsHelpers::hasJpgExtension(path) || FsHelpers::hasPngExtension(path);
  // Off the list, not off the card: Recent Books and Home swap the file's own Remove for that.
  const bool recents = offers.source == ListSource::Recents || offers.source == ListSource::Home;
  const StrId remove = recents ? StrId::STR_REMOVE_FROM_RECENTS : StrId::STR_REMOVE;

  if (isBin) {
    // Only the firmware picker lists a .bin, and there Select already flashes it. What the picker
    // cannot do without this menu is get rid of an image that is no longer wanted.
    add(remove);
  } else if (isImage) {
    add(StrId::STR_OPEN);
    add(StrId::STR_SET_SLEEP_SCREEN);
    add(remove);
  } else if (isEpub || isXtc || isTxt) {
    add(StrId::STR_OPEN);
    if (isEpub && offers.fetchAndOpen) add(StrId::STR_FETCH_AND_OPEN);
    add(StrId::STR_MARK_AS_READ);
    if (!isTxt) {
      add(StrId::STR_INFO);
      add(StrId::STR_DELETE_CACHE);
    }
    add(remove);
  } else if (offers.fileManagement) {
    // Only All files lists a file the reader cannot open. Getting rid of it is most of what there
    // is to do with one here.
    add(remove);
  }

  if (offers.source != ListSource::Folder) {
    if (offers.goToFolder) add(StrId::STR_GO_TO_FOLDER);
    // New and Authors: build the index again, for what was changed where the firmware did not see it.
    if (offers.source == ListSource::Index) add(StrId::STR_REFRESH_LIBRARY);
    return rows;
  }

  // Every file can be moved, whatever its type: this is a rename, and rename does not care what
  // the bytes are.
  if (offers.fileManagement) {
    add(StrId::STR_MOVE_TO_FOLDER);
    add(StrId::STR_NEW_FOLDER);
  }
  // Searching belongs to the folder, not to the row, so it has to be reachable with a file
  // selected as well -- which is most of the time.
  if (offers.goToFolder) add(StrId::STR_GO_TO_FOLDER);
  add(StrId::STR_SEARCH);
  add(StrId::STR_SEARCH_ALL);
  // No Clear search here. Back already ends a search, which is the gesture people reach for
  // anyway, and this menu is about the file you selected -- clearing would throw that file away
  // and drop you at the top of the folder you searched from. The folder menu still offers it.
  return rows;
}

}  // namespace FileMenuRows
