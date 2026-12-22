#ifndef FRAMING_H
#define FRAMING_H

#include "platform.h"
#include "packetqueue.h"

// Result of feeding one byte from the RS-485 bus to a FrameDecoder.
enum FrameStatus  {
  FRAME_PENDING,      // byte consumed, no complete frame yet
  FRAME_OK,           // a complete frame with valid length and CRC is in *out
  FRAME_DISCARDED,    // a start byte arrived while a frame was half received
  FRAME_TOO_SHORT,    // stop byte after fewer than P_H_F_LENGTH bytes
  FRAME_BAD_LENGTH,   // length byte does not match the received payload size
  FRAME_BAD_CRC,      // CRC does not match
  FRAME_OVERFLOW      // more than MAX_PACKET_SIZE bytes between start and stop
};

// Byte-at-a-time decoder for frames of the form
//   B_START, escaped(transID, src, dest, function, length, payload..., crcHi, crcLo), B_STOP
// where B_START, B_STOP and B_ESCAPE inside the frame are preceded by B_ESCAPE.
class FrameDecoder  {
  public:
    FrameDecoder();
    void Reset();
    // *out is only meaningful when FRAME_OK is returned.
    FrameStatus Push(byte b, Packet* out);

  private:
    FrameStatus Finish(Packet* out);

    byte buffer[MAX_PACKET_SIZE];
    uint8_t index;
    bool escaping;
    bool overflow;
};

// Writes B_START, the escaped packet and B_STOP to array, which must hold
// MAX_ESCAPED_SIZE + 2 bytes. Returns the number of bytes written.
uint8_t EncodeFrame(const Packet& packet, byte* array);

#endif
