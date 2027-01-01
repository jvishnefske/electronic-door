// Host tests of the door client firmware (src/main.cpp and the modules it drives) against the
// Arduino stand-ins in fake_arduino/, with a simulated PN532 reader on SPI and the server on the
// RS-485 bus.
#include <algorithm>
#include <array>
#include <cstring>
#include <iostream>
#include <source_location>
#include <string>
#include <vector>

#include "EEPROM.h"
#include "SPI.h"
#include "avr/wdt.h"
#include "SoftwareSerial.h"
#include "fake_arduino.h"
#include "framing.h"
#include "lcd.h"
#include "pn532_sim.h"
#include "reader.h"
#include "ring.h"
#include "rs485.h"
#include "superserial.h"

#include "Adafruit_NeoPixel.h"
#include "PN532.h"
#include "PN532_SPI.h"

void setup();
void loop();
void fake_isr_WDT_vect();

namespace {

int failures = 0;
int checks = 0;

void Check(bool ok, const std::source_location& where = std::source_location::current()) {
  checks++;
  if (!ok) {
    std::cout << where.file_name() << ':' << where.line() << ": FAILED\n";
    failures++;
  }
}

using Bytes = std::vector<uint8_t>;
using fake_arduino::board;

// A frame from the server (address 0) to the client at dest.
Bytes ServerFrame(uint8_t transID, uint8_t dest, uint8_t function, const Bytes& payload = {}) {
  Packet p(function, payload.data(), static_cast<byte>(payload.size()));
  p.SetSrcAddr(ADDR_MASTER);
  p.SetDestAddr(dest);
  p.SetTransID(transID);
  p.SetCRC(p.ComputeCRC());
  std::array<byte, MAX_ESCAPED_SIZE + 2> frame{};
  uint8_t n = EncodeFrame(p, frame.data());
  return Bytes(frame.begin(), frame.begin() + n);
}

struct Sent {
  uint8_t transID;
  uint8_t src;
  uint8_t dest;
  uint8_t function;
  Bytes payload;
};

// Every packet the client has written to the bus since index from.
std::vector<Sent> SentPackets(size_t from = 0) {
  std::vector<Sent> out;
  FrameDecoder decoder;
  Packet p;
  for (size_t i = from; i < board().tx.size(); i++) {
    if (decoder.Push(board().tx[i], &p) == FrameStatus::Ok) {
      const Message& m = p.Msg();
      out.push_back({p.TransID(), p.SrcAddr(), p.DestAddr(), p.Func(), Bytes(m.payload, m.payload + m.length)});
    }
  }
  return out;
}

// The newest serial port transmitting on pin.
SoftwareSerial* PortOnTx(uint8_t pin) {
  const auto& ports = fake_arduino::software_serials();
  auto it = std::find_if(ports.rbegin(), ports.rend(), [pin](const SoftwareSerial* port) { return port->tx_pin == pin; });
  return it == ports.rend() ? nullptr : *it;
}

Adafruit_NeoPixel* RingOnPin(uint8_t pin) {
  for (Adafruit_NeoPixel* strip : fake_arduino::neopixels()) {
    if (strip->pin == pin) {
      return strip;
    }
  }
  return nullptr;
}

// ---- the main program ----

class MainScenario {
 public:
  void Loop(int times = 1) {
    for (int i = 0; i < times; i++) {
      loop();
    }
  }

  void Wait(unsigned long ms) {
    board().now_ms += ms;
    Loop();
  }

  // A transaction ID the client is not using: it shares one counter for the packets it sends
  // and the ones it receives, so a server packet with the client's current ID reads as a repeat.
  uint8_t NextID() {
    std::vector<Sent> sent = SentPackets();
    uint8_t last = sent.empty() ? 0 : sent.back().transID;
    transID_ = static_cast<uint8_t>((std::max(transID_, last) + 2) % 250);
    return transID_;
  }

  // Sends a server packet and runs the loop until the client has handled it.
  std::vector<Sent> Server(uint8_t function, const Bytes& payload = {}) {
    size_t before = board().tx.size();
    fake_arduino::receive(ServerFrame(NextID(), 0x09, function, payload));
    Loop(3);
    return SentPackets(before);
  }

  // The server acknowledges the client's outstanding packet.
  void Acknowledge() {
    std::vector<Sent> sent = SentPackets();
    uint8_t id = sent.empty() ? 0 : sent.back().transID;
    fake_arduino::receive(ServerFrame(id, 0x09, F_ACK));
    Loop(2);
  }

  uint8_t transID_ = 0;
};

void TestStartUp(fake_arduino::pn532_sim& reader) {
  // Inputs idle: alarm button released (low), door closed (high), door bell released (high).
  board().pin_level[ALARM_BUTTON_PIN] = LOW;
  board().pin_level[DOOR_SWITCH_PIN] = HIGH;
  board().pin_level[DOOR_BELL_PIN] = HIGH;
  setup();
  Check(board().cli_calls == 1 && board().sei_calls == 1 && board().wdt_resets >= 1);
  Check(WDTCSR == ((1 << WDE) | (1 << WDP3) | (1 << WDP0)));  // 8 s reset-only watchdog
  Check(board().serial_baud == RS485_BAUD);
  Check(board().pin_mode[DOOR_SWITCH_PIN] == INPUT_PULLUP && board().pin_mode[ALARM_BUTTON_PIN] == INPUT_PULLUP);
  Check(board().analog[LATCH_PIN] == 0);  // locked on start
  // First run: the signature and defaults are written, then the forced address.
  Check(EEPROM.read(1021) == 'm' && EEPROM.read(1022) == 'c' && EEPROM.read(1023) == 'p');
  // The reader was found and configured: firmware version, SAM, retries.
  Check(reader.commands.size() >= 3 && reader.commands[0] == 0x02);
  Check(SPI.started && SPI.bit_order == LSBFIRST && SPI.data_mode == SPI_MODE0);
  // The start tune plays and the server is told the client started.
  Check(!board().tones.empty());
  std::vector<Sent> sent = SentPackets();
  Check(sent.size() == 1 && sent[0].function == F_CLIENT_START && sent[0].src == 0x09 && sent[0].dest == ADDR_MASTER);
  SoftwareSerial* lcd = PortOnTx(LCD_SERIAL_TX);
  Check(lcd != nullptr && lcd->output.find("Initializing...") != std::string::npos);
  Check(RingOnPin(RING_PIN) != nullptr && RingOnPin(RING_PIN)->begun);
}

void TestServerCommands(MainScenario& client) {
  client.Loop();
  client.Acknowledge();
  // A new message is acknowledged with its transaction ID.
  std::vector<Sent> acks = client.Server(F_HEARTBEAT);
  Check(acks.size() == 1 && acks[0].function == F_ACK && acks[0].transID == client.transID_);
  // A repeated packet (our ACK was lost) is acknowledged again but not handled twice.
  size_t before = board().tx.size();
  fake_arduino::receive(ServerFrame(client.transID_, 0x09, F_HEARTBEAT));
  client.Loop(2);
  Check(SentPackets(before).size() == 1);
  // Packets for another client, and ACKs for nothing outstanding, are ignored.
  before = board().tx.size();
  fake_arduino::receive(ServerFrame(client.NextID(), 0x22, F_LOCK_DOOR));
  fake_arduino::receive(ServerFrame(client.NextID(), 0x09, F_ACK));
  client.Loop(2);
  Check(SentPackets(before).empty());

  // Unlock for 2 seconds: full power, then hold, then locked again.
  client.Server(F_UNLOCK_DOOR, {0x00, 0x02});
  Check(board().analog[LATCH_PIN] == 1023);
  client.Wait(1500);
  client.Wait(1600);
  Check(board().analog[LATCH_PIN] == 0);
  client.Server(F_UNLOCK_DOOR, {0x05});       // no duration: ignored
  Check(board().analog[LATCH_PIN] == 0);
  client.Server(F_UNLOCK_DOOR, {0x00, 0x00});  // 0 s: held open until locked
  client.Wait(10000);
  Check(board().analog[LATCH_PIN] == 1023);
  client.Server(F_LOCK_DOOR);
  Check(board().analog[LATCH_PIN] == 0);

  // Lights, tunes and text.
  Adafruit_NeoPixel* ring = RingOnPin(RING_PIN);
  int shows = ring->shows;
  client.Server(F_SET_LIGHTS, {M_CHASE, 10, 20, 30, 40, 50, 60, 0x00, 0x20, 0x01, 0x00});
  client.Wait(100);
  client.Wait(100);
  Check(ring->shows > shows);
  Check(ring->shown[NUMPIXELS - 2] == Adafruit_NeoPixel::Color(10, 20, 30));
  client.Server(F_SET_LIGHTS, {M_SOLID, 1});  // too short: ignored
  size_t tones = board().tones.size();
  client.Server(F_PLAY_TUNE, {60, 64, 10, 10});
  client.Wait(500);
  Check(board().tones.size() > tones);
  client.Server(F_PLAY_TUNE, {60});            // no durations: ignored
  SoftwareSerial* lcd = PortOnTx(LCD_SERIAL_TX);
  lcd->output.clear();
  const std::string text = "Welcome to      MakeICT!";
  client.Server(F_SET_LCD, Bytes(text.begin(), text.end()));
  Check(lcd->output.find("Welcome to      ") != std::string::npos);
  Check(lcd->output.find("MakeICT!") != std::string::npos);
  client.Server(F_DENY_CARD);
  client.Server(0x77);  // unknown function: acknowledged, then ignored
}

void TestConfiguration(MainScenario& client) {
  int writes = EEPROM.writes;
  // New address 0x21, then back to 9.
  client.Server(F_SET_CONFIG, {0x00, 0x21});
  Check(EEPROM.writes > writes);
  size_t before = board().tx.size();
  fake_arduino::receive(ServerFrame(client.NextID(), 0x21, F_SET_CONFIG, {0x00, 0x09}));
  client.Loop(3);
  std::vector<Sent> ack = SentPackets(before);
  Check(ack.size() == 1 && ack[0].src == 0x21);  // acknowledged from the address it had
  client.Server(F_SET_CONFIG, {0x00, ADDR_BROADCAST});  // refused
  Check(SentPackets(before).back().src == 0x09);
  client.Server(F_SET_CONFIG, {0x01, 70, 72, 74, 8, 8, 8});  // start tune
  for (uint8_t id : {uint8_t{0x0A}, uint8_t{0x0B}, uint8_t{0x0C}, uint8_t{0x0D}, uint8_t{0x0E}}) {
    writes = EEPROM.writes;
    client.Server(F_SET_CONFIG, {id, M_FLASH, 1, 2, 3, 4, 5, 6, 0x01, 0x00, 0x02, 0x00});
    Check(EEPROM.writes > writes);
  }
  writes = EEPROM.writes;
  client.Server(F_SET_CONFIG, {0x0A, M_FLASH});  // pattern too short
  client.Server(F_SET_CONFIG, {0x55});           // unknown identifier
  client.Server(F_SET_CONFIG, {});               // no identifier
  Check(EEPROM.writes == writes);
}

void TestBadFrames(MainScenario& client) {
  // Bad frames are dropped without an ACK: a start byte mid-frame, too short, a wrong length,
  // a bad CRC and an overlong frame.
  size_t before = board().tx.size();
  Bytes good = ServerFrame(client.NextID(), 0x09, F_HEARTBEAT);
  Bytes crc = good;
  crc[crc.size() - 2] ^= 0x01;
  Bytes length = ServerFrame(client.transID_, 0x09, F_HEARTBEAT, {1, 2, 3});
  length[5] = 9;
  Bytes overflow = {B_START};
  overflow.insert(overflow.end(), 2 * MAX_PACKET_SIZE + 4, 0x11);
  overflow.push_back(B_STOP);
  for (const Bytes& bytes : {Bytes{B_START, 0x01, 0x02, B_START}, Bytes{B_START, 0x01, B_STOP}, length, crc, overflow}) {
    fake_arduino::receive(bytes);
    client.Loop();
  }
  Check(SentPackets(before).empty());
  fake_arduino::receive(good);  // the same packet, intact, is handled
  client.Loop(2);
  Check(!SentPackets(before).empty() && SentPackets(before).back().transID == client.transID_);
}

void TestInputs(MainScenario& client) {
  client.Loop(3);
  size_t before = board().tx.size();
  board().pin_level[ALARM_BUTTON_PIN] = HIGH;   // arm button pressed
  client.Loop();
  std::vector<Sent> sent = SentPackets(before);
  Check(sent.size() == 1 && sent[0].function == F_ALARM_BUTTON && sent[0].payload == Bytes{1});
  client.Acknowledge();
  board().pin_level[ALARM_BUTTON_PIN] = LOW;    // released: nothing to report
  client.Loop(2);
  Check(SentPackets(before).size() == 1);        // the press and nothing else
  board().pin_level[DOOR_SWITCH_PIN] = LOW;      // door opened
  client.Loop();
  sent = SentPackets(before);
  Check(sent.back().function == F_DOOR_STATE && sent.back().payload == Bytes{0});
  client.Acknowledge();
  client.Server(F_UNLOCK_DOOR, {0x00, 0x05});    // door open: not unlatched
  Check(board().analog[LATCH_PIN] == 0);
  board().pin_level[DOOR_SWITCH_PIN] = HIGH;
  client.Loop();
  client.Acknowledge();
  size_t tones = board().tones.size();
  board().pin_level[DOOR_BELL_PIN] = LOW;        // bell pressed and released
  client.Loop();
  board().pin_level[DOOR_BELL_PIN] = HIGH;
  client.Loop();
  sent = SentPackets(before);
  Check(sent.back().function == F_DOOR_BELL && sent.back().payload == Bytes{1});
  client.Wait(300);
  Check(board().tones.size() > tones);
  Check(PortOnTx(LCD_SERIAL_TX)->output.find("You rang?") != std::string::npos);
  client.Acknowledge();
}

void TestCardReads(MainScenario& client, fake_arduino::pn532_sim& reader) {
  size_t before = board().tx.size();
  reader.card_uid = {0x04, 0x1B, 0x2C, 0x3D, 0x4E, 0x5F, 0x60};
  client.Wait(1200);
  std::vector<Sent> sent = SentPackets(before);
  Check(!sent.empty() && sent.back().function == F_SEND_ID && sent.back().payload == reader.card_uid);
  client.Server(F_DENY_CARD);
  client.Acknowledge();
  size_t count = SentPackets(before).size();
  client.Wait(1200);  // the same card within 5 s is not sent again
  Check(SentPackets(before).size() == count);
  client.Wait(5000);
  Check(SentPackets(before).size() > count && SentPackets(before).back().function == F_SEND_ID);
  client.Acknowledge();
  // A reader that stops answering is reset; it recovers on the second poll.
  reader.card_uid.clear();
  reader.alive = false;
  reader.revive_after_writes = 5;
  int resets = 0;
  board().on_delay = [&resets](unsigned long ms) { resets += ms == 100; };
  client.Wait(1200);
  board().on_delay = nullptr;
  Check(resets == 2);  // the hard reset on the third attempt: reset pin low, then high
  Check(board().pin_level[NFC_RESET_PIN] == HIGH);
  Check(reader.alive);
}

void TestLostServer(MainScenario& client) {
  client.Wait(HEARTBEAT_TIMEOUT + 1000);
  Check(PortOnTx(LCD_SERIAL_TX)->output.find("Lost Contact") != std::string::npos);
  size_t before = board().tx.size();
  client.Server(F_HEARTBEAT);  // contact again: the client says it (re)started
  std::vector<Sent> sent = SentPackets(before);
  bool restarted = false;
  for (const Sent& s : sent) {
    restarted = restarted || s.function == F_CLIENT_START;
  }
  Check(restarted);
  fake_isr_WDT_vect();
}

// ---- modules on their own ----

void TestRs485Collisions() {
  fake_arduino::reset();
  rs485 bus(SSerialTxControl);
  std::array<uint8_t, 3> data = {1, 2, 3};
  Check(bus.Send(data.data(), 3) == 0);
  Check(board().pin_level[SSerialTxControl] == RS485Receive);
  // Someone else is talking: wait for the bus.
  board().on_delay = [](unsigned long ms) {
    if (ms == 10) {
      fake_arduino::receive({0x55});
    }
  };
  Check(bus.Send(data.data(), 3) == ERR_BUSY_BUS);
  board().on_delay = nullptr;
  board().rx.clear();
  board().echo_corrupt = true;  // what comes back is not what was sent
  Check(bus.Send(data.data(), 3) == ERR_COLLISION);
  board().rx.clear();
  board().echo_corrupt = false;
  board().echo = false;
  Check(bus.Send(data.data(), 3) == ERR_LOSTDATA);
  board().echo = true;
  board().on_delay = [](unsigned long ms) {
    if (ms == 20) {
      fake_arduino::receive({0x99});
    }
  };
  Check(bus.Send(data.data(), 3) == ERR_COLLISION);  // longer than what was sent
  board().on_delay = nullptr;
  board().rx.clear();
  // Only one byte of the payload differs, or only the last byte.
  int written = 0;
  board().echo = false;
  board().on_delay = [&written](unsigned long ms) {
    if (ms == 20 && written++ % 2 == 1) {
      fake_arduino::receive({B_START, 1, 9, 3, B_STOP});
    }
  };
  Check(bus.Send(data.data(), 3) == ERR_COLLISION);
  board().rx.clear();
  board().on_delay = [](unsigned long ms) {
    if (ms == 20) {
      fake_arduino::receive({B_START, 1, 2, 3, 0x00});
    }
  };
  Check(bus.Send(data.data(), 3) == ERR_COLLISION);
  board().on_delay = nullptr;
  board().echo = true;
  board().rx.clear();
  fake_arduino::receive({7});
  Check(bus.Available() == 1 && bus.Receive() == 7);
}

void TestSuperSerialRetries() {
  fake_arduino::reset();
  rs485 bus(SSerialTxControl);
  SuperSerial link(&bus, 0x09);
  link.QueueMessage(F_SEND_ID, nullptr, 0);
  Check(link.DataQueued());
  for (int i = 0; i < 10; i++) {
    board().now_ms += 1000;
    link.Update();
  }
  Check(!link.DataQueued());  // gave up after its retries
  Check(SentPackets().size() > 1);
  // A broadcast is a message for everyone, without an ACK.
  fake_arduino::receive(ServerFrame(3, ADDR_BROADCAST, F_LOCK_DOOR));
  size_t before = board().tx.size();
  link.Update();
  Check(link.NewMessage() && link.GetMessage().function == F_LOCK_DOOR && !link.NewMessage());
  Check(SentPackets(before).empty());
  link.QueueMessage(F_SEND_ID, Bytes(MAX_PAYLOAD_SIZE + 1).data(), MAX_PAYLOAD_SIZE + 1);  // too long: not queued
  Check(!link.DataQueued());
}

void TestLcdWrapping() {
  fake_arduino::reset();
  LCD lcd;
  SoftwareSerial* port = PortOnTx(LCD_SERIAL_TX);
  port->output.clear();
  lcd.Print("0123456789abcdefXYZ and more text past the 32 characters");
  const std::string& out = port->output;
  size_t second_line = out.find("\xFE\x45\x40", 0, 3);
  Check(second_line != std::string::npos);  // cursor moved to the second line (0x40)
  Check(out.find("0123456789abcdef") < second_line && out.find("XYZ") > second_line);
  Check(out.find("past") == std::string::npos);  // cut at 32 characters
}

// The NDEF URI helper lays the record out over the three data blocks of a MIFARE Classic sector:
// TLV 03, record header D1 01, payload length, type 'U', URI identifier, the URI, then the 0xFE
// terminator TLV, followed by the sector trailer with the NDEF key A.
void TestNdefUri() {
  fake_arduino::reset();
  fake_arduino::pn532_sim card(NFC_CS_PIN);
  PN532_SPI spi(SPI, NFC_CS_PIN);
  PN532 nfc(spi);
  nfc.begin();
  const std::string alphabet = "abcdefghijklmnopqrstuvwxyz0123456789ABCDEFGH";
  for (size_t len : {1u, 6u, 7u, 8u, 15u, 22u, 23u, 24u, 30u, 38u}) {
    card.classic_blocks.clear();
    const std::string url = alphabet.substr(0, len);
    Check(nfc.mifareclassic_WriteNDEFURI(2, 0x03, url.c_str()) == 1);
    Check(card.classic_blocks.size() == 4);
    Bytes data;
    for (uint8_t block = 8; block < 11; block++) {
      data.insert(data.end(), card.classic_blocks[block].begin(), card.classic_blocks[block].end());
    }
    const Bytes header = {0x00, 0x00, 0x03, static_cast<uint8_t>(len + 5), 0xD1, 0x01,
                          static_cast<uint8_t>(len + 1), 0x55, 0x03};
    Check(std::equal(header.begin(), header.end(), data.begin()));
    Check(std::string(data.begin() + 9, data.begin() + 9 + len) == url);
    Check(data[9 + len] == 0xFE);
    Check(std::all_of(data.begin() + 10 + len, data.end(), [](uint8_t b) { return b == 0; }));
    const std::array<uint8_t, 6> ndef_key_a = {0xD3, 0xF7, 0xD3, 0xF7, 0xD3, 0xF7};
    Check(std::equal(ndef_key_a.begin(), ndef_key_a.end(), card.classic_blocks[11].begin()));
  }
  card.classic_blocks.clear();
  Check(nfc.mifareclassic_WriteNDEFURI(2, 0x03, "") == 0);
  Check(nfc.mifareclassic_WriteNDEFURI(2, 0x03, alphabet.substr(0, 39).c_str()) == 0);
  Check(nfc.mifareclassic_WriteNDEFURI(0, 0x03, "a") == 0);
  Check(nfc.mifareclassic_WriteNDEFURI(16, 0x03, "a") == 0);
  Check(card.classic_blocks.empty());
}

}  // namespace

int main() {
  fake_arduino::reset();
  {
    fake_arduino::pn532_sim reader(NFC_CS_PIN);
    MainScenario client;
    TestStartUp(reader);
    TestServerCommands(client);
    TestConfiguration(client);
    TestBadFrames(client);
    TestInputs(client);
    TestCardReads(client, reader);
    TestLostServer(client);
  }
  TestRs485Collisions();
  TestSuperSerialRetries();
  TestLcdWrapping();
  TestNdefUri();
  if (failures != 0) {
    std::cout << failures << " of " << checks << " check(s) failed\n";
    return 1;
  }
  std::cout << "all " << checks << " firmware checks passed\n";
  return 0;
}
