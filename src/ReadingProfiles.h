#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "BookReaderOverrides.h"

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
// drops the object when it is done: nothing is kept in RAM between uses.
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

  // What all() and find() give is good until the next change.
  std::span<const ReadingProfile> all() const { return profiles_; }
  const ReadingProfile* find(uint8_t id) const;

  // Each change writes the file, and is Ok only when it is on the card; otherwise the object stays as it was. A name
  // is cut to kMaxNameBytes at a whole character.
  Change add(std::string_view name, const BookReaderOverrides& values, uint8_t& id);
  Change update(const ReadingProfile& profile);  // by id
  Change remove(uint8_t id);

 private:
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
