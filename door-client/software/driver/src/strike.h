#ifndef STRIKE_H
#define STRIKE_H

#include <Arduino.h>
#include "definitions.h"
#include "utils.h"

constexpr uint32_t STRIKE_HIGH_TIME = 1000;
constexpr uint16_t HOLD_DUTY_CYCLE = 1023;

class Strike  {
  public:
    explicit Strike(byte sPin);
    void Lock();
    void Unlock(uint16_t duration = 0);
    void Update();
    bool Locked();
    bool HoldingOpen();
  private:
    byte strikePin;
    bool locked = true;
    bool holdingOpen = false;
    uint32_t unlockTime = 0;
    uint32_t unlockDuration = 0;
};

#endif
