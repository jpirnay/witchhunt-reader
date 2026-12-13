#include "OpdsFeedParser.h"

#include <Logging.h>
#include <Memory.h>

namespace {
const std::string kNone;
constexpr uint8_t UTF8_BOM[3] = {0xEF, 0xBB, 0xBF};

bool isJsonSpace(const uint8_t c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }
}  // namespace

bool OpdsFeedParser::selectParser(const uint8_t firstByte) {
  if (firstByte == '{') {
    json = makeUniqueNoThrow<Opds2Parser>();
    if (json) {
      json->onEntryParsed = std::move(onEntryParsed);
      json->offerLoans = offerLoans;
      LOG_DBG("OPDS", "Feed is OPDS 2.0 (JSON)");
    }
  } else {
    atom = makeUniqueNoThrow<OpdsParser>();
    if (atom) {
      atom->onEntryParsed = std::move(onEntryParsed);
      atom->offerLoans = offerLoans;
    }
  }
  if (!json && !atom) {
    LOG_ERR("OPDS", "OOM: feed parser");
    allocFailed = true;
    return false;
  }
  return true;
}

size_t OpdsFeedParser::write(const uint8_t c) { return write(&c, 1); }

size_t OpdsFeedParser::write(const uint8_t* data, size_t length) {
  const size_t consumed = length;
  if (allocFailed) return consumed;

  if (!atom && !json) {
    while (length > 0) {
      if (bomBytesSkipped < sizeof(UTF8_BOM) && *data == UTF8_BOM[bomBytesSkipped]) {
        ++bomBytesSkipped;
      } else if (!isJsonSpace(*data)) {
        break;
      }
      ++data;
      --length;
    }
    if (length == 0) return consumed;
    if (!selectParser(*data)) return consumed;
    if (atom && bomBytesSkipped > 0) {
      // yxml checks the XML declaration is the first thing in the document: what was skipped of the
      // BOM goes to it as it came.
      atom->write(UTF8_BOM, bomBytesSkipped);
    }
  }

  if (json) {
    json->write(data, length);
  } else {
    atom->write(data, length);
  }
  return consumed;
}

void OpdsFeedParser::flush() {
  if (json) json->flush();
  if (atom) atom->flush();
}

bool OpdsFeedParser::error() const {
  if (json) return json->error();
  if (atom) return atom->error();
  return true;  // nothing came, or the parser could not be made
}

const std::string& OpdsFeedParser::getSearchTemplate() const {
  if (json) return json->getSearchTemplate();
  return atom ? atom->getSearchTemplate() : kNone;
}

const std::string& OpdsFeedParser::getOsdUrl() const {
  if (json) return json->getOsdUrl();
  return atom ? atom->getOsdUrl() : kNone;
}

const std::string& OpdsFeedParser::getNextPageUrl() const {
  if (json) return json->getNextPageUrl();
  return atom ? atom->getNextPageUrl() : kNone;
}

const std::string& OpdsFeedParser::getPrevPageUrl() const {
  if (json) return json->getPrevPageUrl();
  return atom ? atom->getPrevPageUrl() : kNone;
}
