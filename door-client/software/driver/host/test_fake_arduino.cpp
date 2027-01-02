// Tests of the Arduino stand-ins themselves: Print's formatting, the hardware serial port, SPI
// without a device, EEPROM objects and the watchdog register.
#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "Arduino.h"
#include "EEPROM.h"
#include "SPI.h"
#include "SoftwareSerial.h"
#include "avr/wdt.h"
#include "check.h"
#include "fake_arduino.h"

namespace {

using fake_arduino::board;

void TestPrint() {
  SoftwareSerial port(8, 9);
  port.print("text");
  port.print('!');
  port.print(std::string(" more"));
  port.println();
  Check(port.output == "text! more\r\n");
  port.output.clear();
  port.print(42);
  port.print(' ');
  port.print(-42);
  port.print(' ');
  port.print(255U, HEX);
  port.print(' ');
  port.print(static_cast<unsigned char>(7));
  port.print(' ');
  port.print(-1L, HEX);
  port.print(' ');
  port.print(4000000000UL);
  Check(port.output == "42 -42 FF 7 FFFFFFFFFFFFFFFF 4000000000");
  port.output.clear();
  port.println(0xABC, HEX);
  port.println("line");
  const std::array<uint8_t, 3> raw = {'a', 'b', 'c'};
  Check(port.write(raw) == 3);
  Check(port.output == "ABC\r\nline\r\nabc");
}

void TestHardwareSerial() {
  fake_arduino::reset();
  Serial.begin(9600);
  Check(board().serial_baud == 9600);
  fake_arduino::receive({1, 2, 3});
  Check(Serial.available() == 3);
  Check(Serial.read() == 1);
  std::array<uint8_t, 4> buffer{};
  Check(Serial.readBytes(buffer.data(), buffer.size()) == 2);
  Check(buffer[0] == 2 && buffer[1] == 3);
  Check(Serial.read() == -1 && Serial.available() == 0);
  // What is sent is heard back, flipped when the transceiver sees a collision, or not at all.
  Serial.write(0x5A);
  Check(board().tx == std::vector<uint8_t>{0x5A} && Serial.read() == 0x5A);
  board().echo_corrupt = true;
  Serial.write(0x5A);
  Check(Serial.read() == 0xA5);
  board().echo = false;
  Serial.write(0x01);
  Check(Serial.available() == 0 && board().tx.size() == 3);
}

void TestSpiEepromWatchdog() {
  fake_arduino::reset();
  Check(SPI.transfer(0x42) == 0);  // nothing on the bus
  board().spi_device = [](uint8_t out) { return static_cast<uint8_t>(out + 1); };
  Check(SPI.transfer(0x42) == 0x43);
  Check(SPI.transfers == 2);
  SPI.begin();
  Check(SPI.started);
  SPI.end();
  Check(!SPI.started);

  const uint32_t value = 0x12345678;
  EEPROM.put(10, value);
  uint32_t back = 0;
  Check(EEPROM.get(10, back) == value && EEPROM.read(10) == 0x78);
  const int writes = EEPROM.writes;
  EEPROM.update(10, 0x78);  // unchanged cells are not written again
  Check(EEPROM.writes == writes);
  fake_arduino::reset();
  Check(EEPROM.read(10) == 0xFF && EEPROM.writes == 0);  // a new board's EEPROM is erased

  WDTCSR = 0x18;
  Check(board().wdtcsr == 0x18);
  wdt_reset();
  Check(board().wdt_resets == 1);
}

}  // namespace

int main() {
  TestPrint();
  TestHardwareSerial();
  TestSpiEepromWatchdog();
  return Report("fake Arduino");
}
