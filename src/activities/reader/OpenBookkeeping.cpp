#include "OpenBookkeeping.h"

#include <Logging.h>
#include <esp_system.h>

#include <utility>

#include "CrossPointState.h"
#include "ReaderActivity.h"
#include "RecentBooksStore.h"

void OpenBookkeeping::owe(const std::string& path, std::string title, std::string author, std::string series) {
  APP_STATE.openEpubPath = path;
  path_ = path;
  title_ = std::move(title);
  author_ = std::move(author);
  series_ = std::move(series);
  owed_ = true;
}

void OpenBookkeeping::write() {
  owed_ = false;
  const uint32_t heap = esp_get_free_heap_size();
  if (APP_STATE.saveToFile()) {
    LOG_INF("RDR", "Saved last-book state: %s (heap=%lu)", APP_STATE.openEpubPath.c_str(),
            static_cast<unsigned long>(heap));
  } else {
    LOG_ERR("RDR", "Failed to save last-book state: %s (heap=%lu)", APP_STATE.openEpubPath.c_str(),
            static_cast<unsigned long>(heap));
  }
  RECENT_BOOKS.addBook(path_, title_, author_, series_, ReaderActivity::coverThumbPlaceholder(path_));
  // Held from onEnter() to here only: the swap frees them, which clear() does not.
  std::string().swap(path_);
  std::string().swap(title_);
  std::string().swap(author_);
  std::string().swap(series_);
}
