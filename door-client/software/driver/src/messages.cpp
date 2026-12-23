#include "messages.h"

void SetLightMode(struct lightMode* target, uint8_t mode, uint32_t color1, uint32_t color2, uint16_t period, uint16_t duration)  {
  target->mode = mode;
  target->color1 = color1;
  target->color2 = color2;
  target->period = period;
  target->duration = duration;
}

static inline uint16_t ReadBE16(const byte* p)  {
  return (uint16_t)((uint16_t)p[0] << 8 | p[1]);
}

bool ParseAddress(const Message& msg, uint8_t offset, uint8_t* address)  {
  if (msg.length <= offset)  {
    return false;
  }
  uint8_t value = msg.payload[offset];
  if (value == ADDR_MASTER || value == ADDR_BROADCAST)  {
    return false;
  }
  *address = value;
  return true;
}

bool ParseTune(const Message& msg, uint8_t offset, struct tune* out)  {
  if (msg.length < offset)  {
    return false;
  }
  auto count = static_cast<uint8_t>((msg.length - offset) / 2);
  if (count > TUNE_MAX_NOTES)  {
    return false;
  }
  out->length = count;
  for (uint8_t i = 0; i < TUNE_MAX_NOTES; i++)  {
    out->notes[i] = i < count ? msg.payload[offset + i] : 0;
    out->durations[i] = i < count ? msg.payload[offset + count + i] : 0;
  }
  return true;
}

bool ParseLightMode(const Message& msg, uint8_t offset, struct lightMode* out)  {
  if (msg.length < offset || msg.length - offset < LIGHT_MODE_FIELDS_LENGTH)  {
    return false;
  }
  const byte* p = &msg.payload[offset];
  out->mode = p[0];
  out->color1 = PackColor(p[1], p[2], p[3]);
  out->color2 = PackColor(p[4], p[5], p[6]);
  out->period = ReadBE16(&p[7]);
  out->duration = ReadBE16(&p[9]);
  return true;
}

bool ParseUnlockSeconds(const Message& msg, uint16_t* seconds)  {
  if (msg.length < 2)  {
    return false;
  }
  *seconds = ReadBE16(msg.payload);
  return true;
}

uint8_t ParseLcdText(const Message& msg, char* out, uint8_t capacity)  {
  if (capacity == 0)  {
    return 0;
  }
  uint8_t n = 0;
  while (n < msg.length && n + 1 < capacity && msg.payload[n] != 0)  {
    out[n] = (char)msg.payload[n];
    n++;
  }
  out[n] = '\0';
  return n;
}
