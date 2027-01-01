// Host stand-in for the Arduino SoftwareSerial library: output is kept for the tests.
#ifndef FAKE_SOFTWARE_SERIAL_H
#define FAKE_SOFTWARE_SERIAL_H

#include <algorithm>
#include <string>
#include <vector>

#include "Arduino.h"

class SoftwareSerial;

namespace fake_arduino {
// Every SoftwareSerial that exists, so a test can find the LCD's or the debug port by its pins.
inline std::vector<SoftwareSerial*>& software_serials() {
    static auto* ports = new std::vector<SoftwareSerial*>;
    return *ports;
}
}  // namespace fake_arduino

class SoftwareSerial : public Print {
public:
    SoftwareSerial(uint8_t rx, uint8_t tx) : rx_pin(rx), tx_pin(tx) { fake_arduino::software_serials().push_back(this); }
    ~SoftwareSerial() override {
        auto& ports = fake_arduino::software_serials();
        ports.erase(std::remove(ports.begin(), ports.end(), this), ports.end());
    }
    SoftwareSerial(const SoftwareSerial&) = delete;
    SoftwareSerial& operator=(const SoftwareSerial&) = delete;
    void begin(long baud) { this->baud = baud; }
    size_t write(uint8_t b) override {
        output.push_back(static_cast<char>(b));
        return 1;
    }
    using Print::write;

    uint8_t rx_pin;
    uint8_t tx_pin;
    long baud = 0;
    std::string output;
};

#endif
