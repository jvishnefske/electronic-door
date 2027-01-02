// Test-side control of the Arduino stand-ins in include/. Only the host tests link this; the firmware
// build uses the real Arduino core and libraries.
#ifndef FAKE_ARDUINO_CONTROL_H
#define FAKE_ARDUINO_CONTROL_H

#include <stdint.h>

#include <deque>
#include <functional>
#include <map>
#include <utility>
#include <vector>

namespace fake_arduino {

struct board_state {
    std::map<int, int> pin_mode;
    std::map<int, int> pin_level;     // outputs as last written, inputs as the test sets them
    std::map<int, int> analog;        // last analogWrite() value per pin
    unsigned long now_ms = 0;         // millis(); delay() moves it on
    std::function<void(unsigned long)> on_delay;
    std::vector<std::pair<unsigned int, unsigned long>> tones;  // (frequency, duration)
    int no_tones = 0;
    int wdt_resets = 0;
    int cli_calls = 0;
    int sei_calls = 0;

    // The hardware UART on the RS-485 transceiver. What is sent is also heard back (echo),
    // as the half-duplex transceiver does, unless echo is off.
    unsigned long serial_baud = 0;
    std::deque<uint8_t> rx;
    std::vector<uint8_t> tx;
    bool echo = true;
    bool echo_corrupt = false;         // the echo comes back with its bits flipped (a collision)

    // SPI: the device sees every byte, and chip-select changes on the pins it watches.
    std::function<uint8_t(uint8_t)> spi_device;
    std::function<void(uint8_t pin, uint8_t level)> on_digital_write;

    uint8_t wdtcsr = 0;  // avr WDTCSR, the watchdog control register
};

board_state& board();
void reset();

// Bytes the RS-485 bus delivers to the client.
void receive(const std::vector<uint8_t>& bytes);

}  // namespace fake_arduino

#endif
