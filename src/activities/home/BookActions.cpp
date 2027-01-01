#include "BookActions.h"

#include <Epub.h>
#include <FsHelpers.h>
#include <I18n.h>
#include <Logging.h>
#include <RecordFile.h>
#include <Txt.h>
#include <Xtc.h>

#include <memory>
#include <variant>

#include "../Activity.h"
#include "../ActivityResult.h"
#include "../reader/FinishedBookActivity.h"
#include "../settings/ClearCacheActivity.h"
#include "../util/ConfirmationActivity.h"
#include "BookCacheReset.h"
#include "BookInfoActivity.h"
#include "CrossPointState.h"
#include "GlobalBookmarkIndex.h"
#include "KOReaderCredentialStore.h"
#include "RecentBooksStore.h"

namespace {

// The book's progress record, of its own format, at 100 %. False when it could not be written, or the file is no book.
bool writeFinishedProgress(const std::string& path) {
  std::string cachePath;
  uint8_t data[7] = {0};
  size_t dataLen = 0;

  if (FsHelpers::hasEpubExtension(path)) {
    Epub epub(path, "/.crosspoint");
    epub.setupCacheDir();
    cachePath = epub.getCachePath();
    // 7-byte EPUB progress: spine(2) + page(2) + pageCount(2) + percent(1)
    data[6] = 100;
    dataLen = 7;
  } else if (FsHelpers::hasXtcExtension(path)) {
    Xtc xtc(path, "/.crosspoint");
    xtc.setupCacheDir();
    cachePath = xtc.getCachePath();
    // 5-byte XTC progress: page(4) + percent(1)
    data[4] = 100;
    dataLen = 5;
  } else if (FsHelpers::hasTextBookExtension(path)) {
    Txt txt(path, "/.crosspoint");
    txt.setupCacheDir();
    cachePath = txt.getCachePath();
    // 7-byte TXT progress: page(2) + offset(4) + percent(1)
    data[6] = 100;
    dataLen = 7;
  } else {
    return false;
  }

  if (!RecordFile::write("BACT", cachePath + "/progress.bin", data, dataLen)) {
    LOG_ERR("BACT", "Failed to write progress for mark-as-read: %s", path.c_str());
    return false;
  }
  LOG_INF("BACT", "Marked as read: %s", path.c_str());
  return true;
}

}  // namespace

namespace BookActions {

void fetchOnOpen(const std::string& path) {
  if (!KOREADER_STORE.hasCredentials() || !FsHelpers::hasEpubExtension(path)) return;
  auto& sync = APP_STATE.koReaderSyncSession;
  sync.autoPullEpubPath = path;
  sync.postAction = KOReaderSyncPostAction::Reader;
  APP_STATE.saveToFile();
}

void markAsRead(Activity& screen, GfxRenderer& renderer, MappedInputManager& mappedInput, const std::string& path,
                const Finished done) {
  if (!writeFinishedProgress(path)) return;
  // Series/index/author unknown without loading: the next book is the next file by name.
  screen.startActivityForResult(std::make_unique<FinishedBookActivity>(renderer, mappedInput, path),
                                [&screen, path, done](const ActivityResult& result) {
                                  if (result.isCancelled) {
                                    screen.requestUpdate();
                                    return;
                                  }
                                  const std::string nowAt = BookFinished::applyFinishedBookSettings(path, false);
                                  done(screen, path, nowAt, std::get<FinishedBookResult>(result.data));
                                });
}

void showInfo(Activity& screen, GfxRenderer& renderer, MappedInputManager& mappedInput, const std::string& path) {
  screen.startActivityForResult(std::make_unique<BookInfoActivity>(renderer, mappedInput, path),
                                [&screen](const ActivityResult&) { screen.requestUpdate(); });
}

void deleteCache(Activity& screen, GfxRenderer& renderer, MappedInputManager& mappedInput, const std::string& path,
                 const std::string& name, const Done done) {
  screen.startActivityForResult(
      std::make_unique<ConfirmationActivity>(renderer, mappedInput, ClearCacheActivity::bookQuestion(name)),
      [&screen, path, done](const ActivityResult& res) {
        if (!res.isCancelled) {
          const BookCache::Keep keep = ClearCacheActivity::keepFor(res);
          clearBookCacheIfNeeded(path, keep);
          // The bookmarks went with the cache: the Bookmarks list forgets them now, not at its next open.
          if (keep == BookCache::Keep::Nothing) GLOBAL_BOOKMARKS.removeBySourcePath(path);
          LOG_INF("BACT", "Cache deleted for: %s", path.c_str());
          done(screen, path);
        }
        screen.requestUpdate();
      });
}

void removeFromRecents(Activity& screen, GfxRenderer& renderer, MappedInputManager& mappedInput,
                       const std::string& path, const std::string& name, const Done done) {
  screen.startActivityForResult(
      std::make_unique<ConfirmationActivity>(renderer, mappedInput, tr(STR_REMOVE_FROM_RECENTS_QUESTION), name),
      [&screen, path, done](const ActivityResult& res) {
        if (!res.isCancelled) {
          RECENT_BOOKS.removeBook(path);
          done(screen, path);
        }
        screen.requestUpdate();
      });
}

}  // namespace BookActions
