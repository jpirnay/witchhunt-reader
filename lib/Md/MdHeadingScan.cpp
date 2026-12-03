#include "MdHeadingScan.h"

#include <MdParser.h>

#include <algorithm>
#include <cstring>

namespace {
// Length of the UTF-8 sequence a lead byte starts; 1 for ASCII and for a byte that is not a lead.
size_t sequenceLength(uint8_t lead) {
  if (lead >= 0xF0) return 4;
  if (lead >= 0xE0) return 3;
  if (lead >= 0xC0) return 2;
  return 1;
}

std::string flattenHeadingText(const MdParser::ParsedLine& parsed) {
  std::string result;
  for (const auto& span : parsed.spans) {
    result += span.text;
  }
  return result;
}
}  // namespace

void MdHeadingScan::reset() {
  line_.clear();
  lineStart_ = 0;
  open_ = false;
  truncated_ = false;
  inCodeBlock_ = false;
}

void MdHeadingScan::feed(const uint8_t* bytes, size_t len, size_t offset) {
  size_t pos = 0;
  while (pos < len) {
    if (!open_) {
      open_ = true;
      lineStart_ = offset + pos;
    }
    const void* nl = memchr(bytes + pos, '\n', len - pos);
    const size_t end = nl ? static_cast<size_t>(static_cast<const uint8_t*>(nl) - bytes) : len;

    const size_t room = line_.size() < MAX_SCANNED_LINE ? MAX_SCANNED_LINE - line_.size() : 0;
    const size_t take = std::min(room, end - pos);
    line_.append(reinterpret_cast<const char*>(bytes + pos), take);
    if (take < end - pos) truncated_ = true;

    if (!nl) return;
    endLine();
    pos = end + 1;
  }
}

void MdHeadingScan::finish() {
  if (open_) endLine();
}

void MdHeadingScan::endLine() {
  if (truncated_) {
    // Never keep a lead byte without all of its continuation bytes.
    size_t i = line_.size();
    while (i > 0 && (static_cast<uint8_t>(line_[i - 1]) & 0xC0) == 0x80) i--;
    if (i > 0 && i - 1 + sequenceLength(static_cast<uint8_t>(line_[i - 1])) > line_.size()) {
      line_.resize(i - 1);
    }
  } else if (!line_.empty() && line_.back() == '\r') {
    line_.pop_back();
  }

  if (MdParser::isCodeFence(line_)) {
    inCodeBlock_ = !inCodeBlock_;
  }
  const MdParser::ParsedLine parsed = MdParser::parseLine(line_, inCodeBlock_);
  int level = 0;
  switch (parsed.blockType) {
    case MdParser::BlockType::Header1:
      level = 1;
      break;
    case MdParser::BlockType::Header2:
      level = 2;
      break;
    case MdParser::BlockType::Header3:
      level = 3;
      break;
    default:
      break;
  }
  if (level != 0) {
    out_.push_back({lineStart_, level, flattenHeadingText(parsed)});
  }

  line_.clear();
  open_ = false;
  truncated_ = false;
}
