#ifndef FRAMING_H
#define FRAMING_H

#include "platform.h"
#include "packetqueue.h"

// Result of feeding one byte from the RS-485 bus to a FrameDecoder.
enum class FrameStatus : uint8_t  {
  Pending,    // byte consumed, no complete frame yet
  Ok,         // a complete frame with valid length and CRC is in *out
  Discarded,  // a start byte arrived while a frame was half received
  TooShort,   // stop byte after fewer than P_H_F_LENGTH bytes
  BadLength,  // length byte does not match the received payload size
  BadCrc,     // CRC does not match
  Overflow    // more than MAX_PACKET_SIZE bytes between start and stop
};

// Byte-at-a-time decoder for frames of the form
//   B_START, escaped(transID, src, dest, function, length, payload..., crcHi, crcLo), B_STOP
// where B_START, B_STOP and B_ESCAPE inside the frame are preceded by B_ESCAPE.
class FrameDecoder  {
  public:
    FrameDecoder() = default;
    void Reset();
    // *out is only meaningful when FrameStatus::Ok is returned.
    FrameStatus Push(byte b, Packet* out);

  private:
    FrameStatus Finish(Packet* out);

    byte buffer[MAX_PACKET_SIZE] = {};
    uint8_t index = 0;
    bool escaping = false;
    bool overflow = false;
};

// Writes B_START, the escaped packet and B_STOP to array, which must hold
// MAX_ESCAPED_SIZE + 2 bytes. Returns the number of bytes written.
uint8_t EncodeFrame(const Packet& packet, byte* array);

#endif
