// Host stand-in for the Arduino AVR core, for the door client's firmware tests only. Pins, time,
// the hardware serial port (the RS-485 bus) and SPI are driven by fake_arduino.h.
#ifndef FAKE_ARDUINO_H
#define FAKE_ARDUINO_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <span>
#include <string>

using byte = uint8_t;
using boolean = bool;

constexpr uint8_t LOW = 0;
constexpr uint8_t HIGH = 1;
constexpr uint8_t INPUT = 0;
constexpr uint8_t OUTPUT = 1;
constexpr uint8_t INPUT_PULLUP = 2;
constexpr uint8_t LSBFIRST = 0;
constexpr uint8_t MSBFIRST = 1;
constexpr int DEC = 10;
constexpr int HEX = 16;

#ifndef F
#define F(s) (s)
#endif

void pinMode(uint8_t pin, uint8_t mode);
void digitalWrite(uint8_t pin, uint8_t value);
int digitalRead(uint8_t pin);
void analogWrite(uint8_t pin, int value);
unsigned long millis();
void delay(unsigned long ms);
void tone(uint8_t pin, unsigned int frequency, unsigned long duration = 0);
void noTone(uint8_t pin);
void cli();
void sei();

// Arduino's Print: text goes to out().
class Print {
public:
    virtual ~Print() = default;
    virtual size_t write(uint8_t b) = 0;
    size_t write(std::span<const uint8_t> data);
    size_t print(const char* text);
    size_t print(char c);
    size_t print(const std::string& text);
    size_t print(unsigned char value, int base = DEC);
    size_t print(int value, int base = DEC);
    size_t print(unsigned int value, int base = DEC);
    size_t print(long value, int base = DEC);
    size_t print(unsigned long value, int base = DEC);
    size_t println(const char* text = "");
    template <typename T>
    size_t println(T value, int base = DEC) {
        return print(value, base) + print("\r\n");
    }
};

// The hardware UART, wired to the RS-485 transceiver: fake_arduino::bus() holds what it sends and receives.
class HardwareSerial : public Print {
public:
    void begin(unsigned long baud) const;
    int available() const;
    int read() const;
    size_t readBytes(uint8_t* buffer, size_t length) const;
    size_t write(uint8_t b) override;
    using Print::write;
};

namespace fake_arduino {
HardwareSerial& serial_port();
}  // namespace fake_arduino

// The core's global Serial object. Here it names the one port the fake builds on first use, so it
// is usable from the firmware's global constructors and destructors.
#define Serial (fake_arduino::serial_port())

#endif
