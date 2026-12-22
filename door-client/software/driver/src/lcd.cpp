#include "lcd.h"

#include <Arduino.h>

constexpr long LCD_BAUD = 9600;
constexpr uint8_t LCD_LINE_LENGTH = 16;
constexpr uint8_t LCD_CHARACTERS = 32;
constexpr uint8_t LCD_SECOND_LINE = 0x40;

LCD::LCD() : lcd(LCD_SERIAL_RX, LCD_SERIAL_TX) {
  lcd.begin(LCD_BAUD);
  this->Clear();
  this->Home();
  this->SetContrast(50);
  this->SetBacklight(8);
}

void LCD::SendCommand(uint8_t command) {
  lcd.write(0xFE);
  lcd.write(command);
}

void LCD::Print(const char* text) {
  this->Clear();
  this->Home();
  byte p = 0;
  while(text[p] != '\0' && p < LCD_CHARACTERS)
  {
    if (p == LCD_LINE_LENGTH)
      this->SetCursor(LCD_SECOND_LINE);
    lcd.write(text[p++]);
  }
}

void LCD::Home() {
  this->SendCommand(0x46);
}

void LCD::On() {
  this->SendCommand(0x41);
}

void LCD::Off() {
  this->SendCommand(0x42);
}

void LCD::Clear() {
  this->SendCommand(0x51);
}

void LCD::SetCursor(uint8_t pos) {
  this->SendCommand(0x45);
  lcd.write(pos);
}

void LCD::SetBAUD(uint8_t baud) {
  this->SendCommand(0x61);
  lcd.write(baud);
}

void LCD::SetContrast(uint8_t contrast) {
  this->SendCommand(0x52);
  lcd.write(contrast);
}

void LCD::SetBacklight(uint8_t brightness) {
  this->SendCommand(0x53);
  lcd.write(brightness);
}
