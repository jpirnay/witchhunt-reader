#include "HtmlOut.h"

#include <Logging.h>

void HtmlOut::put(const std::string_view bytes) {
  for (const char c : bytes) {
    if (used_ == kBufferBytes) flush();
    buffer_[used_++] = static_cast<uint8_t>(c);
  }
}

void HtmlOut::escape(const std::string_view text) {
  for (const char c : text) {
    switch (c) {
      case '&':
        put("&amp;");
        break;
      case '<':
        put("&lt;");
        break;
      case '>':
        put("&gt;");
        break;
      default:
        put(std::string_view(&c, 1));
    }
  }
}

bool HtmlOut::finish() {
  put(kTextHtmlEnd);
  flush();
  return !failed_;
}

void HtmlOut::flush() {
  if (used_ != 0 && !failed_ && out_.write(buffer_.data(), used_) != used_) {
    LOG_ERR("TXT", "Writing the HTML failed");
    failed_ = true;
  }
  used_ = 0;
}
