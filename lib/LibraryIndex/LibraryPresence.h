#pragma once

#include <cstddef>
#include <cstdint>

class LibraryIndexReader;

// Whether the book index knows the books a folder listing shows, by identity (LibraryKeys::bookIdentity):
// one it does not know was put on the card since, whatever its date.
namespace LibraryPresence {

// True when the index lacks one of `identities`, which this sorts: its records are in identity order,
// so one pass over them answers for all. Give the reader a read window first (setReadWindow). False
// when a record cannot be read: that says nothing about the books.
bool anyMissing(LibraryIndexReader& index, uint32_t* identities, size_t count);

}  // namespace LibraryPresence
