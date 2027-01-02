// Host stand-ins for the Arduino core calls the door client makes (see fake_arduino.h).
#include "fake_arduino.h"

#include <cstddef>
#include <format>
#include <string>
#include <string_view>

#include "Arduino.h"
#include "EEPROM.h"
#include "SPI.h"
#include "avr/wdt.h"
#include "fake_static.h"

namespace fake_arduino {

board_state& board() {
    return the<board_state>();
}

void reset() {
    board() = board_state{};
    EEPROM = EEPROMClass{};
    SPI = SPIClass{};
}

HardwareSerial& serial_port() {
    return the<HardwareSerial>();
}

uint8_t& watchdog_control_register() {
    return board().wdtcsr;
}

void receive(const std::vector<uint8_t>& bytes) {
    board().rx.insert(board().rx.end(), bytes.begin(), bytes.end());
}

}  // namespace fake_arduino

using fake_arduino::board;

void pinMode(uint8_t pin, uint8_t mode) {
    board().pin_mode[pin] = mode;
    if (mode == INPUT_PULLUP && !board().pin_level.contains(pin)) {
        board().pin_level[pin] = HIGH;
    }
}

void digitalWrite(uint8_t pin, uint8_t value) {
    board().pin_level[pin] = value ? HIGH : LOW;
    if (board().on_digital_write) {
        board().on_digital_write(pin, value);
    }
}

int digitalRead(uint8_t pin) {
    auto it = board().pin_level.find(pin);
    return it == board().pin_level.end() ? LOW : it->second;
}

void analogWrite(uint8_t pin, int value) {
    board().analog[pin] = value;
}

unsigned long millis() {
    return board().now_ms;
}

void delay(unsigned long ms) {
    board().now_ms += ms;
    if (board().on_delay) {
        board().on_delay(ms);
    }
}

void tone(uint8_t, unsigned int frequency, unsigned long duration) {
    board().tones.emplace_back(frequency, duration);
}

void noTone(uint8_t) {
    board().no_tones++;
}

void cli() {
    board().cli_calls++;
}

void sei() {
    board().sei_calls++;
}

void wdt_reset() {
    board().wdt_resets++;
}

// Print
size_t Print::write(std::span<const uint8_t> data) {
    for (uint8_t b : data) {
        write(b);
    }
    return data.size();
}

size_t Print::print(const char* text) {
    const std::string_view chars(text);
    for (char c : chars) {
        write(static_cast<uint8_t>(c));
    }
    return chars.size();
}

size_t Print::print(char c) {
    return write(static_cast<uint8_t>(c));
}

size_t Print::print(const std::string& text) {
    return print(text.c_str());
}

size_t Print::print(unsigned long value, int base) {
    return print(base == HEX ? std::format("{:X}", value) : std::format("{}", value));
}

size_t Print::print(long value, int base) {
    if (base == HEX) {
        return print(static_cast<unsigned long>(value), base);
    }
    return print(std::format("{}", value));
}

size_t Print::print(unsigned char value, int base) {
    return print(static_cast<unsigned long>(value), base);
}

size_t Print::print(int value, int base) {
    return print(static_cast<long>(value), base);
}

size_t Print::print(unsigned int value, int base) {
    return print(static_cast<unsigned long>(value), base);
}

size_t Print::println(const char* text) {
    return print(text) + print("\r\n");
}

// HardwareSerial (the RS-485 UART)
void HardwareSerial::begin(unsigned long baud) const {
    board().serial_baud = baud;
}

int HardwareSerial::available() const {
    return static_cast<int>(board().rx.size());
}

int HardwareSerial::read() const {
    if (board().rx.empty()) {
        return -1;
    }
    int value = board().rx.front();
    board().rx.pop_front();
    return value;
}

size_t HardwareSerial::readBytes(uint8_t* buffer, size_t length) const {
    size_t n = 0;
    while (n < length && !board().rx.empty()) {
        buffer[n++] = static_cast<uint8_t>(read());
    }
    return n;
}

size_t HardwareSerial::write(uint8_t b) {
    board().tx.push_back(b);
    if (board().echo) {
        board().rx.push_back(board().echo_corrupt ? std::to_integer<uint8_t>(~std::byte{b}) : b);
    }
    return 1;
}

// SPI
void SPIClass::begin() {
    started = true;
}

void SPIClass::end() {
    started = false;
}

void SPIClass::setDataMode(uint8_t mode) {
    data_mode = mode;
}

void SPIClass::setBitOrder(uint8_t order) {
    bit_order = order;
}

void SPIClass::setClockDivider(uint8_t divider) {
    clock_divider = divider;
}

uint8_t SPIClass::transfer(uint8_t data) {
    transfers++;
    return board().spi_device ? board().spi_device(data) : 0;
}
