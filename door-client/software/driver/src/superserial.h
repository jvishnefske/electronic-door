#ifndef SUPERSERIAL_H
#define SUPERSERIAL_H

#include <Arduino.h>
#include "definitions.h"
#include "utils.h"
#include "packetqueue.h"
#include "framing.h"
#include "rs485.h"
#include <SoftwareSerial.h>  //DEBUG

// Command bytes
constexpr uint8_t F_SET_CONFIG = 0x00;
constexpr uint8_t F_UNLOCK_DOOR = 0x01;
constexpr uint8_t F_LOCK_DOOR = 0x02;
constexpr uint8_t F_SEND_ID = 0x03;
constexpr uint8_t F_SET_LCD = 0x04;
constexpr uint8_t F_PLAY_TUNE = 0x05;
constexpr uint8_t F_DOOR_STATE = 0x07;
constexpr uint8_t F_ALARM_BUTTON = 0x06;
constexpr uint8_t F_SET_LIGHTS = 0x08;
constexpr uint8_t F_DENY_CARD = 0x0C;
constexpr uint8_t F_DOOR_BELL = 0x0D;
constexpr uint8_t F_CLIENT_START = 0x0E;
constexpr uint8_t F_HEARTBEAT = 0xCC;

constexpr uint8_t F_NOP = 0x0B;
constexpr uint8_t F_ACK = 0xAA;
constexpr uint8_t F_NAK = 0xAB;

// Other Settings
constexpr uint32_t HEARTBEAT_TIMEOUT = 60000;


class SuperSerial
{
  public:
    SuperSerial(rs485*, byte);
    void SetAddress(byte addr);
    void SetDebugPort(SoftwareSerial*);
    int QueueLength();
    void QueueMessage(byte, const byte*, byte);
    bool NewMessage() const;
    bool DataQueued() const;
    void Update();
    Message GetMessage();

  private:
    bool newMessage = false;
    bool dataQueued = false;

    //Message/Packet Buffers
    FrameDecoder decoder;
    Packet receivedPacket;
    Packet queuedPacket;
    Packet responsePacket;

    uint8_t currentTransaction = 0;
    uint32_t lastPacketSend = 0;
    uint8_t retryTimeout = 100;   // ms (not yet configurable from the server)
    uint8_t maxRetries = 3;
    uint8_t retryCount = 0;

    rs485* bus;
    byte deviceAddress;
    SoftwareSerial* debugPort = nullptr;
    bool GetPacket();
    void SendPacket(Packet*);
    bool HandlePacket();
    void SendControl(byte function, byte transactionID);
    void SendACK(byte transID);
};

#endif
