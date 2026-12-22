// Decodes arbitrary message payloads with every parser the firmware uses and
// checks bounds and field values.
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>

#include "fuzz_common.h"
#include "messages.h"

namespace {

void CheckAddress(const Message& msg, uint8_t offset) {
  uint8_t address = 0x42;
  bool ok = ParseAddress(msg, offset, &address);
  FuzzCheck(ok == (msg.length > offset && msg.payload[offset] != ADDR_MASTER &&
                   msg.payload[offset] != ADDR_BROADCAST));
  if (ok) {
    FuzzCheck(address == msg.payload[offset]);
  }
}

void CheckTuneNotes(const Message& msg, uint8_t offset, const struct tune& t) {
  for (uint8_t i = 0; i < TUNE_MAX_NOTES; i++) {
    if (i < t.length) {
      FuzzCheck(t.notes[i] == msg.payload[offset + i]);
      FuzzCheck(t.durations[i] == msg.payload[offset + t.length + i]);
    } else {
      FuzzCheck(t.notes[i] == 0 && t.durations[i] == 0);
    }
  }
}

void CheckTune(const Message& msg, uint8_t offset) {
  struct tune t;
  std::memset(&t, 0xA5, sizeof(t));
  if (!ParseTune(msg, offset, &t)) {
    FuzzCheck(msg.length < offset);
    return;
  }
  FuzzCheck(msg.length >= offset);
  FuzzCheck(t.length == (msg.length - offset) / 2);
  FuzzCheck(t.length <= TUNE_MAX_NOTES);
  CheckTuneNotes(msg, offset, t);
}

void CheckLightMode(const Message& msg, uint8_t offset) {
  struct lightMode mode;
  if (!ParseLightMode(msg, offset, &mode)) {
    FuzzCheck(msg.length < offset + LIGHT_MODE_FIELDS_LENGTH);
    return;
  }
  const byte* p = msg.payload + offset;
  FuzzCheck(msg.length >= offset + LIGHT_MODE_FIELDS_LENGTH);
  FuzzCheck(mode.mode == p[0]);
  FuzzCheck(mode.color1 == PackColor(p[1], p[2], p[3]));
  FuzzCheck(mode.color2 == PackColor(p[4], p[5], p[6]));
  FuzzCheck(mode.period == p[7] * 256 + p[8]);
  FuzzCheck(mode.duration == p[9] * 256 + p[10]);
}

// Text decoding with one capacity from 0 to one more than a full payload.
void CheckLcdText(const Message& msg, uint8_t capacity) {
  std::array<char, MAX_PAYLOAD_SIZE + 1> text;
  text.fill('X');
  uint8_t n = ParseLcdText(msg, text.data(), capacity);
  if (capacity == 0) {
    FuzzCheck(n == 0 && text[0] == 'X');
    return;
  }
  FuzzCheck(n < capacity);
  FuzzCheck(n <= msg.length);
  FuzzCheck(text[n] == '\0');
  FuzzCheck(std::find(text.begin(), text.end(), '\0') == text.begin() + n);
  FuzzCheck(std::memcmp(text.data(), msg.payload, n) == 0);
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  if (size < 1) {
    return 0;
  }
  auto length = static_cast<uint8_t>(size - 1 > MAX_PAYLOAD_SIZE ? MAX_PAYLOAD_SIZE : size - 1);
  Message msg;
  FuzzCheck(msg.SetMsg(data[0], length, data + 1));
  FuzzCheck(msg.length == length);

  for (uint8_t offset = 0; offset < 2; offset++) {
    CheckAddress(msg, offset);
    CheckTune(msg, offset);
    CheckLightMode(msg, offset);
  }

  uint16_t seconds = 0;
  FuzzCheck(ParseUnlockSeconds(msg, &seconds) == (length >= 2));

  for (uint8_t capacity = 0; capacity <= MAX_PAYLOAD_SIZE + 1; capacity++) {
    CheckLcdText(msg, capacity);
  }
  return 0;
}
