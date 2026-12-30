#include "FontFamilyNames.h"

#include <Logging.h>

#include <algorithm>
#include <cstring>

namespace {
constexpr char TAG[] = "FNAMES";
// A name's bytes in a page: its flags, itself and its NUL.
constexpr size_t kAround = 2;
}  // namespace

// --- A page ---

size_t FontFamilyNames::Page::after(const size_t at) const { return at + strlen(nameAt(at)) + kAround; }

size_t FontFamilyNames::Page::lastAt() const {
  size_t last = 0;
  for (size_t at = 0; at < used; at = after(at)) last = at;
  return last;
}

FontFamilyNames::Page::Place FontFamilyNames::Page::placeOf(const char* const name) const {
  size_t at = 0;
  for (; at < used; at = after(at)) {
    const int order = strcmp(nameAt(at), name);
    if (order >= 0) return {at, order == 0};
  }
  return {at, false};
}

bool FontFamilyNames::Page::hasRoomFor(const char* const name) const {
  return used + strlen(name) + kAround <= sizeof(text);
}

void FontFamilyNames::Page::clear(const uint16_t firstIndex, const uint16_t firstOutlineIndex) {
  *this = {};
  first = firstIndex;
  firstOutline = firstOutlineIndex;
}

bool FontFamilyNames::Page::keepFirst(const char* const name, const uint8_t flags, bool& full) {
  const Place place = placeOf(name);
  if (place.found) return true;
  if (full && place.at == used) return false;
  while (!hasRoomFor(name)) {
    full = true;
    if (place.at == used) return false;
    const size_t last = lastAt();
    if ((text[last] & kOutline) != 0) --outlines;
    --count;
    used = static_cast<uint16_t>(last);
  }
  const size_t bytes = strlen(name) + kAround;
  memmove(text + place.at + bytes, text + place.at, used - place.at);
  text[place.at] = static_cast<char>(flags);
  memcpy(text + place.at + 1, name, bytes - 1);
  used = static_cast<uint16_t>(used + bytes);
  ++count;
  if ((flags & kOutline) != 0) ++outlines;
  return true;
}

// Whether a page read from the card can be walked: its names end where it says that they do.
bool FontFamilyNames::Page::sound() const {
  if (used > sizeof(text) || used <= kAround || text[used - 1] != '\0') return false;
  size_t at = 0;
  size_t names = 0;
  while (at < used) {
    if (used - at <= kAround) return false;
    at = after(at);
    ++names;
  }
  return names == count;
}

// --- Filling the list ---

void FontFamilyNames::begin(const bool withFile) {
  closeFile(/*keep=*/true);
  held_.clear(0, 0);
  heldPage_ = kNone;
  runs_ = pages_ = count_ = outlineCount_ = 0;
  withFile_ = withFile;
  leavesOut_ = unread_ = false;
}

bool FontFamilyNames::add(const char* const name, const uint8_t root, const bool outline) {
  const size_t length = strlen(name);
  if (length == 0 || length > kMaxNameBytes) return true;
  if (withFile_ && !held_.hasRoomFor(name) && !holds(name)) {
    if (!writePage(runs_)) return false;
    ++runs_;
    held_.clear(0, 0);
  }
  held_.keepFirst(name, static_cast<uint8_t>((root << kRootShift) | (outline ? kOutline : 0)), leavesOut_);
  return true;
}

bool FontFamilyNames::finish() {
  if (runs_ == 0) {
    closeFile(/*keep=*/false);
    pages_ = 1;
    heldPage_ = 0;
    count_ = held_.count;
    outlineCount_ = held_.outlines;
    return true;
  }
  bool whole = writePage(runs_);
  if (whole) {
    ++runs_;
    whole = makePages();
  }
  closeFile(whole);
  if (whole) LOG_DBG(TAG, "%u names in %u pages of %s", count_, pages_, path_);
  return whole;
}

// Writes the held page as the file's page `place`: its end, or where a pass begins to write the list.
bool FontFamilyNames::writePage(const uint16_t place) {
  if (!out_) {
    Storage.mkdir("/.crosspoint");  // a new card, with its fonts in /fonts
    if (!Storage.openFileForWrite(TAG, path_, out_)) return false;
    onCard_ = true;
  }
  if (out_.seekSet(place * sizeof(Page)) && out_.write(&held_, sizeof(Page)) == sizeof(Page)) return true;
  LOG_ERR(TAG, "Failed to write %s", path_);
  return false;
}

// Offers the held page the names of a run that come after `past`. The run is read name by name: a second page would be
// 512 B more of the heap or of the stack.
bool FontFamilyNames::mergeRun(const uint16_t run, const char* const past, bool& full) {
  const size_t start = run * sizeof(Page);
  uint16_t used = 0;
  if (!out_.seekSet(start + offsetof(Page, used)) || out_.read(&used, sizeof(used)) != static_cast<int>(sizeof(used)) ||
      used > sizeof(Page::text)) {
    return false;
  }
  char entry[kMaxNameBytes + kAround];
  for (size_t at = 0; at < used;) {
    const size_t bytes = std::min(sizeof(entry), used - at);
    if (!out_.seekSet(start + offsetof(Page, text) + at) || out_.read(entry, bytes) != static_cast<int>(bytes)) {
      return false;
    }
    const char* const name = entry + 1;
    const size_t length = strnlen(name, bytes - 1);
    if (length == bytes - 1) return false;
    // The run is sorted: past a name that the page has no room for, there are only later ones.
    if (strcmp(name, past) > 0 && !held_.keepFirst(name, static_cast<uint8_t>(entry[0]), full)) break;
    at += length + kAround;
  }
  return true;
}

bool FontFamilyNames::makePages() {
  char past[kMaxNameBytes + 1] = "";
  bool more = true;
  while (more) {
    held_.clear(count_, outlineCount_);
    more = false;
    for (uint16_t run = 0; run < runs_; ++run) {
      if (!mergeRun(run, past, more)) {
        LOG_ERR(TAG, "Failed to read %s", path_);
        return false;
      }
    }
    if (!writePage(static_cast<uint16_t>(runs_ + pages_))) return false;
    heldPage_ = pages_++;
    count_ = static_cast<uint16_t>(count_ + held_.count);
    outlineCount_ = static_cast<uint16_t>(outlineCount_ + held_.outlines);
    const char* const last = held_.nameAt(held_.lastAt());
    memcpy(past, last, strlen(last) + 1);
  }
  return true;
}

// Closes the file, and removes it when the list is not in it: only one that this instance made.
void FontFamilyNames::closeFile(const bool keep) {
  if (out_) out_.close();
  if (keep || !onCard_) return;
  Storage.remove(path_);
  onCard_ = false;
}

// --- Asking the list ---

bool FontFamilyNames::load(const uint16_t page) {
  if (page == heldPage_) return true;
  heldPage_ = kNone;
  // Once more at once: a read that fails now and then goes through.
  for (int attempt = 0; attempt < 2; ++attempt) {
    HalFile file;
    if (Storage.openFileForRead(TAG, path_, file) && file.seekSet((runs_ + page) * sizeof(Page)) &&
        file.read(&held_, sizeof(Page)) == static_cast<int>(sizeof(Page)) && held_.sound()) {
      heldPage_ = page;
      return true;
    }
  }
  LOG_ERR(TAG, "Page %u of %s could not be read", page, path_);
  unread_ = true;
  return false;
}

// Loads the page with what is looked for. side(page) says where that is: before the page (-1), in it (0), after it (1).
// The page beside the one held is asked first, as lists are read in order.
template <typename Side>
bool FontFamilyNames::seek(const Side& side) {
  if (count_ == 0) return false;
  int low = 0;
  int high = pages_ - 1;
  int page = heldPage_ != kNone ? heldPage_ : high / 2;
  for (bool beside = true;; beside = false) {
    if (!load(static_cast<uint16_t>(page))) return false;
    const int where = side(held_);
    if (where == 0) return true;
    if (where < 0) {
      high = page - 1;
    } else {
      low = page + 1;
    }
    if (low > high) return false;
    page = beside ? page + where : (low + high) / 2;
  }
}

// The held page's name at `at`.
void FontFamilyNames::give(const size_t at, Family& family) const {
  family.index = held_.first;
  family.outlineIndex = held_.firstOutline;
  for (size_t before = 0; before < at; before = held_.after(before)) {
    ++family.index;
    if ((held_.text[before] & kOutline) != 0) ++family.outlineIndex;
  }
  const auto flags = static_cast<uint8_t>(held_.text[at]);
  family.name = held_.nameAt(at);
  family.root = flags >> kRootShift;
  family.outline = (flags & kOutline) != 0;
}

bool FontFamilyNames::byIndex(const uint16_t index, Family& family) {
  if (index >= count_ || !seek([index](const Page& page) {
        return index < page.first ? -1 : index < page.first + page.count ? 0 : 1;
      })) {
    return false;
  }
  size_t at = 0;
  for (uint16_t i = held_.first; i < index; ++i) at = held_.after(at);
  give(at, family);
  return true;
}

bool FontFamilyNames::outlineByIndex(const uint16_t outlineIndex, Family& family) {
  if (outlineIndex >= outlineCount_ || !seek([outlineIndex](const Page& page) {
        return outlineIndex < page.firstOutline ? -1 : outlineIndex < page.firstOutline + page.outlines ? 0 : 1;
      })) {
    return false;
  }
  uint16_t before = held_.firstOutline;
  size_t at = 0;
  while ((held_.text[at] & kOutline) == 0 || before++ < outlineIndex) at = held_.after(at);
  give(at, family);
  return true;
}

bool FontFamilyNames::find(const char* const name, Family& family) {
  if (!seek([name](const Page& page) {
        if (strcmp(name, page.nameAt(0)) < 0) return -1;
        return strcmp(name, page.nameAt(page.lastAt())) <= 0 ? 0 : 1;
      })) {
    return false;
  }
  const Page::Place place = held_.placeOf(name);
  if (!place.found) return false;
  give(place.at, family);
  return true;
}
