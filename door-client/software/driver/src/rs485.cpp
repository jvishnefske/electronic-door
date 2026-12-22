#include "rs485.h"
//#define DEBUG1


// initialize the serial port connected to the RS485 adapter
rs485::rs485 (uint8_t serial_dir) : serDir(serial_dir), debugPort(nullptr), lastRcv(0) {
  LOG_DUMP(F("rs485::rs485()\r\n"));
  pinMode(serial_dir, OUTPUT);
  digitalWrite(serial_dir, RS485Receive);  // Init Transceiver   
  Serial.begin(RS485_BAUD);   // set the data rate 
}

void rs485::SetDebugPort(SoftwareSerial* port)  {
  LOG_DUMP(F("rs485::SetDebugPort()\r\n"));
  debugPort = port;
}

uint8_t rs485::Send(uint8_t* data, uint8_t len) {
  LOG_DUMP(F("rs485::Send()\r\n"));
  while (Serial.available())  {
    Serial.read();    //flush buffer
  }
  delay(10);
  if(Serial.available())  {
    LOG_DEBUG(F("Bus is busy, aborting send to avoid collision\r\n"));
    return ERR_BUSY_BUS;
  }
  digitalWrite(serDir, RS485Transmit);  // Enable RS485 Transmit
  delay(20);
  Serial.write(B_START);
  LOG_DEBUG(F("Sending: "));
  LOG_DEBUG(B_START);
  LOG_DEBUG(' ');
  for (uint8_t sByte = 0; sByte < len; sByte ++)  {
    Serial.write(data[sByte]);          // Send byte to bus
    LOG_DEBUG(data[sByte]);
    LOG_DEBUG(' ');
  }
  Serial.write(B_STOP);
  LOG_DEBUG(B_STOP);
  LOG_DEBUG(F("\r\n"));
  delay(20);
  digitalWrite(serDir, RS485Receive);  // Disable RS485 Transmit

  return this->CheckEcho(data, len);
}

// The transceiver hears its own transmission; anything else on the bus means a collision.
uint8_t rs485::CheckEcho(const uint8_t* data, uint8_t len)  {
  const int expected = len + 2;
  if (Serial.available() > expected)  {
    LOG_ERROR(F("ERROR: Collision; packet read is longer than packet written \r\n"));
    return ERR_COLLISION;
  }
  if (Serial.available() < expected)  {
    LOG_DEBUG(Serial.available());
    LOG_DEBUG(F(" bytes read is less than "));
    LOG_DEBUG(expected);
    LOG_DEBUG(F(" bytes written"));
    LOG_DEBUG(F("\r\n"));
    LOG_ERROR(F("ERROR: Lost Data\r\n"));
    return ERR_LOSTDATA;
  }
  if (this->Receive() != B_START)  {
    LOG_ERROR(F("ERROR: Collision; First byte read is not first byte written \r\n"));
    return ERR_COLLISION;
  }
  for (uint8_t i = 0; i < len; i++)  {
    if(data[i] != this->Receive())  {
      LOG_ERROR(F("ERROR: Collision; Some read bytes do not match written bytes \r\n"));
      return ERR_COLLISION;
    }
  }
  if (this->Receive() != B_STOP)  {
    LOG_ERROR(F("ERROR: Collision; Last byte read is not last byte written \r\n"));
    return ERR_COLLISION;
  }
  LOG_INFO(F("Successfully sent packet\r\n"));
  return 0;
}

inline uint8_t rs485::Send(uint8_t data) {
  LOG_DUMP(F("rs485::Send()\r\n"));
  return this->Send(&data);
}

byte rs485::Receive() {
  LOG_DUMP(F("rs485::Receive\r\n"));
  this->lastRcv = millis();
  byte byteReceived = 0;
  Serial.readBytes(&byteReceived, 1);    // Read received byte
  return byteReceived;
}

int rs485::Available() {
  LOG_DUMP(F("rs485::Available()\r\n"));
  return Serial.available();
}
