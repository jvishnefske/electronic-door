#ifndef PLATFORM_H
#define PLATFORM_H

// Lets the protocol code (packetqueue, framing, messages) build both for the
// AVR firmware and on a host for unit tests and libFuzzer targets.

#ifdef ARDUINO
#include <Arduino.h>
#else
#include <stddef.h>
#include <stdint.h>
typedef uint8_t byte;
#ifndef F
#define F(s) (s)
#endif
#endif

// Protocol objects only keep a pointer to the debug port.
class SoftwareSerial;

#endif
