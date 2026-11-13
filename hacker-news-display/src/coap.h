#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace coap {
struct Message {
  uint8_t type;
  uint8_t code;
  uint16_t id;
  const uint8_t* token;
  uint8_t tokenLength;
  uint16_t contentFormat;
  const uint8_t* payload;
  size_t payloadLength;
};

inline bool readExtended(const uint8_t* bytes, size_t length, size_t& pos, uint8_t nibble, uint32_t& value) {
  value = nibble;
  if (nibble == 15) return false;
  if (nibble == 13) {
    if (pos >= length) return false;
    value = 13 + bytes[pos++];
  } else if (nibble == 14) {
    if (length - pos < 2) return false;
    value = 269 + (uint32_t(bytes[pos]) << 8) + bytes[pos + 1];
    pos += 2;
  }
  return true;
}

inline bool decode(const uint8_t* bytes, size_t length, Message& message) {
  if (length < 4 || (bytes[0] >> 6) != 1 || (bytes[0] & 15) > 8) return false;
  message.type = (bytes[0] >> 4) & 3;
  message.code = bytes[1];
  message.id = (uint16_t(bytes[2]) << 8) | bytes[3];
  message.tokenLength = bytes[0] & 15;
  if (length < size_t(4 + message.tokenLength)) return false;
  message.token = bytes + 4;
  message.contentFormat = UINT16_MAX;
  message.payload = nullptr;
  message.payloadLength = 0;
  size_t pos = 4 + message.tokenLength;
  uint32_t option = 0;
  while (pos < length && bytes[pos] != 0xff) {
    uint8_t header = bytes[pos++];
    uint32_t delta, size;
    if (!readExtended(bytes, length, pos, header >> 4, delta) ||
        !readExtended(bytes, length, pos, header & 15, size) ||
        size > length - pos || delta > 65535 - option) return false;
    option += delta;
    if (option == 12) {
      if (message.contentFormat != UINT16_MAX || size > 2) return false;
      message.contentFormat = 0;
      for (uint32_t i = 0; i < size; ++i)
        message.contentFormat = (message.contentFormat << 8) | bytes[pos + i];
    } else if ((option & 1) || option == 6) {
      return false;
    }
    pos += size;
  }
  if (pos < length) {
    if (++pos == length) return false;
    message.payload = bytes + pos;
    message.payloadLength = length - pos;
  }
  return message.code != 0 || (length == 4 && message.tokenLength == 0);
}

inline bool option(uint8_t* bytes, size_t capacity, size_t& pos, uint16_t delta, const char* text) {
  size_t length = strlen(text);
  if (delta > 12 || length > 268 || capacity - pos < 1 + (length >= 13 ? 1 : 0) + length) return false;
  bytes[pos++] = uint8_t((delta << 4) | (length < 13 ? length : 13));
  if (length >= 13) bytes[pos++] = uint8_t(length - 13);
  memcpy(bytes + pos, text, length);
  pos += length;
  return true;
}

inline size_t get(uint8_t* bytes, size_t capacity, uint16_t id, uint32_t token,
                  const char* resource, const char* argument, const char* query, uint8_t accept) {
  if (capacity < 8) return 0;
  bytes[0] = 0x44;
  bytes[1] = 1;
  bytes[2] = id >> 8;
  bytes[3] = uint8_t(id);
  for (int i = 0; i < 4; ++i) bytes[4 + i] = uint8_t(token >> (24 - 8 * i));
  size_t pos = 8;
  uint16_t previous = 11;
  if (!option(bytes, capacity, pos, 11, resource)) return 0;
  if (argument && !option(bytes, capacity, pos, 0, argument)) return 0;
  if (query) {
    if (!option(bytes, capacity, pos, 4, query)) return 0;
    previous = 15;
  }
  if (capacity - pos < size_t(accept == 0 ? 1 : 2)) return 0;
  bytes[pos++] = uint8_t(((17 - previous) << 4) | (accept == 0 ? 0 : 1));
  if (accept != 0) bytes[pos++] = accept;
  return pos;
}

inline uint32_t displayDelay(uint64_t previous, uint64_t next, size_t queuedItems) {
  uint64_t seconds = next > previous ? next - previous : 0;
  uint64_t milliseconds = seconds > (UINT32_MAX - 1) / 1000 ? UINT32_MAX - 1 : seconds * 1000;
  if (milliseconds < 2000) milliseconds = 2000;
  size_t backlog = queuedItems > 1 ? queuedItems - 1 : 0;
  if (backlog > 30) backlog = 30;
  milliseconds = milliseconds * 100 / (100 + backlog * 10);
  return milliseconds < 1000 ? 1000 : uint32_t(milliseconds);
}
}
