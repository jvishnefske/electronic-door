// Host stand-in for the Arduino SPI library: each byte goes to the device fake_arduino attaches.
#ifndef FAKE_SPI_H
#define FAKE_SPI_H

#include "Arduino.h"
#include "fake_static.h"

constexpr uint8_t SPI_MODE0 = 0x00;
constexpr uint8_t SPI_CLOCK_DIV8 = 0x05;

class SPIClass {
public:
    void begin();
    void end();
    void setDataMode(uint8_t mode);
    void setBitOrder(uint8_t order);
    void setClockDivider(uint8_t divider);
    uint8_t transfer(uint8_t data);

    bool started = false;
    uint8_t data_mode = 0xFF;
    uint8_t bit_order = 0xFF;
    uint8_t clock_divider = 0;
    int transfers = 0;  // bytes exchanged since the board was reset
};

// The library's global SPI object, as the one the fake builds on first use (see Serial in Arduino.h).
#define SPI (fake_arduino::the<SPIClass>())

#endif
