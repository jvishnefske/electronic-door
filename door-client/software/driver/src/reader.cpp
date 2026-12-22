#include "reader.h"

// Results of poll()
constexpr uint8_t POLL_NO_CARD = 0;
constexpr uint8_t POLL_CARD_READ = 1;
constexpr uint8_t POLL_READER_FAILED = 2;

constexpr uint8_t INIT_ATTEMPTS = 3;

Reader::Reader()
#if defined(READER_PN532)
  : pn532spi(SPI, NFC_CS_PIN), nfc(pn532spi)
#elif defined(READER_RC522)
  : mfrc522(NFC_CS_PIN, NFC_RESET_PIN)
#endif
{
}

void Reader::SetDebugPort(SoftwareSerial* dbgPort)  {
  this->debugPort = dbgPort;
}

boolean Reader::start() {
  //TODO: add reader detection?
  #ifdef READER_RC522
  SPI.begin();      //init SPI bus
  #endif
  return this->Initialize();
}

bool Reader::Initialize()  {
  LOG_DEBUG(F("Initializing NFC reader: "));
  #ifdef READER_PN532
  LOG_DEBUG(F("PN532\r\n"));
  #endif
  #ifdef READER_RC522
  LOG_DEBUG(F("MFRC522\r\n"));
  #endif

  for (uint8_t i = 1; i <= INIT_ATTEMPTS; i++)  {
    LOG_DEBUG(F("Initialization attempt: "));
    LOG_DEBUG(i);
    LOG_DEBUG(F("\r\n"));
    if (i == INIT_ATTEMPTS)  {
      //Do a hard reset on 3rd attempt.  Maybe it will help?
      LOG_DEBUG(F("Failed to initialize reader 2 times. Commencing hard reset.\r\n"));
      digitalWrite(NFC_RESET_PIN, 0);
      #ifdef READER_RC522
      SPI.end();
      SPI.begin();
      #endif
      delay(100);   //longer than necessary
      digitalWrite(NFC_RESET_PIN, 1);
      delay(100);
    }
    #if defined(READER_RC522)
    mfrc522.PCD_Init();
    #elif defined(READER_PN532)
    nfc.begin();
    #else
    LOG_DEBUG(F("No reader specified!\r\n"));
    return false;
    #endif
    if (this->IsAlive())  {
      #ifdef READER_PN532
      //configure board to read RFID tags
      nfc.SAMConfig();
      nfc.setPassiveActivationRetries(2);  //reduce card read retries to prevent hang
      #endif
      LOG_DEBUG(F("Reader initialized successfully\r\n"));
      return true;
    }
    else  {
      LOG_DEBUG(F("Failed to initialise reader\r\n"));
    }
  }
  LOG_ERROR(F("Could not initialize reader after 3 attempts\r\n"));
  // The MFRC522 self-test is not used: it always fails, possibly because of counterfeit chips.
  return false;
}

bool Reader::IsAlive()  {
  #if defined(READER_PN532)
  return nfc.getFirmwareVersion() != 0;
  #elif defined(READER_RC522)
  const byte v = mfrc522.PCD_ReadRegister(mfrc522.VersionReg);
  return (v != 0x00) && (v != 0xFF);
  #else
  return false;
  #endif
}

uint8_t Reader::poll(uint8_t uid[], uint8_t* len)
{
  // Check if reader is still working
  if (!this->IsAlive())  {
    LOG_ERROR(F("NFC Reader has stopped responding\r\n"));
    if (!this->Initialize())  {
      return POLL_READER_FAILED;
    }
  }
  for (byte i = 0; i < UID_BUFFER_SIZE; i++)  {
    uid[i] = 0;  // Buffer to store the returned UID
  }

  #if defined(READER_PN532)
  // 4-byte UIDs are usually Mifare Classic cards, 7-byte ones Mifare Ultralight.
  if (nfc.readPassiveTargetID(PN532_MIFARE_ISO14443A, uid, len, 50))  {
    LOG_DEBUG(F("Successfully read card serial\r\n"));
    return POLL_CARD_READ;
  }
  #elif defined(READER_RC522)
  // Look for new cards
  if (mfrc522.PICC_IsNewCardPresent())  {
    LOG_DEBUG(F("New NFC card detected\r\n"));
    // Select one of the cards
    if (!mfrc522.PICC_ReadCardSerial())  {
      LOG_ERROR(F("Failed to read card UID!\r\n"));
      return POLL_NO_CARD;
    }
    LOG_DEBUG(F("Successfully read card serial\r\n"));
    for (byte i = 0; i < mfrc522.uid.size; i++) {
      uid[i] = mfrc522.uid.uidByte[i];
    }
    *len = mfrc522.uid.size;
    return POLL_CARD_READ;
  }
  #endif
  return POLL_NO_CARD;
}
