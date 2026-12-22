// Decodes arbitrary message payloads with every parser the firmware uses and
// checks bounds and field values.
#include <cstddef>
#include <cstdint>
#include <cstring>

#include "fuzz_common.h"
#include "messages.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  if (size < 1) {
    return 0;
  }
  uint8_t length = static_cast<uint8_t>(size - 1 > MAX_PAYLOAD_SIZE ? MAX_PAYLOAD_SIZE : size - 1);
  Message msg;
  FUZZ_CHECK(msg.SetMsg(data[0], length, data + 1));
  FUZZ_CHECK(msg.length == length);

  for (uint8_t offset = 0; offset < 2; offset++) {
    uint8_t address = 0x42;
    bool ok = ParseAddress(msg, offset, &address);
    FUZZ_CHECK(ok == (length > offset && msg.payload[offset] != ADDR_MASTER &&
                      msg.payload[offset] != ADDR_BROADCAST));
    if (ok) {
      FUZZ_CHECK(address == msg.payload[offset]);
    }

    struct tune t;
    std::memset(&t, 0xA5, sizeof(t));
    if (ParseTune(msg, offset, &t)) {
      FUZZ_CHECK(length >= offset);
      FUZZ_CHECK(t.length == (length - offset) / 2);
      FUZZ_CHECK(t.length <= TUNE_MAX_NOTES);
      for (uint8_t i = 0; i < TUNE_MAX_NOTES; i++) {
        if (i < t.length) {
          FUZZ_CHECK(t.notes[i] == msg.payload[offset + i]);
          FUZZ_CHECK(t.durations[i] == msg.payload[offset + t.length + i]);
        } else {
          FUZZ_CHECK(t.notes[i] == 0 && t.durations[i] == 0);
        }
      }
    } else {
      FUZZ_CHECK(length < offset);
    }

    struct lightMode mode;
    if (ParseLightMode(msg, offset, &mode)) {
      const byte* p = msg.payload + offset;
      FUZZ_CHECK(length >= offset + LIGHT_MODE_FIELDS_LENGTH);
      FUZZ_CHECK(mode.mode == p[0]);
      FUZZ_CHECK(mode.color1 == PackColor(p[1], p[2], p[3]));
      FUZZ_CHECK(mode.color2 == PackColor(p[4], p[5], p[6]));
      FUZZ_CHECK(mode.period == ((p[7] << 8) | p[8]));
      FUZZ_CHECK(mode.duration == ((p[9] << 8) | p[10]));
    } else {
      FUZZ_CHECK(length < offset + LIGHT_MODE_FIELDS_LENGTH);
    }
  }

  uint16_t seconds = 0;
  FUZZ_CHECK(ParseUnlockSeconds(msg, &seconds) == (length >= 2));

  // Text decoding with every capacity from 0 to one more than a full payload.
  for (uint8_t capacity = 0; capacity <= MAX_PAYLOAD_SIZE + 1; capacity++) {
    char text[MAX_PAYLOAD_SIZE + 1];
    std::memset(text, 'X', sizeof(text));
    uint8_t n = ParseLcdText(msg, text, capacity);
    if (capacity == 0) {
      FUZZ_CHECK(n == 0 && text[0] == 'X');
      continue;
    }
    FUZZ_CHECK(n < capacity);
    FUZZ_CHECK(n <= length);
    FUZZ_CHECK(text[n] == '\0');
    FUZZ_CHECK(std::strlen(text) == n);
    FUZZ_CHECK(std::memcmp(text, msg.payload, n) == 0);
  }
  return 0;
}
