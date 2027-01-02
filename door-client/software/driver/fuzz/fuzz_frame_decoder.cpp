// Streams arbitrary RS-485 bytes through FrameDecoder. Every accepted frame
// must be within bounds, carry a valid CRC and survive an encode/decode
// round trip unchanged.
#include <cstddef>
#include <cstdint>
#include <span>

#include "fuzz_common.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  FrameDecoder decoder;
  Packet packet;
  for (uint8_t byte : std::span(data, size)) {
    FrameStatus status = decoder.Push(byte, &packet);
    if (status == FrameStatus::Ok) {
      FuzzCheck(packet.MsgLength() <= MAX_PAYLOAD_SIZE);
      FuzzCheck(packet.Size() <= MAX_PACKET_SIZE);
      FuzzCheck(packet.VerifyCRC());
      CheckRoundTrip(packet);
    }
  }
  return 0;
}
