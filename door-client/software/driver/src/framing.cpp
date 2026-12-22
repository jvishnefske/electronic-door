#include "framing.h"

FrameDecoder::FrameDecoder()  {
  this->Reset();
  for (uint8_t i = 0; i < MAX_PACKET_SIZE; i++)  {
    this->buffer[i] = 0;
  }
}

void FrameDecoder::Reset()  {
  this->index = 0;
  this->escaping = false;
  this->overflow = false;
}

FrameStatus FrameDecoder::Push(byte b, Packet* out)  {
  if (!this->escaping)  {
    if (b == B_ESCAPE)  {
      this->escaping = true;
      return FRAME_PENDING;
    }
    if (b == B_START)  {
      bool dropped = this->index > 0 || this->overflow;
      this->Reset();
      return dropped ? FRAME_DISCARDED : FRAME_PENDING;
    }
    if (b == B_STOP)  {
      return this->Finish(out);
    }
  }

  // Data byte (or an escaped reserved byte)
  this->escaping = false;
  if (this->index >= MAX_PACKET_SIZE)  {
    this->overflow = true;      // drop bytes until the next start or stop
    return FRAME_PENDING;
  }
  this->buffer[this->index++] = b;
  return FRAME_PENDING;
}

FrameStatus FrameDecoder::Finish(Packet* out)  {
  uint8_t received = this->index;
  bool overflowed = this->overflow;
  this->Reset();

  if (overflowed)  {
    return FRAME_OVERFLOW;
  }
  if (received == 0)  {
    return FRAME_PENDING;       // empty frame, e.g. back-to-back stop bytes
  }
  if (received < P_H_F_LENGTH)  {
    return FRAME_TOO_SHORT;
  }
  uint8_t payloadLength = this->buffer[4];
  if (payloadLength != received - P_H_F_LENGTH)  {
    return FRAME_BAD_LENGTH;
  }

  out->SetTransID(this->buffer[0]);
  out->SetSrcAddr(this->buffer[1]);
  out->SetDestAddr(this->buffer[2]);
  out->SetMsg(this->buffer[3], &this->buffer[P_H_LENGTH], payloadLength);
  out->SetCRC((uint16_t)(this->buffer[received - 2] << 8) | this->buffer[received - 1]);
  return out->VerifyCRC() ? FRAME_OK : FRAME_BAD_CRC;
}

uint8_t EncodeFrame(const Packet& packet, byte* array)  {
  uint8_t n = 0;
  array[n++] = B_START;
  n += packet.ToEscapedArray(&array[n]);
  array[n++] = B_STOP;
  return n;
}
