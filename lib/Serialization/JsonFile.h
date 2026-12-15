#pragma once

#include <ArduinoJson.h>
#include <WString.h>

// A JsonDocument written to the card whole, or not at all.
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

// serializeWhole(), then Storage.writeFile(path). False when either fails; a refused save leaves the
// file on the card as it was.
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
