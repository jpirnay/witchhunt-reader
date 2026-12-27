#pragma once

#include <ArduinoJson.h>
#include <WString.h>

#include <cstdint>

// A JsonDocument written to the card whole, or not at all, and read back with a card error told from a missing file.
//
// Two allocations can fail on the way to the file without an error: the document's own, while it is
// filled (doc.overflowed() reports it), and the String's, while serializeJson() appends to it.
// ArduinoJson's String writer drops what the String cannot take and carries on, so on a heap with no
// block big enough the String ends short. Storage.writeFile() then swaps that in as a complete file:
// a truncated settings.json or wifi.json reads back as a parse error, and every setting or saved
// network is gone. The String's length is therefore checked against measureJson().
//
// From matcha-reader PR #315 and PR #508 by Eszter Schuffert: the check settings.json had, given to
// every JSON file the firmware writes.
namespace JsonFile {

// Serialises doc into out. False, logged under tag with `path` as the file it was for, when the
// document ran out of memory as it was built or out could not hold all of it.
bool serializeWhole(const char* tag, const char* path, const JsonDocument& doc, String& out);

// What reading a file gave.
enum class Loaded : uint8_t {
  Yes,     // `doc` holds it
  None,    // there is no such file, or it is empty: a first start
  Broken,  // read to its end, and what it says is not JSON
  Unread,  // it is there, or may be, and could not be read: the card gave an error, the heap was short, or it is longer
           // than any the firmware saves this way
};

// Reads the file at `path` into `doc`, a second time when the first one fails. Everything but Yes is logged under tag
// and leaves `doc` empty.
Loaded read(const char* tag, const char* path, JsonDocument& doc);

// read() for a store that holds the file's content in RAM and saves all of it with save(). `path` must outlive the
// program (a constant).
//
// A store whose file could not be read comes up on its defaults, and its next save used to put them over the file:
// one card error at a start cost every saved network. save() therefore refuses such a file (see there), until a later
// load() has read it. A load that fails when an earlier one gave the content (File Transfer reads wifi.json again)
// changes nothing: the store still holds what it had.
Loaded load(const char* tag, const char* path, JsonDocument& doc);

// read() for a change to a file that no store holds in RAM: it is read for every use, and saved whole. False when it
// could not be read and stands: a save now would lose what it says. One whose content stays unreadable is moved out of
// the way as save() does it, and `doc` is empty, or it could never be changed again.
bool readToChange(const char* tag, const char* path, JsonDocument& doc);

// serializeWhole(), then Storage.writeFile(path). False when either fails; a refused save leaves the
// file on the card as it was. One that failed for the card is noted (FailedSaves.h), and the reader is told.
//
// A file that load() could not read is read once more first. Readable now, it stands and the save is refused: the
// store does not hold what it says, and the next start does. Its content still unreadable, it is moved to
// <path>.unread (RecordFile::setAside()) and the save goes through, so that a file gone bad does not keep the reader
// from saving ever again.
bool save(const char* tag, const char* path, const JsonDocument& doc);

// Puts back the JSON files of `folder` that a save cut short left as <file>.json.bak alone.
//
// Storage.writeFile() renames the old file to <path>.bak before the new one moves in, so a reset or a
// power cut between the two leaves it under that name only. The stores ask whether their file exists and
// take its absence for a first start: the reader came up on defaults, or without its saved networks, and
// the next save put those over the .bak. A .bak beside its file is what a cut after the second rename
// left, and goes: were it to stay, it would bring the file back once that was removed on purpose.
//
// Reads the whole folder, so setup() calls it only after a session that may have been cut.
void recoverCutSaves(const char* folder);

}  // namespace JsonFile
