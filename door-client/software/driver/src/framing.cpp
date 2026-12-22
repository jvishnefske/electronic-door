#include "framing.h"

FrameDecoder::FrameDecoder() : buffer{}, index(0), escaping(false), overflow(false)  {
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
      return FrameStatus::Pending;
    }
    if (b == B_START)  {
      bool dropped = this->index > 0 || this->overflow;
      this->Reset();
      return dropped ? FrameStatus::Discarded : FrameStatus::Pending;
    }
    if (b == B_STOP)  {
      return this->Finish(out);
    }
  }

  // Data byte (or an escaped reserved byte)
  this->escaping = false;
  if (this->index >= MAX_PACKET_SIZE)  {
    this->overflow = true;      // drop bytes until the next start or stop
    return FrameStatus::Pending;
  }
  this->buffer[this->index++] = b;
  return FrameStatus::Pending;
}

FrameStatus FrameDecoder::Finish(Packet* out)  {
  uint8_t received = this->index;
  bool overflowed = this->overflow;
  this->Reset();

  if (overflowed)  {
    return FrameStatus::Overflow;
  }
  if (received == 0)  {
    return FrameStatus::Pending;       // empty frame, e.g. back-to-back stop bytes
  }
  if (received < P_H_F_LENGTH)  {
    return FrameStatus::TooShort;
  }
  uint8_t payloadLength = this->buffer[4];
  if (payloadLength != received - P_H_F_LENGTH)  {
    return FrameStatus::BadLength;
  }

  out->SetTransID(this->buffer[0]);
  out->SetSrcAddr(this->buffer[1]);
  out->SetDestAddr(this->buffer[2]);
  out->SetMsg(this->buffer[3], &this->buffer[P_H_LENGTH], payloadLength);
  out->SetCRC((uint16_t)(this->buffer[received - 2] << 8) | this->buffer[received - 1]);
  return out->VerifyCRC() ? FrameStatus::Ok : FrameStatus::BadCrc;
}

uint8_t EncodeFrame(const Packet& packet, byte* array)  {
  uint8_t n = 0;
  array[n++] = B_START;
  n += packet.ToEscapedArray(&array[n]);
  array[n++] = B_STOP;
  return n;
}
