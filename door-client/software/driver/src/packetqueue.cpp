#include "packetqueue.h"
#ifdef ARDUINO
#include <SoftwareSerial.h>
#endif

static inline bool NeedsEscape(byte b)  {
  return b == B_START || b == B_STOP || b == B_ESCAPE;
}

//Initialize empty message
Message::Message() : function(0), length(0)  {
  for (uint8_t i = 0; i < MAX_PAYLOAD_SIZE; i++)  {
    this->payload[i] = 0;
  }
}

Message::Message(byte f, byte l, const byte* p) : Message()  {
  this->SetMsg(f, l, p);
}

bool Message::SetMsg(byte func, byte length, const byte* payload)  {
  this->function = func;
  if (length > MAX_PAYLOAD_SIZE || (length > 0 && payload == nullptr))  {
    this->length = 0;
    return false;
  }
  arrayCopy(payload, this->payload, length);
  this->length = length;
  return true;
}

uint16_t Crc16Modbus(const byte* data, uint8_t length)  {
  uint16_t crc = 0xFFFF;
  for (uint8_t pos = 0; pos < length; pos++) {
    crc ^= (uint16_t)data[pos];          // XOR byte into least sig. byte of crc
    for (uint8_t i = 8; i != 0; i--) {   // Loop over each bit
      if ((crc & 0x0001) != 0) {         // If the LSB is set
        crc >>= 1;                       // Shift right and XOR 0xA001
        crc ^= 0xA001;
      }
      else {                             // Else LSB is not set
        crc >>= 1;                       // Just shift right
      }
    }
  }
  return crc;
}

//initialize empty packet
Packet::Packet()
  : debugPort(nullptr), sourceAddr(0), destAddr(0), transactionID(0), crc(0)  {
}

//Initialize packet based on function info
Packet::Packet(byte f, const byte* p, byte l) : Packet()  {
  this->SetMsg(f, p, l);
}

void Packet::SetDebugPort(SoftwareSerial* port)  {
  LOG_DUMP(F("Packet::SetDebugPort()\r\n"));
  debugPort = port;
}

//Write the unescaped packet (header, payload, CRC) to array
byte Packet::ToArray(byte* array) const  {
  byte index = 0;
  array[index++] = this->transactionID;
  array[index++] = this->sourceAddr;
  array[index++] = this->destAddr;
  array[index++] = this->message.function;
  array[index++] = this->message.length;

  for (uint8_t i = 0; i < this->message.length; i++)  {
    array[index++] = this->message.payload[i];
  }
  array[index++] = this->crc >> 8;
  array[index++] = this->crc & 0xFF;
  return index;
}

//Compute MODBUS CRC16 over header and payload (everything but the CRC itself)
uint16_t Packet::ComputeCRC() const  {
  byte data[MAX_PACKET_SIZE];
  this->ToArray(data);
  return Crc16Modbus(data, this->Size() - P_F_LENGTH);
}

bool Packet::VerifyCRC() const  {
  return this->crc == this->ComputeCRC();
}

//Calculate number of bytes in the packet that need escaping
byte Packet::Escapes() const  {
  byte unescapedArray[MAX_PACKET_SIZE];
  byte size = this->ToArray(unescapedArray);
  byte escapes = 0;
  for (uint8_t i = 0; i < size; i++)  {
    if (NeedsEscape(unescapedArray[i]))  {
      escapes++;
    }
  }
  return escapes;
}

//Write the packet with escape bytes inserted before reserved byte values
byte Packet::ToEscapedArray(byte* array) const  {
  byte unescapedArray[MAX_PACKET_SIZE];
  byte size = this->ToArray(unescapedArray);
  byte j = 0;
  for (uint8_t i = 0; i < size; i++)  {
    if (NeedsEscape(unescapedArray[i]))  {
      array[j++] = B_ESCAPE;
    }
    array[j++] = unescapedArray[i];
  }
  return j;
}

/*==========( Set Functions )==========*/
bool Packet::SetMsg(byte function, const byte* payload, byte length)  {
  return this->message.SetMsg(function, length, payload);
}

void Packet::SetSrcAddr(byte addr)  {
  this->sourceAddr = addr;
}

void Packet::SetDestAddr(byte addr)  {
  this->destAddr = addr;
}

void Packet::SetTransID(byte transID)  {
  this->transactionID = transID;
}

void Packet::SetCRC(uint16_t crc)  {
  this->crc = crc;
}

/*==========( Get Functions )==========*/
const Message& Packet::Msg() const  {
  return this->message;
}

byte Packet::Func() const  {
  return this->message.function;
}

byte Packet::DestAddr() const  {
  return this->destAddr;
}

byte Packet::SrcAddr() const  {
  return this->sourceAddr;
}

byte Packet::TransID() const  {
  return this->transactionID;
}

uint16_t Packet::CRC() const  {
  return this->crc;
}

byte Packet::Size() const  {
  return this->message.length + P_H_F_LENGTH;
}

byte Packet::MsgLength() const  {
  return this->message.length;
}

byte Packet::EscapedSize() const  {
  return this->Size() + this->Escapes();
}
