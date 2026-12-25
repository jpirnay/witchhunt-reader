#include "BookReaderSettings.h"
#include "RecentBooksStore.h"

BookReaderSettings bookReaderSettings(const std::string& path) { return {RECENT_BOOKS.readerOverrides(path)}; }
