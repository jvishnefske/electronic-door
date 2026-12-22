// Builds packets from arbitrary field values, checks encode/decode round trip,
// and that a frame decodes after arbitrary line noise followed by two stop bytes.
#include <cstddef>
#include <cstdint>

#include "fuzz_common.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  if (size < P_H_LENGTH) {
    return 0;
  }
  Packet packet;
  packet.SetTransID(data[0]);
  packet.SetSrcAddr(data[1]);
  packet.SetDestAddr(data[2]);
  byte function = data[3];
  byte length = data[4];
  const uint8_t* rest = data + P_H_LENGTH;
  size_t restSize = size - P_H_LENGTH;

  bool fits = length <= MAX_PAYLOAD_SIZE && length <= restSize;
  bool accepted = packet.SetMsg(function, rest, fits ? length : MAX_PAYLOAD_SIZE + 1);
  FuzzCheck(accepted == fits);
  FuzzCheck(packet.MsgLength() <= MAX_PAYLOAD_SIZE);
  if (!accepted) {
    FuzzCheck(packet.MsgLength() == 0);
  }
  packet.SetCRC(packet.ComputeCRC());
  FuzzCheck(packet.VerifyCRC());
  CheckRoundTrip(packet);

  // Noise, then two stop bytes, always resynchronise the decoder.
  size_t used = fits ? length : 0;
  FrameDecoder decoder;
  Packet scratch;
  for (size_t i = used; i < restSize; i++) {
    decoder.Push(rest[i], &scratch);
  }
  decoder.Push(B_STOP, &scratch);
  decoder.Push(B_STOP, &scratch);
  std::array<byte, MAX_ESCAPED_SIZE + 2> frame{};
  uint8_t n = EncodeFrame(packet, frame.data());
  FrameStatus status = FrameStatus::Pending;
  for (uint8_t i = 0; i < n; i++) {
    status = decoder.Push(frame[i], &scratch);
  }
  FuzzCheck(status == FrameStatus::Ok);
  FuzzCheck(SamePacket(packet, scratch));
  return 0;
}
