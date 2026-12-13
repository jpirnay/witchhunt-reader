#pragma once

#include <string>
#include <vector>

/**
 * Type of OPDS entry.
 */
enum class OpdsEntryType {
  NAVIGATION,  // Link to another catalog
  BOOK         // Downloadable book
};

struct OpdsAcquisitionLink {
  std::string href;
  std::string mimeType;
  std::string formatKey;
  std::string fileExtension;
};

/**
 * Represents an entry from an OPDS feed (either a navigation link or a book), whichever feed
 * format (OPDS 1.x Atom or OPDS 2.0 JSON) it came from.
 */
struct OpdsEntry {
  OpdsEntryType type = OpdsEntryType::NAVIGATION;
  std::string title;
  std::string author;  // Only for books
  std::string href;    // Navigation URL or epub download URL
  std::string id;
  std::string summary;  // Short description from <summary> or <content>, books only
  // Empty on a BOOK the catalog offers only in formats the reader cannot open; href is then one
  // of those downloads.
  std::vector<OpdsAcquisitionLink> acquisitionLinks;
  std::string imageHref;  // Cover image URL (rel="http://opds-spec.org/image"), books only
};

// Legacy alias for backward compatibility
using OpdsBook = OpdsEntry;
