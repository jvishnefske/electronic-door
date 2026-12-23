#ifndef FUZZ_COMMON_H
#define FUZZ_COMMON_H

#include <array>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <source_location>

#include "framing.h"
#include "packetqueue.h"

// Oracle failure: report where and abort so libFuzzer records the input.
inline void FuzzCheck(bool ok, const std::source_location& where = std::source_location::current()) {
  if (!ok) {
    std::cerr << where.file_name() << ':' << where.line() << ": check failed\n";
    std::abort();
  }
}

inline bool SamePacket(const Packet& a, const Packet& b) {
  return a.TransID() == b.TransID() && a.SrcAddr() == b.SrcAddr() &&
         a.DestAddr() == b.DestAddr() && a.Func() == b.Func() &&
         a.MsgLength() == b.MsgLength() && a.CRC() == b.CRC() &&
         std::memcmp(a.Msg().payload, b.Msg().payload, a.MsgLength()) == 0;
}

// Encodes packet as a frame and decodes it with a fresh decoder; the frame
// must decode to exactly one FrameStatus::Ok, on its last byte, equal to packet.
inline void CheckRoundTrip(const Packet& packet) {
  std::array<byte, MAX_ESCAPED_SIZE + 2> frame{};
  uint8_t n = EncodeFrame(packet, frame.data());
  FuzzCheck(n == packet.EscapedSize() + 2);
  FuzzCheck(n <= frame.size());
  FrameDecoder decoder;
  Packet decoded;
  for (uint8_t i = 0; i < n; i++) {
    FrameStatus status = decoder.Push(frame[i], &decoded);
    FuzzCheck(status == (i + 1 < n ? FrameStatus::Pending : FrameStatus::Ok));
  }
  FuzzCheck(SamePacket(packet, decoded));
}

#endif
