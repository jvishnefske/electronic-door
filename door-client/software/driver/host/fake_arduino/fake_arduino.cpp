// Host stand-ins for the Arduino core calls the door client makes (see fake_arduino.h).
#include "fake_arduino.h"

#include <stdio.h>

#include <string>

#include "Arduino.h"
#include "EEPROM.h"
#include "SPI.h"
#include "avr/wdt.h"

namespace fake_arduino {

board_state& board() {
    static auto* state = new board_state;  // never destroyed: global firmware objects outlive main()
    return *state;
}

void reset() {
    board() = board_state{};
    EEPROM = EEPROMClass{};
    SPI = SPIClass{};
}

void receive(const std::vector<uint8_t>& bytes) {
    board().rx.insert(board().rx.end(), bytes.begin(), bytes.end());
}

}  // namespace fake_arduino

using fake_arduino::board;

HardwareSerial Serial;
EEPROMClass EEPROM;
SPIClass SPI;
uint8_t WDTCSR = 0;

void pinMode(uint8_t pin, uint8_t mode) {
    board().pin_mode[pin] = mode;
    if (mode == INPUT_PULLUP && board().pin_level.count(pin) == 0) {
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
size_t Print::write(const uint8_t* data, size_t n) {
    for (size_t i = 0; i < n; i++) {
        write(data[i]);
    }
    return n;
}

size_t Print::print(const char* text) {
    return write(reinterpret_cast<const uint8_t*>(text), strlen(text));
}

size_t Print::print(char c) {
    return write(static_cast<uint8_t>(c));
}

size_t Print::print(const std::string& text) {
    return print(text.c_str());
}

size_t Print::print(unsigned long value, int base) {
    char text[40];
    snprintf(text, sizeof(text), base == HEX ? "%lX" : "%lu", value);
    return print(text);
}

size_t Print::print(long value, int base) {
    if (base == HEX) {
        return print(static_cast<unsigned long>(value), base);
    }
    char text[40];
    snprintf(text, sizeof(text), "%ld", value);
    return print(text);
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
void HardwareSerial::begin(unsigned long baud) {
    board().serial_baud = baud;
}

int HardwareSerial::available() {
    return static_cast<int>(board().rx.size());
}

int HardwareSerial::read() {
    if (board().rx.empty()) {
        return -1;
    }
    int value = board().rx.front();
    board().rx.pop_front();
    return value;
}

size_t HardwareSerial::readBytes(uint8_t* buffer, size_t length) {
    size_t n = 0;
    while (n < length && !board().rx.empty()) {
        buffer[n++] = static_cast<uint8_t>(read());
    }
    return n;
}

size_t HardwareSerial::write(uint8_t b) {
    board().tx.push_back(b);
    if (board().echo) {
        board().rx.push_back(board().echo_corrupt ? static_cast<uint8_t>(~b) : b);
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
    return board().spi_device ? board().spi_device(data) : 0;
}
