#ifndef READER_H
#define READER_H

#include <Arduino.h>
#include "definitions.h"
#include "utils.h"

#include <SoftwareSerial.h>

#include <SPI.h>

//#define READER_PN532
#ifdef READER_PN532
#include "PN532.h"
#include <PN532_SPI.h>
#endif

// #define READER_RC522
#ifdef READER_RC522
#include "MFRC522.h"
#endif

// ISO 14443A UIDs are 4, 7 or 10 bytes; poll() needs room for the longest.
constexpr uint8_t UID_BUFFER_SIZE = 10;

class Reader {
  public:
    Reader();
    uint8_t poll(uint8_t*, uint8_t*);
    boolean start();
    void SetDebugPort(SoftwareSerial* dbgPort);

  private:
    SoftwareSerial* debugPort = nullptr;
#ifdef READER_PN532
    PN532_SPI pn532spi;
    PN532 nfc;
#endif
#ifdef READER_RC522
    MFRC522 mfrc522;
#endif
    bool Initialize();
    bool IsAlive();
};

#endif
