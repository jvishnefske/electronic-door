#ifndef Packet_H
#define Packet_H

#include "platform.h"
#include "definitions.h"
#include "utils.h"


#define B_START           0xFA
#define B_STOP            0xFB
#define B_ESCAPE          0xFE

#define MAX_PACKET_SIZE   64
#define P_H_LENGTH        5
#define P_F_LENGTH        2
#define P_H_F_LENGTH      7
#define MAX_PAYLOAD_SIZE  (MAX_PACKET_SIZE - P_H_F_LENGTH)
// Worst case: every byte of a full packet needs an escape byte.
#define MAX_ESCAPED_SIZE  (2 * MAX_PACKET_SIZE)

// Reserved Addresses
#define ADDR_MASTER     0x00
#define ADDR_BROADCAST  0xFF
#define ADDR_CLIENT_DEFAULT 0xFE

class Message {
  public:
    //Initializer
    Message();
    Message(byte function, byte length, const byte* payload);

    //Set functions. Returns false (and leaves an empty message) when length
    //is larger than MAX_PAYLOAD_SIZE.
    bool SetMsg(byte function, byte length, const byte* payload);

    //Message data
    byte function;
    byte length;
    byte payload[MAX_PAYLOAD_SIZE];
};

// MODBUS CRC16 (poly 0xA001, init 0xFFFF) as used on the RS-485 bus.
uint16_t Crc16Modbus(const byte* data, uint8_t length);

class Packet {
  public:
    //Initializers
    Packet();
    Packet(byte function, const byte* payload, byte length);

    //Get functions
    byte SrcAddr() const;
    byte DestAddr() const;
    byte TransID() const;
    uint16_t CRC() const;
    const Message& Msg() const;
    byte Func() const;
    byte MsgLength() const;
    byte Size() const;
    byte Escapes() const;
    byte EscapedSize() const;

    //Set functions
    void SetSrcAddr(byte addr);
    void SetDestAddr(byte addr);
    void SetTransID(byte transID);
    //Returns false (and leaves an empty message) when length > MAX_PAYLOAD_SIZE.
    bool SetMsg(byte function, const byte* payload, byte length);
    void SetDebugPort(SoftwareSerial*);

    //Functions
    uint16_t ComputeCRC() const;
    bool VerifyCRC() const;
    void SetCRC(uint16_t crc);
    //array must hold MAX_PACKET_SIZE bytes; returns the number written (Size()).
    byte ToArray(byte* array) const;
    //array must hold MAX_ESCAPED_SIZE bytes; returns the number written (EscapedSize()).
    byte ToEscapedArray(byte* array) const;

  private:
    SoftwareSerial* debugPort;

    //Header and footer info
    byte sourceAddr;
    byte destAddr;
    byte transactionID;
    uint16_t crc;

    //Message content
    Message message;
  };
#endif
