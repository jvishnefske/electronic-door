#ifndef RS485_H
#define RS485_H

#include <Arduino.h>
#include <SoftwareSerial.h>
#include "definitions.h"
#include "utils.h"
#include "packetqueue.h"

constexpr uint32_t RS485_BAUD = 9600;
constexpr uint8_t FLAG = 0x7E;
constexpr uint8_t ESCAPE = 0x7D;

constexpr uint8_t RS485Transmit = HIGH;
constexpr uint8_t RS485Receive = LOW;

constexpr uint8_t ERR_COLLISION = 0xE1;
constexpr uint8_t ERR_LOSTDATA = 0xE2;
constexpr uint8_t ERR_BUSY_BUS = 0xE3;

// Times
constexpr uint32_t T_MIN_WAIT = 10;

class rs485 {
  public:
    explicit rs485(uint8_t);
    byte Receive();
    uint8_t Send(uint8_t* data, uint8_t len = 1);
    inline uint8_t Send(uint8_t data);
    int Available();
    void SetDebugPort(SoftwareSerial*);

  private:
    uint8_t CheckEcho(const uint8_t* data, uint8_t len);
    uint8_t serDir;
    SoftwareSerial* debugPort = nullptr;
    unsigned long lastRcv = 0;
};

#endif
