// Host stand-in for avr-libc's watchdog header and the WDTCSR register.
#ifndef FAKE_AVR_WDT_H
#define FAKE_AVR_WDT_H

#include <stdint.h>

namespace fake_arduino {
uint8_t& watchdog_control_register();
}  // namespace fake_arduino

// avr-libc defines each I/O register as a macro for an lvalue at its address; here it is the fake's.
#define WDTCSR (fake_arduino::watchdog_control_register())
constexpr uint8_t WDP0 = 0;
constexpr uint8_t WDP1 = 1;
constexpr uint8_t WDP2 = 2;
constexpr uint8_t WDE = 3;
constexpr uint8_t WDCE = 4;
constexpr uint8_t WDP3 = 5;
constexpr uint8_t WDIE = 6;

void wdt_reset();

// An interrupt handler becomes a plain function the tests can call: ISR(WDT_vect) is fake_isr_WDT_vect().
#define ISR(vector) void fake_isr_##vector()

#endif
