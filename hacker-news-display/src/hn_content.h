#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace hn {
inline bool isUnavailableContent(const uint8_t* content, size_t length) {
  const uint8_t* newline = static_cast<const uint8_t*>(memchr(content, '\n', length));
  if (newline && content[0] == '*') {
    size_t authorLength = size_t(newline - content);
    if (authorLength > 0 && content[authorLength - 1] == '\r') --authorLength;
    if (authorLength >= 2 && content[authorLength - 1] == '*') {
      size_t prefixLength = size_t(newline - content) + 1;
      content += prefixLength;
      length -= prefixLength;
    }
  }
  while (length > 0 && (content[0] == ' ' || content[0] == '\t' ||
                        content[0] == '\r' || content[0] == '\n')) {
    ++content;
    --length;
  }
  while (length > 0 && (content[length - 1] == ' ' || content[length - 1] == '\t' ||
                        content[length - 1] == '\r' || content[length - 1] == '\n')) --length;
  if (length == 0) return true;
  const char* placeholders[] = {"[delayed]", "[dead]", "[flagged]"};
  for (const char* placeholder : placeholders) {
    if (length == strlen(placeholder) && memcmp(content, placeholder, length) == 0) return true;
  }
  return false;
}
}
