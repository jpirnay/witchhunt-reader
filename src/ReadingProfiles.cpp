#include "ReadingProfiles.h"

#include <Epub/LanguageTag.h>
#include <FileReplace.h>
#include <HalStorage.h>
#include <HeapFit.h>
#include <Logging.h>
#include <Utf8.h>

#include <algorithm>

// Settable so a host test can keep the file in a folder of its own.
#ifndef READING_PROFILES_DIR
#define READING_PROFILES_DIR "/.crosspoint"
#endif

namespace {

constexpr char kPath[] = READING_PROFILES_DIR "/profiles.bin";

// The magic, the format version, the next id and the count, then per profile a u16 length and that many bytes: id, file
// type, right-to-left flag, language and name (each a u8 length and the bytes) and the settings as
// BookReaderOverridesCodec has them. A later firmware appends to a record, which the length lets this one skip.
// It raises kFormatVersion for a layout that reading cannot follow, and for a new file type, a new condition of a
// default or an id above kMaxId. This one would read such a type as no default and a default without its new condition,
// skip a profile with such an id, and write the file back so at the next change. A file of another version it leaves
// alone.
constexpr char kMagic[2] = {'R', 'P'};
constexpr uint8_t kFormatVersion = 1;
constexpr size_t kHeaderBytes = 5;
constexpr size_t kLengthBytes = 2;
constexpr size_t kMaxRecordBytes = kLengthBytes + 3 + 1 + ReadingProfiles::kMaxLanguageBytes + 1 +
                                   ReadingProfiles::kMaxNameBytes + BookReaderOverridesCodec::kMaxBytes;
// Well above what this firmware writes, so records that a later one has made longer are still read.
constexpr size_t kMaxFileBytes = 4096;
static_assert(kHeaderBytes + ReadingProfiles::kMaxProfiles * kMaxRecordBytes <= kMaxFileBytes);

std::string cutName(const std::string_view name) {
  if (name.size() <= ReadingProfiles::kMaxNameBytes) return std::string(name);
  const int whole = utf8SafeTruncateBuffer(name.data(), static_cast<int>(ReadingProfiles::kMaxNameBytes));
  return std::string(name.substr(0, static_cast<size_t>(whole)));
}

// Brings what the store bounds to what the file will give back. A font family name too long for the codec is cut only
// there.
void normalize(ReadingProfile& profile) {
  profile.name = cutName(profile.name);
  auto& defaultFor = profile.defaultFor;
  if (defaultFor.language.size() > ReadingProfiles::kMaxLanguageBytes) {
    defaultFor.language.resize(ReadingProfiles::kMaxLanguageBytes);
  }
  if (defaultFor.language.empty()) defaultFor.rightToLeft = false;
  // A profile does not pick a profile.
  profile.values.profileOverride = -1;
}

void appendText(std::string& out, const std::string& text) {
  out.push_back(static_cast<char>(text.size()));
  out += text;
}

// `profile` is normalized, so no text is longer than its length byte or kMaxRecordBytes allows.
void appendRecord(std::string& out, const ReadingProfile& profile) {
  const size_t lengthAt = out.size();
  out.append(kLengthBytes, '\0');
  out.push_back(static_cast<char>(profile.id));
  out.push_back(static_cast<char>(profile.defaultFor.fileType));
  out.push_back(static_cast<char>(profile.defaultFor.rightToLeft ? 1 : 0));
  appendText(out, profile.defaultFor.language);
  appendText(out, profile.name);
  BookReaderOverridesCodec::append(out, profile.values);
  const size_t length = out.size() - lengthAt - kLengthBytes;
  out[lengthAt] = static_cast<char>(length & 0xFF);
  out[lengthAt + 1] = static_cast<char>(length >> 8);
}

// Takes a length byte and that many bytes off the front of `bytes`.
bool takeText(std::string_view& bytes, std::string_view& text) {
  if (bytes.empty()) return false;
  const size_t length = static_cast<uint8_t>(bytes[0]);
  if (bytes.size() < 1 + length) return false;
  text = bytes.substr(1, length);
  bytes.remove_prefix(1 + length);
  return true;
}

bool readRecord(std::string_view bytes, ReadingProfile& out) {
  if (bytes.size() < 3) return false;
  const uint8_t id = static_cast<uint8_t>(bytes[0]);
  const uint8_t fileType = static_cast<uint8_t>(bytes[1]);
  const bool rightToLeft = bytes[2] != 0;
  bytes.remove_prefix(3);
  std::string_view language;
  std::string_view name;
  if (id == 0 || id > ReadingProfiles::kMaxId || !takeText(bytes, language) || !takeText(bytes, name) ||
      BookReaderOverridesCodec::read(bytes, out.values) == 0) {
    return false;
  }
  out.id = id;
  out.name = name;
  // An unknown file type is a damaged byte: as a default for any type the profile would reach more books than its owner
  // chose.
  if (fileType <= static_cast<uint8_t>(ReadingProfile::DefaultFor::FileType::Markdown)) {
    out.defaultFor.fileType = static_cast<ReadingProfile::DefaultFor::FileType>(fileType);
    out.defaultFor.language = language;
    out.defaultFor.rightToLeft = rightToLeft;
  }
  normalize(out);
  return true;
}

ReadingProfile::DefaultFor::FileType fileTypeOf(const BookFormat format) {
  using FileType = ReadingProfile::DefaultFor::FileType;
  switch (format) {
    case BookFormat::Txt:
      return FileType::Txt;
    case BookFormat::Markdown:
      return FileType::Markdown;
    case BookFormat::Epub:
      break;
  }
  return FileType::Epub;
}

// What `condition` counts for a book: 0 when a part of it does not hold, and when it has no part. Of those that hold,
// the highest makes its profile the book's default. `language` is the main part of the book's tag.
int rankOf(const ReadingProfile::DefaultFor& condition, const ReadingProfile::DefaultFor::FileType fileType,
           const std::string& language, const bool rightToLeft) {
  const bool typed = condition.fileType != ReadingProfile::DefaultFor::FileType::Any;
  const bool spoken = !condition.language.empty();
  if ((typed && condition.fileType != fileType) || (spoken && condition.language != language) ||
      (condition.rightToLeft && !rightToLeft)) {
    return 0;
  }
  // A file type counts for more than a language with its direction.
  return (typed ? 3 : 0) + (spoken ? 1 : 0) + (condition.rightToLeft ? 1 : 0);
}

// Whether the heap can hold `count` profiles: one block for the vector, and from the same heap each record's small
// strings on top of it.
bool heapHoldsProfiles(const size_t count) {
  return heapHasBlockFor(count * sizeof(ReadingProfile)) &&
         heapHasFree(count * (sizeof(ReadingProfile) + kMaxRecordBytes));
}

bool writeFile(const std::vector<ReadingProfile>& profiles, const uint8_t nextId) {
  const size_t most = kHeaderBytes + profiles.size() * kMaxRecordBytes;
  // One more for the string's terminator.
  if (!heapHasBlockFor(most + 1)) {
    LOG_ERR("RPR", "No memory to save %s", kPath);
    return false;
  }
  std::string bytes;
  bytes.reserve(most);
  bytes.append(kMagic, sizeof kMagic);
  bytes.push_back(static_cast<char>(kFormatVersion));
  bytes.push_back(static_cast<char>(nextId));
  bytes.push_back(static_cast<char>(profiles.size()));
  for (const ReadingProfile& profile : profiles) appendRecord(bytes, profile);

  Storage.mkdir(READING_PROFILES_DIR);
  const std::string tmp = std::string(kPath) + ".tmp";
  bool written = false;
  {
    HalFile file;
    if (Storage.openFileForWrite("RPR", tmp, file)) {
      written = file.write(bytes.data(), bytes.size()) == bytes.size();
      written = file.close() && written;
    }
  }
  if (!written || !FileReplace::replaceOwn(tmp.c_str(), kPath)) {
    LOG_ERR("RPR", "Could not save %s", kPath);
    if (Storage.exists(tmp.c_str())) Storage.remove(tmp.c_str());
    return false;
  }
  return true;
}

}  // namespace

ReadingProfiles ReadingProfiles::load() {
  ReadingProfiles result;
  result.read();
  // A file that was not read says nothing about it. Nor does one that was not found by a card that does not answer:
  // exists() says "not there" for that too, so the folder has to be seen.
  const bool noFile = result.fileMissing_ && result.asideMissing_;
  if (!result.locked_ && (!noFile || Storage.exists(READING_PROFILES_DIR))) result.noteDefaults();
  return result;
}

bool ReadingProfiles::neededFor(const int8_t choice, const BookFormat format) {
  if (choice > 0) return true;
  if (choice == 0) return false;
  const uint8_t known = knownDefaults_.load(std::memory_order_relaxed);
  return (known & kDefaultsKnown) == 0 || (known & (1U << static_cast<uint8_t>(fileTypeOf(format)))) != 0;
}

bool ReadingProfiles::hasLanguageDefaultFor(const BookFormat format) {
  if ((knownDefaults_.load(std::memory_order_relaxed) & kDefaultsKnown) == 0) load();
  const uint8_t known = knownDefaults_.load(std::memory_order_relaxed);
  // Still unknown: the card did not answer, or the file cannot be read.
  return (known & kDefaultsKnown) == 0 ||
         (known & (1U << (static_cast<uint8_t>(fileTypeOf(format)) + kLanguageShift))) != 0;
}

void ReadingProfiles::noteDefaults() const {
  using FileType = ReadingProfile::DefaultFor::FileType;
  constexpr uint8_t kAllTypes = 1U << static_cast<uint8_t>(FileType::Epub) | 1U << static_cast<uint8_t>(FileType::Txt) |
                                1U << static_cast<uint8_t>(FileType::Markdown);
  static_assert(static_cast<uint8_t>(FileType::Markdown) <= kLanguageShift, "the two sets of bits overlap");
  uint8_t known = kDefaultsKnown;
  for (const ReadingProfile& profile : profiles_) {
    if (!profile.defaultFor.any()) continue;
    // With a language alone it is for every file type.
    const FileType type = profile.defaultFor.fileType;
    const uint8_t types = type == FileType::Any ? kAllTypes : static_cast<uint8_t>(1U << static_cast<uint8_t>(type));
    known |= types;
    if (!profile.defaultFor.language.empty()) known |= static_cast<uint8_t>(types << kLanguageShift);
  }
  knownDefaults_.store(known, std::memory_order_relaxed);
}

void ReadingProfiles::read() {
  std::string path = kPath;
  if (!Storage.exists(path.c_str())) {
    fileMissing_ = true;
    // A replace cut short between its two renames leaves only the old file (FileReplace::replace).
    path += FileReplace::kAsideSuffix;
    if (!Storage.exists(path.c_str())) {
      asideMissing_ = true;
      return;
    }
  }
  const auto leaveAlone = [this, &path]([[maybe_unused]] const char* why) {
    LOG_ERR("RPR", "Not reading %s, and not writing it: %s", path.c_str(), why);
    locked_ = true;
  };

  // Not Storage.readFileToString(): it fails alike for an empty file, which may be replaced, and a failed read.
  std::string bytes;
  {
    HalFile file;
    if (!Storage.openFileForRead("RPR", path, file) || file.isDirectory()) {
      leaveAlone("it cannot be opened");
      return;
    }
    const size_t size = file.fileSize();
    if (size > kMaxFileBytes) {
      leaveAlone("it is too large");
      return;
    }
    if (!heapHasBlockFor(size + 1)) {
      leaveAlone("no memory");
      return;
    }
    bytes.resize(size);
    if (size > 0 && file.read(bytes.data(), size) != static_cast<int>(size)) {
      leaveAlone("the read failed");
      return;
    }
  }

  if (bytes.size() < 3 || bytes[0] != kMagic[0] || bytes[1] != kMagic[1]) {
    LOG_ERR("RPR", "%s is not a profiles file", path.c_str());
    return;
  }
  if (static_cast<uint8_t>(bytes[2]) != kFormatVersion) {
    leaveAlone("another format version");
    return;
  }
  if (bytes.size() < kHeaderBytes) {
    LOG_ERR("RPR", "%s is cut short", path.c_str());
    return;
  }
  const size_t count = static_cast<uint8_t>(bytes[4]);
  if (count > kMaxProfiles) {
    leaveAlone("more profiles than this firmware holds");
    return;
  }
  if (!heapHoldsProfiles(count)) {
    leaveAlone("no memory");
    return;
  }
  nextId_ = static_cast<uint8_t>(bytes[3]);
  profiles_.reserve(count);

  std::string_view rest = std::string_view(bytes).substr(kHeaderBytes);
  for (size_t i = 0; i < count; ++i) {
    size_t length = 0;
    if (rest.size() >= kLengthBytes) {
      length = static_cast<size_t>(static_cast<uint8_t>(rest[0])) | static_cast<size_t>(static_cast<uint8_t>(rest[1]))
                                                                        << 8;
    }
    if (rest.size() < kLengthBytes || rest.size() - kLengthBytes < length) {
      LOG_ERR("RPR", "%s is cut short", path.c_str());
      break;
    }
    ReadingProfile profile;
    if (readRecord(rest.substr(kLengthBytes, length), profile) && find(profile.id) == nullptr) {
      profiles_.push_back(std::move(profile));
    } else {
      LOG_ERR("RPR", "Skipping record %u of %s", static_cast<unsigned>(i), path.c_str());
    }
    rest.remove_prefix(kLengthBytes + length);
  }
}

const ReadingProfile* ReadingProfiles::find(const uint8_t id) const {
  const auto it =
      std::find_if(profiles_.begin(), profiles_.end(), [id](const ReadingProfile& p) { return p.id == id; });
  return it == profiles_.end() ? nullptr : &*it;
}

const ReadingProfile* ReadingProfiles::defaultFor(const BookTraits& traits) const {
  const auto fileType = fileTypeOf(traits.format);
  const std::string language = language_tag::primaryOf(traits.language);
  const ReadingProfile* first = nullptr;
  int firstRank = 0;
  for (const ReadingProfile& profile : profiles_) {
    const int rank = rankOf(profile.defaultFor, fileType, language, traits.rightToLeft);
    if (rank <= firstRank) continue;
    first = &profile;
    firstRank = rank;
  }
  return first;
}

bool ReadingProfiles::languageCouldDecide(const BookReaderOverrides& own, const BookFormat format) const {
  const int8_t choice = own.profileOverride;
  if (choice == 0 || (choice > 0 && find(static_cast<uint8_t>(choice)) != nullptr)) return false;
  const auto fileType = fileTypeOf(format);
  return std::any_of(profiles_.begin(), profiles_.end(), [fileType](const ReadingProfile& profile) {
    const ReadingProfile::DefaultFor& condition = profile.defaultFor;
    return !condition.language.empty() &&
           (condition.fileType == ReadingProfile::DefaultFor::FileType::Any || condition.fileType == fileType);
  });
}

ReadingProfiles::Change ReadingProfiles::add(const std::string_view name, const BookReaderOverrides& values,
                                             uint8_t& id) {
  if (locked_) return Change::CardError;
  if (profiles_.size() >= kMaxProfiles) return Change::Full;
  std::vector<ReadingProfile> next;
  if (!copyProfiles(next, 1)) return Change::CardError;

  const uint8_t newId = freeId();
  ReadingProfile& added = next.emplace_back();
  added.id = newId;
  added.name = name;
  added.values = values;
  normalize(added);

  const Change change = commit(next, static_cast<uint8_t>(newId + 1));
  if (change == Change::Ok) id = newId;
  return change;
}

ReadingProfiles::Change ReadingProfiles::update(const ReadingProfile& profile) {
  if (locked_) return Change::CardError;
  const ReadingProfile* old = find(profile.id);
  if (old == nullptr) return Change::NotFound;
  std::vector<ReadingProfile> next;
  if (!copyProfiles(next, 0)) return Change::CardError;

  ReadingProfile& changed = next[static_cast<size_t>(old - profiles_.data())];
  changed = profile;
  normalize(changed);
  // One profile per condition.
  if (changed.defaultFor.any()) {
    for (ReadingProfile& other : next) {
      if (&other != &changed && other.defaultFor == changed.defaultFor) other.defaultFor = {};
    }
  }
  return commit(next, nextId_);
}

ReadingProfiles::Change ReadingProfiles::remove(const uint8_t id) {
  if (locked_) return Change::CardError;
  const ReadingProfile* old = find(id);
  if (old == nullptr) return Change::NotFound;
  std::vector<ReadingProfile> next;
  if (!copyProfiles(next, 0)) return Change::CardError;

  next.erase(next.begin() + (old - profiles_.data()));
  return commit(next, nextId_);
}

bool ReadingProfiles::copyProfiles(std::vector<ReadingProfile>& out, const size_t extra) const {
  const size_t room = profiles_.size() + extra;
  if (!heapHoldsProfiles(room)) {
    LOG_ERR("RPR", "No memory to change the profiles");
    return false;
  }
  out.reserve(room);
  out.insert(out.end(), profiles_.begin(), profiles_.end());
  return true;
}

ReadingProfiles::Change ReadingProfiles::commit(std::vector<ReadingProfile>& profiles, const uint8_t nextId) {
  if (appearedSinceLoad()) return Change::CardError;
  if (!writeFile(profiles, nextId)) return Change::CardError;
  fileMissing_ = false;
  asideMissing_ = false;
  profiles_.swap(profiles);
  nextId_ = nextId;
  noteDefaults();
  return Change::Ok;
}

// Storage.exists() opens the path, so a card that does not answer reads as "no file". What load() did not find and is
// there now was never read: writing would destroy it.
bool ReadingProfiles::appearedSinceLoad() const {
  const bool appeared = (fileMissing_ && Storage.exists(kPath)) ||
                        (asideMissing_ && Storage.exists((std::string(kPath) + FileReplace::kAsideSuffix).c_str()));
  if (appeared) {
    // What was noted then is not what the card holds.
    knownDefaults_.store(0, std::memory_order_relaxed);
    LOG_ERR("RPR", "Not writing %s: a file that loading did not find is there now", kPath);
  }
  return appeared;
}

// The first free id from nextId_ on; past kMaxId, the lowest free one. There are far fewer profiles than ids.
uint8_t ReadingProfiles::freeId() const {
  for (unsigned id = std::max<unsigned>(nextId_, 1); id <= kMaxId; ++id) {
    if (find(static_cast<uint8_t>(id)) == nullptr) return static_cast<uint8_t>(id);
  }
  uint8_t id = 1;
  while (find(id) != nullptr) ++id;
  return id;
}
