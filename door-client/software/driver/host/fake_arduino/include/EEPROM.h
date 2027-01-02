// Host stand-in for the Arduino EEPROM library: 1 KiB (ATmega328P), starting erased (0xFF).
#ifndef FAKE_EEPROM_H
#define FAKE_EEPROM_H

#include <stdint.h>
#include <string.h>

#include <array>
#include <bit>

#include "fake_static.h"

class EEPROMClass {
public:
    EEPROMClass() { cells.fill(0xFF); }
    uint8_t read(int address) const { return cells.at(address); }
    void write(int address, uint8_t value) {
        cells.at(address) = value;
        writes++;
    }
    void update(int address, uint8_t value) {
        if (cells.at(address) != value) {
            write(address, value);
        }
    }
    template <typename T>
    T& get(int address, T& value) const {
        memcpy(&value, &cells.at(address), sizeof(T));
        return value;
    }
    template <typename T>
    const T& put(int address, const T& value) {
        const auto bytes = std::bit_cast<std::array<uint8_t, sizeof(T)>>(value);
        for (size_t i = 0; i < bytes.size(); i++) {
            update(address + static_cast<int>(i), bytes[i]);
        }
        return value;
    }

    std::array<uint8_t, 1024> cells{};
    int writes = 0;
};

// The library's global EEPROM object, as the one the fake builds on first use (see Serial in Arduino.h).
#define EEPROM (fake_arduino::the<EEPROMClass>())

#endif
