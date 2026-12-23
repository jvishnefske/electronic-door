#ifndef MESSAGES_H
#define MESSAGES_H

// Bounds-checked decoding of message payloads received from the server.
// Pure functions so they can be unit tested and fuzzed on a host.

#include "platform.h"
#include "packetqueue.h"

constexpr uint8_t TUNE_MAX_NOTES = 30;  // Max number of notes in a tune
constexpr uint8_t LIGHT_MODE_FIELDS_LENGTH = 11;  // mode, rgb1, rgb2, period(2), duration(2)

struct tune  {
  uint8_t length;
  uint8_t notes[TUNE_MAX_NOTES];
  uint8_t durations[TUNE_MAX_NOTES];
};

struct lightMode  {
  uint8_t mode;
  uint32_t color1;
  uint32_t color2;
  uint16_t period;
  uint16_t duration;
};

// Same packing as Adafruit_NeoPixel::Color(r, g, b).
constexpr uint32_t PackColor(uint8_t r, uint8_t g, uint8_t b)  {
  return (static_cast<uint32_t>(r) << 16) | (static_cast<uint32_t>(g) << 8) | b;
}

// Fills in a light mode field by field. On AVR an initialised lightMode constant would be
// copied from RAM, so code that builds one from constants uses this instead.
void SetLightMode(struct lightMode* target, uint8_t mode, uint32_t color1, uint32_t color2, uint16_t period, uint16_t duration);

// payload[offset] is a device address. Master and broadcast addresses are refused.
bool ParseAddress(const Message& msg, uint8_t offset, uint8_t* address);

// payload[offset..] holds n notes followed by n durations, n = (length - offset) / 2.
bool ParseTune(const Message& msg, uint8_t offset, struct tune* out);

// payload[offset..offset+10]: mode, r1, g1, b1, r2, g2, b2, period (BE16), duration (BE16).
bool ParseLightMode(const Message& msg, uint8_t offset, struct lightMode* out);

// payload[0..1]: unlock time in seconds, big endian.
bool ParseUnlockSeconds(const Message& msg, uint16_t* seconds);

// Copies the payload as text into out (capacity bytes, at least 1), always
// NUL-terminated and cut at the first NUL. Returns the text length.
uint8_t ParseLcdText(const Message& msg, char* out, uint8_t capacity);

#endif
