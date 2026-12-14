#pragma once

#include <cstdint>
#include <string>

// How the book index tells books and authors apart and orders authors. Pure functions.
namespace LibraryKeys {

// Text folded for comparison: ASCII lowercased, Latin-1 and Latin Extended-A letters reduced to their
// base letter ("Ö" -> "o", "ß" -> "ss", "Ł" -> "l"), combining marks dropped (so a decomposed name
// from macOS folds like its composed form), whitespace runs collapsed to one space and trimmed.
// Other characters pass through unchanged.
std::string fold(const std::string& text);

// The name an author is filed under, readable, surname first -- what the Authors list shows: the
// book's file-as when it has one; a name that already holds a comma as it is; otherwise the last word
// moved to the front ("Terry Pratchett" -> "Pratchett, Terry"). Runs of whitespace become one space,
// with none at either end, and a single comma is followed by one ("Abel,Barbara" -> "Abel, Barbara"),
// so an author written both ways shows one way whichever entry is kept.
std::string authorFilingName(const std::string& name, const std::string& fileAs);

// A filing name's sort key: folded, with commas and full stops dropped, so "Le Guin, Ursula K." and a
// file-as of "Le Guin Ursula K" are one key.
std::string filingKey(const std::string& filing);

// One author across books: FNV-1a of the folded name with only its letters and digits (and any other
// script) kept, a name holding one comma read surname first. So the same name in another case,
// accent form, spacing or punctuation ("J.R.R." / "J. R. R."), or written "Abel,Barbara" in one book
// and "Barbara Abel" in another, still groups. A name with nothing of that is library::AUTHOR_UNKNOWN;
// no name hashes to that or to library::AUTHOR_PENDING. How it is made is library::AUTHOR_KEYS_REVISION:
// change one, change the other.
uint32_t authorHash(const std::string& name);

// One book across folders: FNV-1a of the filename, ASCII-lowercased, then its size. A book moved to
// another folder, or renamed only in case, stays the same book; so are two copies of it.
uint32_t bookIdentity(const char* fileName, uint32_t size);

}  // namespace LibraryKeys
