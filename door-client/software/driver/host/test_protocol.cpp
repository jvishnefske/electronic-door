// Unit tests for the door client's RS-485 protocol code, built on a host.
#include <array>
#include <cstring>
#include <iostream>
#include <source_location>
#include <vector>

#include "framing.h"
#include "messages.h"
#include "packetqueue.h"

static int& Failures() {
  static int failures = 0;
  return failures;
}

// Records a failed check with the line it is on.
static void Check(bool ok, const std::source_location& where = std::source_location::current()) {
  if (!ok) {
    std::cout << where.file_name() << ':' << where.line() << ": FAILED\n";
    Failures()++;
  }
}

static std::vector<FrameStatus> Feed(FrameDecoder& decoder, const std::vector<byte>& bytes,
                                     Packet* out) {
  std::vector<FrameStatus> results;
  for (byte b : bytes) {
    FrameStatus s = decoder.Push(b, out);
    if (s != FrameStatus::Pending) {
      results.push_back(s);
    }
  }
  return results;
}

static std::vector<byte> Encode(const Packet& p) {
  std::array<byte, MAX_ESCAPED_SIZE + 2> frame{};
  uint8_t n = EncodeFrame(p, frame.data());
  return std::vector<byte>(frame.begin(), frame.begin() + n);
}

static void TestCrcKnownVector() {
  const std::array<byte, 9> digits = {'1', '2', '3', '4', '5', '6', '7', '8', '9'};
  Check(Crc16Modbus(digits.data(), digits.size()) == 0x4B37);  // CRC-16/MODBUS check value
}

static void TestLegacyServerFrame() {
  // SEND_ID frame from server/software/plugins/mcp-plugin-super-serial/test-serial.js,
  // whose CRC was produced by the node `crc` package's crc16modbus.
  std::vector<byte> frame = {250, 42, 1, 0, 3, 7, 4, 27, 120, 122, 140, 51, 128, 205, 135, 251};
  FrameDecoder decoder;
  Packet p;
  std::vector<FrameStatus> r = Feed(decoder, frame, &p);
  Check(r.size() == 1 && r[0] == FrameStatus::Ok);
  Check(p.TransID() == 42 && p.SrcAddr() == 1 && p.DestAddr() == 0);
  Check(p.Func() == 3 && p.MsgLength() == 7 && p.Msg().payload[6] == 128);
}

static void TestRoundTripWithEscapes() {
  const std::array<byte, 5> payload = {B_START, 1, B_STOP, B_ESCAPE, 2};
  Packet p(0x05, payload.data(), payload.size());
  p.SetTransID(B_ESCAPE);
  p.SetSrcAddr(ADDR_MASTER);
  p.SetDestAddr(9);
  p.SetCRC(p.ComputeCRC());
  std::vector<byte> frame = Encode(p);
  Check(frame.size() == static_cast<size_t>(p.EscapedSize()) + 2);
  Check(p.EscapedSize() >= p.Size() + 4);
  FrameDecoder decoder;
  Packet q;
  std::vector<FrameStatus> r = Feed(decoder, frame, &q);
  Check(r.size() == 1 && r[0] == FrameStatus::Ok);
  Check(q.TransID() == B_ESCAPE && q.MsgLength() == payload.size());
  Check(std::memcmp(q.Msg().payload, payload.data(), payload.size()) == 0);
}

static void TestMaxPacketCrc() {
  // ComputeCRC used to write the two CRC bytes past a VLA sized Size() - 2;
  // under ASan this test caught it.
  std::array<byte, MAX_PAYLOAD_SIZE> payload;
  payload.fill(B_STOP);
  Packet p(0x04, payload.data(), MAX_PAYLOAD_SIZE);
  Check(p.Size() == MAX_PACKET_SIZE);
  p.SetCRC(p.ComputeCRC());
  Check(p.VerifyCRC());
  std::vector<byte> frame = Encode(p);
  Check(frame.size() <= MAX_ESCAPED_SIZE + 2);
}

static void TestOversizedPayloadRefused() {
  std::array<byte, MAX_PAYLOAD_SIZE + 1> payload{};
  Packet p;
  Check(!p.SetMsg(0x04, payload.data(), MAX_PAYLOAD_SIZE + 1));
  Check(p.MsgLength() == 0);
  Message m;
  Check(!m.SetMsg(0x04, 255, payload.data()));
  Check(m.length == 0);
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
  Check(r.size() == 2 && r[0] == FrameStatus::Overflow && r[1] == FrameStatus::Ok);
  Check(p.Func() == 0x01 && p.DestAddr() == 9);
}

static void TestLengthByteChecked() {
  // Length byte 255 in a short frame: the old code copied 255 bytes into a
  // 57 byte payload before checking the length.
  std::vector<byte> frame = {B_START, 1, 0, 9, 0x05, 255, 1, 2, 3, B_STOP};
  FrameDecoder decoder;
  Packet p;
  std::vector<FrameStatus> r = Feed(decoder, frame, &p);
  Check(r.size() == 1 && r[0] == FrameStatus::BadLength);
}

static void TestBadCrcShortAndDiscard() {
  Packet good(0x02, nullptr, 0);
  good.SetCRC(good.ComputeCRC() ^ 1);
  std::vector<byte> bad = Encode(good);
  FrameDecoder decoder;
  Packet p;
  std::vector<FrameStatus> r = Feed(decoder, bad, &p);
  Check(r.size() == 1 && r[0] == FrameStatus::BadCrc);
  r = Feed(decoder, {B_START, 1, 2, B_STOP}, &p);
  Check(r.size() == 1 && r[0] == FrameStatus::TooShort);
  r = Feed(decoder, {B_START, 1, 2, B_START}, &p);
  Check(r.size() == 1 && r[0] == FrameStatus::Discarded);
  r = Feed(decoder, {B_STOP, B_STOP}, &p);  // finishes the 0 byte frame quietly
  Check(r.empty());
}

static Message Msg(byte function, const std::vector<byte>& payload) {
  Message m;
  m.SetMsg(function, static_cast<byte>(payload.size()), payload.data());
  return m;
}

static void TestParsers() {
  uint8_t address = 0;
  Check(ParseAddress(Msg(0x00, {0x00, 0x09}), 1, &address) && address == 0x09);
  Check(!ParseAddress(Msg(0x00, {0x00, ADDR_BROADCAST}), 1, &address));
  Check(!ParseAddress(Msg(0x00, {0x00, ADDR_MASTER}), 1, &address));
  Check(!ParseAddress(Msg(0x00, {0x00}), 1, &address));

  struct tune t;
  Check(ParseTune(Msg(0x00, {0x01, 10, 11, 12, 3, 4, 5}), 1, &t));
  Check(t.length == 3 && t.notes[2] == 12 && t.durations[0] == 3 && t.notes[3] == 0);
  Check(ParseTune(Msg(0x05, {}), 0, &t) && t.length == 0);

  struct lightMode mode;
  Check(!ParseLightMode(Msg(0x08, {1, 2, 3}), 0, &mode));
  Check(ParseLightMode(Msg(0x08, {2, 1, 2, 3, 4, 5, 6, 0x01, 0x02, 0x03, 0x04}), 0, &mode));
  Check(mode.mode == 2 && mode.color1 == 0x010203 && mode.color2 == 0x040506);
  Check(mode.period == 0x0102 && mode.duration == 0x0304);

  uint16_t seconds = 0;
  Check(ParseUnlockSeconds(Msg(0x01, {0, 3}), &seconds) && seconds == 3);
  Check(!ParseUnlockSeconds(Msg(0x01, {3}), &seconds));

  std::vector<byte> full(MAX_PAYLOAD_SIZE, 'A');
  std::array<char, MAX_PAYLOAD_SIZE + 1> text{};
  Check(ParseLcdText(Msg(0x04, full), text.data(), text.size()) == MAX_PAYLOAD_SIZE);
  Check(text[MAX_PAYLOAD_SIZE] == '\0');
  Check(ParseLcdText(Msg(0x04, {'h', 'i', 0, 'x'}), text.data(), text.size()) == 2);
  Check(ParseLcdText(Msg(0x04, full), text.data(), 4) == 3 && text[3] == '\0');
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
  if (Failures() != 0) {
    std::cout << Failures() << " check(s) failed\n";
    return 1;
  }
  std::cout << "all protocol tests passed\n";
  return 0;
}
