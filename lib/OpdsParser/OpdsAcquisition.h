#pragma once

#include <cstddef>

#include "OpdsEntry.h"

// What the feed parsers, Atom and JSON alike, make of a publication's acquisition links: which
// rels are the book itself, and which formats the reader can open.
namespace OpdsAcquisition {

// A Readium LCP license (license.lcpl): a library loan, whose book the LCP service makes of it
// (src/network/LcpClient.h).
inline constexpr char LCP_LICENSE_TYPE[] = "application/vnd.readium.lcp.license.v1.0+json";

// The downloads kept of one entry, which is held in memory whole. The reader opens seven formats; an entry names one
// more than once where other servers have it too. The format picker marks its last row where there may have been more.
inline constexpr size_t MAX_LINKS = 16;

// The publication itself: rel="http://opds-spec.org/acquisition", or its "/open-access" form. The
// other acquisition rels (buy, borrow, subscribe, sample) mostly lead to a shop or loan page.
bool isDirectRel(const char* rel);

// An OpdsAcquisitionLink if type and href name a format the reader opens, otherwise an empty one
// (formatKey ""). A direct download whose type names no format (none, empty, or the generic
// application/octet-stream) is judged by the file name its href ends in instead. An LCP license is
// format "lcp", saved as the EPUB it unlocks, when offerLoans; otherwise it is a type the reader
// does not open.
OpdsAcquisitionLink supportedLink(const char* type, const char* href, bool directDownload, bool offerLoans);

// A link the feed parsers take under any acquisition rel: a loan's license, when loans are offered.
// The license is the loan, so a borrow rel leads to the book here, not to a loan page.
bool isOfferedLoan(const char* type, bool offerLoans);

// True when entry already lists a download of candidate's href (trailing slashes aside).
bool hasEquivalentLink(const OpdsEntry& entry, const OpdsAcquisitionLink& candidate);

// Adds a link supportedLink() accepted, unless the entry has it already. The first one also becomes
// the entry's href, and makes the entry a BOOK. Returns false for a duplicate and for one more than MAX_LINKS.
bool addLink(OpdsEntry& entry, OpdsAcquisitionLink link);

}  // namespace OpdsAcquisition
