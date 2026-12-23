#ifndef DEFINITIONS_H
#define DEFINITIONS_H

#include "platform.h"

// Module selection
#define MOD_SERIAL
#define MOD_LIGHT_RING
#define MOD_LATCH
#define MOD_ALARM_BUTTON
#define MOD_DOOR_SWITCH
#define MOD_NFC_READER
#define MOD_DOORBELL
#define MOD_CHIME
#define MOD_LCD

// Pin assignments
constexpr uint8_t RS485_RX = 0;  // Reserved for hardware serial
constexpr uint8_t RS485_TX = 1;  // Reserved for hardware serial
constexpr uint8_t RING_PIN = 2;  // Pin communicating with NeoPixel Ring
constexpr uint8_t NFC_RESET_PIN = 3;  // Pin to reset RC522 NFC module
constexpr uint8_t LCD_SERIAL_TX = 4;  // Serial data for LCD
constexpr uint8_t LATCH_PIN = 5;  // Digital pin to trigger door strike circuit
constexpr uint8_t SSerialRX = 6;  // Debug Serial Receive pin (Not used)
constexpr uint8_t SSerialTX = 7;  // Debug Serial Transmit pin
constexpr uint8_t SSerialTxControl = 8;  // RS485 Direction control
constexpr uint8_t SPEAKER_PIN = 9;  // Tone generation pin
constexpr uint8_t NFC_CS_PIN = 10;  // SPI Slave Select pin
constexpr uint8_t NFC_SPI_1 = 11;  // Reserved for hardware SPI for NFC reader
constexpr uint8_t NFC_SPI_2 = 12;  // Reserved for hardware SPI for NFC reader
constexpr uint8_t NFC_SPI_3 = 13;  // Reserved for hardware SPI for NFC reader
constexpr uint8_t ALARM_BUTTON_PIN = 14;  // Big button to arm the alarm
constexpr uint8_t DOOR_SWITCH_PIN = 15;  // Magnetic switch on door
constexpr uint8_t LCD_SERIAL_RX = 16;  // Not actually connected but need pin assigned for now
constexpr uint8_t DOOR_BELL_PIN = 17;  // Door bell pin

// Log level: 0 (default, logging compiled out) to 5; set it with a build flag such as -DLOG_LVL=4.

//Force client address (for testing only)
constexpr bool FORCE_CLIENT_ADDRESS = true;
constexpr uint8_t FORCED_CLIENT_ADDRESS = 0x09;

// NFC Reader selection
//#define READER_RC522
#define READER_PN532

// Constants for audio playback
constexpr uint8_t USER_TUNE_LENGTH = 30;  // Max number of notes in entry melody

// Constants for PN532 NFC reader
constexpr uint32_t NFC_READ_INTERVAL = 100;  // time in ms between NFC reads
constexpr uint32_t ID_SEND_INTERVAL = 1000;  // time in ms between sending card IDs
constexpr uint32_t SAME_ID_SEND_INTERVAL = 5000;  // time in ms between re-sending same card ID

// Constants for NeoPixel ring
constexpr uint8_t NUMPIXELS = 16;  // Number of NeoPixels in Ring

#endif
