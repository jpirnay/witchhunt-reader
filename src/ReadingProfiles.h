#pragma once

#include <Epub/BookFormat.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "BookReaderOverrides.h"

// What of a book decides which profile is its default.
struct BookTraits {
  BookFormat format = BookFormat::Epub;
  std::string language;          // the book's tag or its main part; "" for none, and for one that is not known yet
  bool rightToLeft = false;      // what its spine says (page-progression-direction), not what its language does
  bool languagePending = false;  // neither of the two is known yet
  bool operator==(const BookTraits&) const = default;
};

// A named set of reading settings that many books share.
struct ReadingProfile {
  // The books a profile is for without being picked: by file type, language or both.
  struct DefaultFor {
    enum class FileType : uint8_t { Any, Epub, Txt, Markdown };  // stored as a number: append only
    FileType fileType = FileType::Any;
    std::string language;      // the main part of a tag, lower case: "zh". "": any
    bool rightToLeft = false;  // only with a language
    // False for {Any, ""}: this profile is no default.
    bool any() const { return fileType != FileType::Any || !language.empty(); }
    bool operator==(const DefaultFor&) const = default;
  };
  uint8_t id = 0;
  std::string name;
  DefaultFor defaultFor;
  BookReaderOverrides values;  // its profileOverride is stored and read as -1
};

// The reading profiles in /.crosspoint/profiles.bin, layout in docs/file-formats.md. load() reads them and the caller
// drops the object when it is done: no profile is kept in RAM between uses (see neededFor()).
//
// A file that could not be read in full for a reason other than damage (a newer version, a card error, no heap) may
// hold profiles this object does not know, so the list is empty and no change ever writes over it.
class ReadingProfiles {
 public:
  static constexpr size_t kMaxProfiles = 8;
  static constexpr size_t kMaxNameBytes = 32;
  // The longest primary language subtag a tag can have (BCP 47).
  static constexpr size_t kMaxLanguageBytes = 8;
  static constexpr uint8_t kMaxId = BookReaderOverrides::kMaxProfileId;
  enum class Change : uint8_t { Ok, Full, NotFound, CardError };

  // Empty without a file.
  static ReadingProfiles load();

  // False when the file need not be read for a book of `format` whose choice (BookReaderOverrides::profileOverride) is
  // `choice`: None, or nothing picked while no profile's default could apply to the format. Which formats have one is
  // all that is kept between uses: what the last load() or change found, so a file changed from outside is seen at the
  // next of those.
  static bool neededFor(int8_t choice, BookFormat format);
  // False when no profile is a default for a language that a book of `format` could have. Kept in the same way, but the
  // file is read here while it is not known.
  static bool hasLanguageDefaultFor(BookFormat format);
  // Back to not knowing, as after a start. For host tests, which share one process.
  static void forgetDefaults() { knownDefaults_.store(0, std::memory_order_relaxed); }

  // Whether there is a file, or may be one, that could not be read: the list is empty for that reason, and every change
  // fails. Not for a damaged file: what can still be read of it is in the list.
  bool unreadable() const { return locked_; }

  // What all() and find() give is good until the next change.
  std::span<const ReadingProfile> all() const { return profiles_; }
  const ReadingProfile* find(uint8_t id) const;
  // The profile a book with `traits` takes when none is picked for it, else null: of those whose whole condition holds,
  // one for a file type before one for a language alone, then the one that says more.
  const ReadingProfile* defaultFor(const BookTraits& traits) const;
  // Whether the language of a book of `format` with the values `own` could decide which profile it takes: none is
  // picked for it, and one is the default for a language, for books of any type or of this one. Yes too often: a
  // default for the type alone comes before one for a language alone. The book's font is then loaded later than it
  // could be, but it is never a wrong one.
  bool languageCouldDecide(const BookReaderOverrides& own, BookFormat format) const;

  // Each change writes the file, and is Ok only when it is on the card; otherwise the object stays as it was. A name
  // is cut to kMaxNameBytes at a whole character.
  Change add(std::string_view name, const BookReaderOverrides& values, uint8_t& id);
  // By id. A default that another profile has is taken away from that one.
  Change update(const ReadingProfile& profile);
  Change remove(uint8_t id);

 private:
  // 0 while unknown. Else kDefaultsKnown and, per DefaultFor::FileType but Any, the bit 1 << type where a default could
  // apply to a book of that type, and that bit << kLanguageShift where one for a language could. The loop task and the
  // render task (openUiBookFonts()) both get here; each change is one store of the whole value, which needs no order
  // with other memory.
  static constexpr uint8_t kDefaultsKnown = 1;
  static constexpr uint8_t kLanguageShift = 3;
  static inline std::atomic<uint8_t> knownDefaults_{0};

  // load()'s work: fills this object, which is empty.
  void read();
  // Takes note of the file types this list, which is the file's, has a default for.
  void noteDefaults() const;
  // A copy of the list with room for `extra` more, for a change to be made in. False when the heap has no room.
  bool copyProfiles(std::vector<ReadingProfile>& out, size_t extra) const;
  // Writes `profiles` to the card and, only when they are there, takes them and `nextId` as this object's.
  Change commit(std::vector<ReadingProfile>& profiles, uint8_t nextId);
  uint8_t freeId() const;
  bool appearedSinceLoad() const;

  std::vector<ReadingProfile> profiles_;
  // The id the next profile gets, so that a removed one's is not handed out again while books may still name it.
  uint8_t nextId_ = 1;
  // The file on the card was not read and must not be written.
  bool locked_ = false;
  // What load() looked for and did not find, until a write has succeeded.
  bool fileMissing_ = false;
  bool asideMissing_ = false;
};
