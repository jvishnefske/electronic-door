// Unit tests for the door client's RS-485 protocol code, built on a host.
#include <cstdio>
#include <cstring>
#include <vector>

#include "framing.h"
#include "messages.h"
#include "packetqueue.h"

static int failures = 0;

#define CHECK(cond)                                                    \
  do {                                                                 \
    if (!(cond)) {                                                     \
      std::printf("%s:%d: FAILED: %s\n", __FILE__, __LINE__, #cond);   \
      failures++;                                                      \
    }                                                                  \
  } while (0)

static std::vector<FrameStatus> Feed(FrameDecoder& decoder, const std::vector<byte>& bytes,
                                     Packet* out) {
  std::vector<FrameStatus> results;
  for (byte b : bytes) {
    FrameStatus s = decoder.Push(b, out);
    if (s != FRAME_PENDING) {
      results.push_back(s);
    }
  }
  return results;
}

static std::vector<byte> Encode(const Packet& p) {
  byte frame[MAX_ESCAPED_SIZE + 2];
  uint8_t n = EncodeFrame(p, frame);
  return std::vector<byte>(frame, frame + n);
}

static void TestCrcKnownVector() {
  const byte digits[] = {'1', '2', '3', '4', '5', '6', '7', '8', '9'};
  CHECK(Crc16Modbus(digits, sizeof(digits)) == 0x4B37);  // CRC-16/MODBUS check value
}

static void TestLegacyServerFrame() {
  // SEND_ID frame from server/software/plugins/mcp-plugin-super-serial/test-serial.js,
  // whose CRC was produced by the node `crc` package's crc16modbus.
  std::vector<byte> frame = {250, 42, 1, 0, 3, 7, 4, 27, 120, 122, 140, 51, 128, 205, 135, 251};
  FrameDecoder decoder;
  Packet p;
  std::vector<FrameStatus> r = Feed(decoder, frame, &p);
  CHECK(r.size() == 1 && r[0] == FRAME_OK);
  CHECK(p.TransID() == 42 && p.SrcAddr() == 1 && p.DestAddr() == 0);
  CHECK(p.Func() == 3 && p.MsgLength() == 7 && p.Msg().payload[6] == 128);
}

static void TestRoundTripWithEscapes() {
  const byte payload[] = {B_START, 1, B_STOP, B_ESCAPE, 2};
  Packet p(0x05, payload, sizeof(payload));
  p.SetTransID(B_ESCAPE);
  p.SetSrcAddr(ADDR_MASTER);
  p.SetDestAddr(9);
  p.SetCRC(p.ComputeCRC());
  std::vector<byte> frame = Encode(p);
  CHECK(frame.size() == static_cast<size_t>(p.EscapedSize()) + 2);
  CHECK(p.EscapedSize() >= p.Size() + 4);
  FrameDecoder decoder;
  Packet q;
  std::vector<FrameStatus> r = Feed(decoder, frame, &q);
  CHECK(r.size() == 1 && r[0] == FRAME_OK);
  CHECK(q.TransID() == B_ESCAPE && q.MsgLength() == sizeof(payload));
  CHECK(std::memcmp(q.Msg().payload, payload, sizeof(payload)) == 0);
}

static void TestMaxPacketCrc() {
  // ComputeCRC used to write the two CRC bytes past a VLA sized Size() - 2;
  // under ASan this test caught it.
  byte payload[MAX_PAYLOAD_SIZE];
  std::memset(payload, B_STOP, sizeof(payload));
  Packet p(0x04, payload, MAX_PAYLOAD_SIZE);
  CHECK(p.Size() == MAX_PACKET_SIZE);
  p.SetCRC(p.ComputeCRC());
  CHECK(p.VerifyCRC());
  std::vector<byte> frame = Encode(p);
  CHECK(frame.size() <= MAX_ESCAPED_SIZE + 2);
}

static void TestOversizedPayloadRefused() {
  byte payload[MAX_PAYLOAD_SIZE + 1] = {0};
  Packet p;
  CHECK(!p.SetMsg(0x04, payload, MAX_PAYLOAD_SIZE + 1));
  CHECK(p.MsgLength() == 0);
  Message m;
  CHECK(!m.SetMsg(0x04, 255, payload));
  CHECK(m.length == 0);
}

static void TestOverflowThenRecover() {
  // The old decoder kept writing past its 64 byte buffer.
  std::vector<byte> stream = {B_START};
  stream.insert(stream.end(), 200, 0x11);
  stream.push_back(B_STOP);
  Packet good(0x01, nullptr, 0);
  good.SetDestAddr(9);
  good.SetCRC(good.ComputeCRC());
  std::vector<byte> frame = Encode(good);
  stream.insert(stream.end(), frame.begin(), frame.end());
  FrameDecoder decoder;
  Packet p;
  std::vector<FrameStatus> r = Feed(decoder, stream, &p);
  CHECK(r.size() == 2 && r[0] == FRAME_OVERFLOW && r[1] == FRAME_OK);
  CHECK(p.Func() == 0x01 && p.DestAddr() == 9);
}

static void TestLengthByteChecked() {
  // Length byte 255 in a short frame: the old code copied 255 bytes into a
  // 57 byte payload before checking the length.
  std::vector<byte> frame = {B_START, 1, 0, 9, 0x05, 255, 1, 2, 3, B_STOP};
  FrameDecoder decoder;
  Packet p;
  std::vector<FrameStatus> r = Feed(decoder, frame, &p);
  CHECK(r.size() == 1 && r[0] == FRAME_BAD_LENGTH);
}

static void TestBadCrcShortAndDiscard() {
  Packet good(0x02, nullptr, 0);
  good.SetCRC(good.ComputeCRC() ^ 1);
  std::vector<byte> bad = Encode(good);
  FrameDecoder decoder;
  Packet p;
  std::vector<FrameStatus> r = Feed(decoder, bad, &p);
  CHECK(r.size() == 1 && r[0] == FRAME_BAD_CRC);
  r = Feed(decoder, {B_START, 1, 2, B_STOP}, &p);
  CHECK(r.size() == 1 && r[0] == FRAME_TOO_SHORT);
  r = Feed(decoder, {B_START, 1, 2, B_START}, &p);
  CHECK(r.size() == 1 && r[0] == FRAME_DISCARDED);
  r = Feed(decoder, {B_STOP, B_STOP}, &p);  // finishes the 0 byte frame quietly
  CHECK(r.empty());
}

static Message Msg(byte function, const std::vector<byte>& payload) {
  Message m;
  m.SetMsg(function, static_cast<byte>(payload.size()), payload.data());
  return m;
}

static void TestParsers() {
  uint8_t address = 0;
  CHECK(ParseAddress(Msg(0x00, {0x00, 0x09}), 1, &address) && address == 0x09);
  CHECK(!ParseAddress(Msg(0x00, {0x00, ADDR_BROADCAST}), 1, &address));
  CHECK(!ParseAddress(Msg(0x00, {0x00, ADDR_MASTER}), 1, &address));
  CHECK(!ParseAddress(Msg(0x00, {0x00}), 1, &address));

  struct tune t;
  CHECK(ParseTune(Msg(0x00, {0x01, 10, 11, 12, 3, 4, 5}), 1, &t));
  CHECK(t.length == 3 && t.notes[2] == 12 && t.durations[0] == 3 && t.notes[3] == 0);
  CHECK(ParseTune(Msg(0x05, {}), 0, &t) && t.length == 0);

  struct lightMode mode;
  CHECK(!ParseLightMode(Msg(0x08, {1, 2, 3}), 0, &mode));
  CHECK(ParseLightMode(Msg(0x08, {2, 1, 2, 3, 4, 5, 6, 0x01, 0x02, 0x03, 0x04}), 0, &mode));
  CHECK(mode.mode == 2 && mode.color1 == 0x010203 && mode.color2 == 0x040506);
  CHECK(mode.period == 0x0102 && mode.duration == 0x0304);

  uint16_t seconds = 0;
  CHECK(ParseUnlockSeconds(Msg(0x01, {0, 3}), &seconds) && seconds == 3);
  CHECK(!ParseUnlockSeconds(Msg(0x01, {3}), &seconds));

  std::vector<byte> full(MAX_PAYLOAD_SIZE, 'A');
  char text[MAX_PAYLOAD_SIZE + 1];
  CHECK(ParseLcdText(Msg(0x04, full), text, sizeof(text)) == MAX_PAYLOAD_SIZE);
  CHECK(text[MAX_PAYLOAD_SIZE] == '\0');
  CHECK(ParseLcdText(Msg(0x04, {'h', 'i', 0, 'x'}), text, sizeof(text)) == 2);
  CHECK(ParseLcdText(Msg(0x04, full), text, 4) == 3 && text[3] == '\0');
}

int main() {
  TestCrcKnownVector();
  TestLegacyServerFrame();
  TestRoundTripWithEscapes();
  TestMaxPacketCrc();
  TestOversizedPayloadRefused();
  TestOverflowThenRecover();
  TestLengthByteChecked();
  TestBadCrcShortAndDiscard();
  TestParsers();
  if (failures != 0) {
    std::printf("%d check(s) failed\n", failures);
    return 1;
  }
  std::printf("all protocol tests passed\n");
  return 0;
}
