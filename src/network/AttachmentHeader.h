#pragma once

#include <WString.h>

#include <cstring>

// The Content-Disposition header that makes a browser save the file at `path` (a path on the card) under its own name,
// however long. A quote, a backslash or a control character could end the name or the header early, so each becomes a
// '_': the path comes from the request.
inline String attachmentHeader(const char* path) {
  const char* const slash = std::strrchr(path, '/');
  const char* const name = slash ? slash + 1 : path;
  String header;
  header.reserve(sizeof("attachment; filename=\"\"") + std::strlen(name));
  header += "attachment; filename=\"";
  for (const char* c = name; *c != '\0'; ++c) {
    const auto byte = static_cast<unsigned char>(*c);
    header += *c == '"' || *c == '\\' || byte < 0x20 || byte == 0x7F ? '_' : *c;
  }
  header += '"';
  return header;
}
