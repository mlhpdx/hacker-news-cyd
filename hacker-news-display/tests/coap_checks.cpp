#include "../src/coap.h"
#include "../src/hn_content.h"
#include <assert.h>
#include <stdio.h>

int main() {
  auto unavailable = [](const char* text) {
    return hn::isUnavailableContent(reinterpret_cast<const uint8_t*>(text), strlen(text));
  };
  const char* placeholders[] = {"[delayed]", "[dead]", "[flagged]"};
  for (const char* placeholder : placeholders) {
    char content[64];
    assert(unavailable(placeholder));
    snprintf(content, sizeof(content), "*somedude*\n%s", placeholder);
    assert(unavailable(content));
    snprintf(content, sizeof(content), "*somedude*\r\n \n%s \t\r\n", placeholder);
    assert(unavailable(content));
  }
  assert(unavailable("*somedude*\n \t\n"));
  assert(!unavailable("*somedude*\nA normal post mentioning [dead]."));
  assert(!unavailable("*somedude*\n[flagged] is a moderation label."));
  assert(!unavailable("*somedude*\n[dead]\nMore actual content."));
  assert(!unavailable("*somedude\n[dead]"));
  const uint8_t bounded[] = {'[', 'd', 'e', 'a', 'd', ']', '!'};
  assert(hn::isUnavailableContent(bounded, sizeof(bounded) - 1));
  assert(!hn::isUnavailableContent(bounded, sizeof(bounded)));

  uint8_t bytes[128];
  coap::Message message;
  size_t size = coap::get(bytes, sizeof(bytes), 0x1234, 0xaabbccdd, "items", nullptr, "since=12345678", 50);
  const uint8_t expected[] = {
    0x44, 1, 0x12, 0x34, 0xaa, 0xbb, 0xcc, 0xdd,
    0xb5, 'i', 't', 'e', 'm', 's',
    0x4d, 1, 's', 'i', 'n', 'c', 'e', '=', '1', '2', '3', '4', '5', '6', '7', '8', 0x21, 50
  };
  assert(size == sizeof(expected) && memcmp(bytes, expected, size) == 0);
  assert(coap::get(bytes, 8, 1, 1, "items", nullptr, "since=0", 50) == 0);
  size = coap::get(bytes, sizeof(bytes), 1, 2, "items", "100", nullptr, 0);
  assert(bytes[size - 1] == 0x60);

  const uint8_t response[] = {0x64, 69, 0x12, 0x34, 0xaa, 0xbb, 0xcc, 0xdd, 0xc1, 50, 0x20, 0xff, '{', '}'};
  assert(coap::decode(response, sizeof(response), message));
  assert(message.type == 2 && message.code == 69 && message.id == 0x1234);
  assert(message.tokenLength == 4 && message.contentFormat == 50 && message.payloadLength == 2);
  for (size_t i = 0; i < 8; ++i) assert(!coap::decode(response, i, message));
  const uint8_t ping[] = {0x70, 0, 0, 1};
  assert(coap::decode(ping, sizeof(ping), message));
  const uint8_t badVersion[] = {0x24, 69, 0, 1};
  assert(!coap::decode(badVersion, sizeof(badVersion), message));
  const uint8_t badToken[] = {0x69, 69, 0, 1};
  assert(!coap::decode(badToken, sizeof(badToken), message));
  const uint8_t badOption[] = {0x60, 69, 0, 1, 0xd1};
  assert(!coap::decode(badOption, sizeof(badOption), message));
  const uint8_t reserved[] = {0x60, 69, 0, 1, 0xf0};
  assert(!coap::decode(reserved, sizeof(reserved), message));
  const uint8_t emptyPayload[] = {0x60, 69, 0, 1, 0xff};
  assert(!coap::decode(emptyPayload, sizeof(emptyPayload), message));
  const uint8_t unknownCritical[] = {0x60, 69, 0, 1, 0x10};
  assert(!coap::decode(unknownCritical, sizeof(unknownCritical), message));
  const uint8_t block[] = {0x60, 69, 0, 1, 0xd0, 10};
  assert(!coap::decode(block, sizeof(block), message));
  const uint8_t invalidEmpty[] = {0x61, 0, 0, 1, 0};
  assert(!coap::decode(invalidEmpty, sizeof(invalidEmpty), message));
  assert(coap::displayDelay(100, 103, 1) == 3000);
  assert(coap::displayDelay(100, 100, 1) == 2000);
  assert(coap::displayDelay(100, 99, 1) == 2000);
  assert(coap::displayDelay(0, 9999999999ULL, 1) == UINT32_MAX - 1);
  assert(coap::displayDelay(0, UINT64_MAX, 1) == UINT32_MAX - 1);
  assert(coap::displayDelay(100, 103, 0) == 3000);
  assert(coap::displayDelay(100, 103, 11) == 1500);
  assert(coap::displayDelay(100, 110, 31) == 2500);
  assert(coap::displayDelay(100, 110, SIZE_MAX) == 2500);
  assert(coap::displayDelay(100, 100, 40) == 1000);
  assert(coap::displayDelay(100, 99, 40) == 1000);
  for (size_t queued = 2; queued <= 40; ++queued) {
    assert(coap::displayDelay(100, 103, queued) <= coap::displayDelay(100, 103, queued - 1));
    assert(coap::displayDelay(100, 103, queued) >= 1000);
  }

  // Model four-second arrivals and a 500 ms content fetch over ten minutes.
  auto simulate = [](bool adaptive) {
    size_t produced = 5, displayed = 1;
    uint32_t displayedAt = 0, responseAt = 0;
    for (uint32_t now = 100; now <= 600000; now += 100) {
      if (now % 4000 == 0) ++produced;
      if (responseAt != 0 && now >= responseAt) {
        ++displayed;
        displayedAt = now;
        responseAt = 0;
      }
      size_t queued = produced - displayed;
      if (queued > 0 && responseAt == 0 &&
          now - displayedAt >= coap::displayDelay(displayed * 4, (displayed + 1) * 4, adaptive ? queued : 1))
        responseAt = now + 500;
    }
    return produced - displayed;
  };
  size_t baselineBacklog = simulate(false), adaptiveBacklog = simulate(true);
  assert(adaptiveBacklog < 5 && adaptiveBacklog * 2 < baselineBacklog);
  printf("CoAP codec and adaptive cadence checks passed. Simulated backlog: %u -> %u items.\n",
         unsigned(baselineBacklog), unsigned(adaptiveBacklog));
}
