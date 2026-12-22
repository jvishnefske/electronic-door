#ifndef FUZZ_COMMON_H
#define FUZZ_COMMON_H

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "framing.h"
#include "packetqueue.h"

// Oracle failure: print and abort so libFuzzer records the input.
#define FUZZ_CHECK(cond)                                                      \
  do {                                                                        \
    if (!(cond)) {                                                            \
      std::fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__,   \
                   #cond);                                                    \
      std::abort();                                                           \
    }                                                                         \
  } while (0)

inline bool SamePacket(const Packet& a, const Packet& b) {
  return a.TransID() == b.TransID() && a.SrcAddr() == b.SrcAddr() &&
         a.DestAddr() == b.DestAddr() && a.Func() == b.Func() &&
         a.MsgLength() == b.MsgLength() && a.CRC() == b.CRC() &&
         std::memcmp(a.Msg().payload, b.Msg().payload, a.MsgLength()) == 0;
}

// Encodes packet as a frame and decodes it with a fresh decoder; the frame
// must decode to exactly one FRAME_OK, on its last byte, equal to packet.
inline void CheckRoundTrip(const Packet& packet) {
  byte frame[MAX_ESCAPED_SIZE + 2];
  uint8_t n = EncodeFrame(packet, frame);
  FUZZ_CHECK(n == packet.EscapedSize() + 2);
  FUZZ_CHECK(n <= sizeof(frame));
  FrameDecoder decoder;
  Packet decoded;
  for (uint8_t i = 0; i < n; i++) {
    FrameStatus status = decoder.Push(frame[i], &decoded);
    if (i + 1 < n) {
      FUZZ_CHECK(status == FRAME_PENDING);
    } else {
      FUZZ_CHECK(status == FRAME_OK);
    }
  }
  FUZZ_CHECK(SamePacket(packet, decoded));
}

#endif
