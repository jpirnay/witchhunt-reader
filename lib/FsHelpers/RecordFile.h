#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

// A small file that is one record, saved over and over: a book's progress.bin, after every page shown.
//
// Storage.openFileForWrite() empties a file as it opens it, and the new bytes are on the card only at the close. On an
// exFAT card the empty file is written out at once, so a reset or a power cut between the two left a progress.bin of no
// bytes, and the book opened at its start. (On FAT the old record happened to stay readable until the close.) Here the
// record goes over the old one, which holds until then.
//
// The gap was pointed out by matcha-reader #925 (Eszter Schuffert, @eszter007) and CrossInk 7bdd128e (Julia Nguyen),
// which close it with a spare copy and with two slots; neither is used here.
namespace RecordFile {

// Makes the file at `path`, whose folder must exist, hold exactly the `size` bytes at `record`. False when it could
// not, which is logged.
//
// A record that fits one sector (512 bytes; in an enciphered folder too, whose header is a sector of its own) is on
// the card whole or not at all. A save cut short leaves the old record or the new one, at worst without the end of
// the longer of the two: a format saved this way must read a record cut to a length it is ever saved at.
bool write(const char* moduleName, const std::string& path, const uint8_t* record, size_t size);

enum class Read : uint8_t {
  Whole,   // `record` holds the first `size` bytes of it: all of them, or `capacity`
  None,    // there is no such file, or it is empty
  Unread,  // it is there, or may be, and the card gave an error, which is logged: no reason to start it anew
};

// Reads the record, a second time when the first one fails.
Read read(const char* moduleName, const std::string& path, uint8_t* record, size_t capacity, size_t& size);

// What a file set aside has behind its name. BookCache::isReadingState() knows them: clearing a book's cache keeps it.
inline constexpr const char* const kUnreadSuffixes[] = {".unread", ".unread2", ".unread3"};

// Moves a file that cannot be read out of the way, to <path>.unread, or, where earlier ones are there, .unread2 or
// .unread3. Past those it is removed. False when the card failed: the file is still there then.
bool setAside(const char* moduleName, const std::string& path);

}  // namespace RecordFile
