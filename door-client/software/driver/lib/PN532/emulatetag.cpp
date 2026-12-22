/**************************************************************************/
/*!
    @file     emulatetag.cpp
    @author   Armin Wieser
    @license  BSD
*/
/**************************************************************************/

#include "emulatetag.h"
#include "PN532_debug.h"

#include <string.h>

#define MAX_TGREAD


// Command APDU
constexpr uint8_t C_APDU_CLA = 0;
constexpr uint8_t C_APDU_INS = 1;  // instruction
constexpr uint8_t C_APDU_P1 = 2;  // parameter 1
constexpr uint8_t C_APDU_P2 = 3;  // parameter 2
constexpr uint8_t C_APDU_LC = 4;  // length command
constexpr uint8_t C_APDU_DATA = 5;  // data

constexpr uint8_t C_APDU_P1_SELECT_BY_ID = 0x00;
constexpr uint8_t C_APDU_P1_SELECT_BY_NAME = 0x04;

// Response APDU
constexpr uint8_t R_APDU_SW1_COMMAND_COMPLETE = 0x90;
constexpr uint8_t R_APDU_SW2_COMMAND_COMPLETE = 0x00;

constexpr uint8_t R_APDU_SW1_NDEF_TAG_NOT_FOUND = 0x6a;
constexpr uint8_t R_APDU_SW2_NDEF_TAG_NOT_FOUND = 0x82;

constexpr uint8_t R_APDU_SW1_FUNCTION_NOT_SUPPORTED = 0x6A;
constexpr uint8_t R_APDU_SW2_FUNCTION_NOT_SUPPORTED = 0x81;

constexpr uint8_t R_APDU_SW1_MEMORY_FAILURE = 0x65;
constexpr uint8_t R_APDU_SW2_MEMORY_FAILURE = 0x81;

constexpr uint8_t R_APDU_SW1_END_OF_FILE_BEFORE_REACHED_LE_BYTES = 0x62;
constexpr uint8_t R_APDU_SW2_END_OF_FILE_BEFORE_REACHED_LE_BYTES = 0x82;

// ISO7816-4 commands
constexpr uint8_t ISO7816_SELECT_FILE = 0xA4;
constexpr uint8_t ISO7816_READ_BINARY = 0xB0;
constexpr uint8_t ISO7816_UPDATE_BINARY = 0xD6;

bool EmulateTag::init(){
  pn532.begin();
  return pn532.SAMConfig();
}

void EmulateTag::setNdefFile(const uint8_t* ndef, const int16_t ndefLength){
  if(ndefLength < 0 || ndefLength > static_cast<int16_t>(NDEF_MAX_LENGTH - 2)){
	DMSG("ndef file too large (> NDEF_MAX_LENGHT -2) - aborting");
	return;
  }

  ndef_file[0] = ndefLength >> 8;
  ndef_file[1] = ndefLength & 0xFF;
  memcpy(ndef_file+2, ndef, ndefLength);
}

void EmulateTag::setUid(uint8_t* uid){
  uidPtr = uid;
}

bool EmulateTag::emulate(const uint16_t tgInitAsTargetTimeout){

  uint8_t command[] = {
        PN532_COMMAND_TGINITASTARGET,
        5,                  // MODE: PICC only, Passive only

        0x04, 0x00,         // SENS_RES
        0x00, 0x00, 0x00,   // NFCID1
        0x20,               // SEL_RES

        0,0,0,0,0,0,0,0,
        0,0,0,0,0,0,0,0,   // FeliCaParams
        0,0,

        0,0,0,0,0,0,0,0,0,0, // NFCID3t

        0, // length of general bytes
        0  // length of historical bytes
  };

  if(uidPtr != nullptr){  // if uid is set copy 3 bytes to nfcid1
    memcpy(command + 4, uidPtr, 3);
  }

  if(1 != pn532.tgInitAsTarget(command,sizeof(command), tgInitAsTargetTimeout)){
    DMSG("tgInitAsTarget failed or timed out!");
    return false;
  }

  buildCompatibilityContainer();
  tagWrittenByInitiator = false;
  currentFile = NONE;

  uint8_t rwbuf[APDU_BUFFER_SIZE];
  bool sessionActive = true;
  while(sessionActive){
    sessionActive = exchangeApdu(rwbuf, sizeof(rwbuf));
  }
  pn532.inRelease();
  return true;
}

// Receives one command APDU and sends its response; false once the reader has gone away.
bool EmulateTag::exchangeApdu(uint8_t* rwbuf, uint8_t size){
  const int16_t received = pn532.tgGetData(rwbuf, size);
  if(received < 0){
    DMSG("tgGetData failed!\n");
    return false;
  }
  const uint8_t sendlen = handleApdu(rwbuf, static_cast<uint8_t>(received));
  if(!pn532.tgSetData(rwbuf, sendlen)){
    DMSG("tgSetData failed\n!");
    return false;
  }
  return true;
}

void EmulateTag::buildCompatibilityContainer(){
  const uint8_t container[COMPATIBILITY_CONTAINER_SIZE] = {
    0, 0x0F,
    0x20,
    0, 0x54,
    0, 0xFF,
    0x04,       // T
    0x06,       // L
    0xE1, 0x04, // File identifier
    ((NDEF_MAX_LENGTH & 0xFF00) >> 8), (NDEF_MAX_LENGTH & 0xFF), // maximum NDEF file size
    0x00,       // read access 0x0 = granted
    static_cast<uint8_t>(tagWriteable ? 0x00 : 0xFF)  // write access 0x0 = granted | 0xFF = deny
  };
  memcpy(compatibilityContainer, container, sizeof(compatibilityContainer));
}

// Handles one command APDU of `received` bytes in rwbuf and writes the response APDU over it.
// Returns the response length.
uint8_t EmulateTag::handleApdu(uint8_t* rwbuf, uint8_t received){
  uint8_t sendlen = 0;
  switch(rwbuf[C_APDU_INS]){
  case ISO7816_SELECT_FILE:
    sendlen = handleSelect(rwbuf);
    break;
  case ISO7816_READ_BINARY:
    sendlen = handleReadBinary(rwbuf);
    break;
  case ISO7816_UPDATE_BINARY:
    sendlen = handleUpdateBinary(rwbuf, received);
    break;
  default:
    DMSG("Command not supported!");
    DMSG_HEX(rwbuf[C_APDU_INS]);
    DMSG("\n");
    setResponse(FUNCTION_NOT_SUPPORTED, rwbuf, &sendlen);
  }
  return sendlen;
}

uint8_t EmulateTag::handleSelect(uint8_t* rwbuf){
  static const uint8_t ndef_tag_application_name_v2[] = {0, 0x7, 0xD2, 0x76, 0x00, 0x00, 0x85, 0x01, 0x01 };
  const uint8_t p1 = rwbuf[C_APDU_P1];
  const uint8_t p2 = rwbuf[C_APDU_P2];
  const uint8_t lc = rwbuf[C_APDU_LC];
  uint8_t sendlen = 0;
  if(p1 == C_APDU_P1_SELECT_BY_NAME){
    if(0 == memcmp(ndef_tag_application_name_v2, rwbuf + C_APDU_P2, sizeof(ndef_tag_application_name_v2))){
      setResponse(COMMAND_COMPLETE, rwbuf, &sendlen);
    } else{
      DMSG("function not supported\n");
      setResponse(FUNCTION_NOT_SUPPORTED, rwbuf, &sendlen);
    }
    return sendlen;
  }
  if(p1 != C_APDU_P1_SELECT_BY_ID){
    return sendlen;   // unknown selection method: empty response, as before
  }
  const bool selectsFile = lc == 2 && rwbuf[C_APDU_DATA] == 0xE1 && (rwbuf[C_APDU_DATA+1] == 0x03 || rwbuf[C_APDU_DATA+1] == 0x04);
  if(p2 != 0x0c){
    DMSG("C_APDU_P2 != 0x0c\n");
    setResponse(COMMAND_COMPLETE, rwbuf, &sendlen);
  } else if(selectsFile){
    currentFile = (rwbuf[C_APDU_DATA+1] == 0x03) ? CC : NDEF;
    setResponse(COMMAND_COMPLETE, rwbuf, &sendlen);
  } else {
    setResponse(TAG_NOT_FOUND, rwbuf, &sendlen);
  }
  return sendlen;
}

// The response is the requested bytes followed by the status word; reads past the end of the
// selected file, or longer than the buffer can return, are refused.
uint8_t EmulateTag::handleReadBinary(uint8_t* rwbuf){
  uint8_t sendlen = 0;
  if(currentFile == NONE){
    setResponse(TAG_NOT_FOUND, rwbuf, &sendlen);
    return sendlen;
  }
  const uint16_t offset = (static_cast<uint16_t>(rwbuf[C_APDU_P1]) << 8) + rwbuf[C_APDU_P2];
  const uint8_t lc = rwbuf[C_APDU_LC];
  const uint8_t* file = (currentFile == CC) ? compatibilityContainer : ndef_file;
  const uint16_t fileSize = (currentFile == CC) ? COMPATIBILITY_CONTAINER_SIZE : NDEF_MAX_LENGTH;
  if(offset + lc > fileSize || lc + 2 > APDU_BUFFER_SIZE){
    setResponse(END_OF_FILE_BEFORE_REACHED_LE_BYTES, rwbuf, &sendlen);
    return sendlen;
  }
  memcpy(rwbuf, file + offset, lc);
  setResponse(COMMAND_COMPLETE, rwbuf + lc, &sendlen, lc);
  return sendlen;
}

uint8_t EmulateTag::handleUpdateBinary(uint8_t* rwbuf, uint8_t received){
  uint8_t sendlen = 0;
  if(!tagWriteable){
    setResponse(FUNCTION_NOT_SUPPORTED, rwbuf, &sendlen);
    return sendlen;
  }
  const uint16_t offset = (static_cast<uint16_t>(rwbuf[C_APDU_P1]) << 8) + rwbuf[C_APDU_P2];
  const uint8_t lc = rwbuf[C_APDU_LC];
  if(offset + lc > NDEF_MAX_LENGTH || C_APDU_DATA + lc > received){
    setResponse(MEMORY_FAILURE, rwbuf, &sendlen);
    return sendlen;
  }
  memcpy(ndef_file + offset, rwbuf + C_APDU_DATA, lc);
  setResponse(COMMAND_COMPLETE, rwbuf, &sendlen);
  tagWrittenByInitiator = true;

  const uint16_t ndef_length = (ndef_file[0] << 8) + ndef_file[1];
  if ((ndef_length > 0) && (ndef_length <= NDEF_MAX_LENGTH - 2) && (updateNdefCallback != nullptr)) {
    updateNdefCallback(ndef_file + 2, ndef_length);
  }
  return sendlen;
}

void EmulateTag::setResponse(responseCommand cmd, uint8_t* buf, uint8_t* sendlen, uint8_t sendlenOffset){
  switch(cmd){
  case COMMAND_COMPLETE:
    buf[0] = R_APDU_SW1_COMMAND_COMPLETE;
    buf[1] = R_APDU_SW2_COMMAND_COMPLETE;
    *sendlen = 2 + sendlenOffset;
    break;
  case TAG_NOT_FOUND:
    buf[0] = R_APDU_SW1_NDEF_TAG_NOT_FOUND;
    buf[1] = R_APDU_SW2_NDEF_TAG_NOT_FOUND;
    *sendlen = 2;    
    break;
  case FUNCTION_NOT_SUPPORTED:
    buf[0] = R_APDU_SW1_FUNCTION_NOT_SUPPORTED;
    buf[1] = R_APDU_SW2_FUNCTION_NOT_SUPPORTED;
    *sendlen = 2; 
    break;
  case MEMORY_FAILURE:
    buf[0] = R_APDU_SW1_MEMORY_FAILURE;
    buf[1] = R_APDU_SW2_MEMORY_FAILURE;
    *sendlen = 2;
    break;
  case END_OF_FILE_BEFORE_REACHED_LE_BYTES:
    buf[0] = R_APDU_SW1_END_OF_FILE_BEFORE_REACHED_LE_BYTES;
    buf[1] = R_APDU_SW2_END_OF_FILE_BEFORE_REACHED_LE_BYTES;
    *sendlen= 2;
    break;
  }
}
