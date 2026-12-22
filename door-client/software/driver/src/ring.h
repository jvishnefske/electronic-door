#ifndef RING_H
#define RING_H

#include <Arduino.h>
#include <Adafruit_NeoPixel.h>
#ifdef __AVR__
  #include <avr/power.h>
#endif
#include "definitions.h"
#include "messages.h"

constexpr uint8_t M_SAME = 0;
constexpr uint8_t M_SOLID = 1;
constexpr uint8_t M_FLASH = 2;
constexpr uint8_t M_PULSE = 3;
constexpr uint8_t M_CHASE = 4;
constexpr uint8_t M_HEART = 5;


class Ring {
  public:
    Ring(uint8_t, uint8_t);
    void lightAll(uint32_t);

    void SetMode(struct lightMode newMode);
    void SetMode(byte m, uint32_t c1, uint32_t c2, int p, int d);
    void Solid(uint32_t c, int d);
    void Flash(uint32_t c1, uint32_t c2, int p, int d);
    void Pulse(uint32_t c, int p, int d);
    void Chase(uint32_t c1, uint32_t c2, int p, int d);
    void Heart(uint32_t c, int p, int d);
    void SetColor1(uint32_t c);
    void SetColor2(uint32_t c);
    void SetPeriod(int period);
    void Update();

  private:
    uint8_t num_LEDs;
    uint8_t pin;
    uint8_t mode = M_SAME;
    Adafruit_NeoPixel pixels;
    uint32_t last_change = millis();
    uint32_t color1 = 0;
    uint32_t color2 = 0;
    byte dim[3] = {0, 0, 0};

    uint16_t period = 0;
    byte index = 0;
    uint8_t state = 0;

    uint8_t tempMode = M_SAME;
    uint16_t tempDuration = 0;
    uint32_t tempStarted = 0;
    uint32_t tempColor1 = 0;
    uint32_t tempColor2 = 0;
    byte tempPeriod = 0;
    byte tempIndex = 0;
};



#endif
