
#ifndef AUDIO_H
#define AUDIO_H

#include <Arduino.h>
#include <SoftwareSerial.h>
#include "definitions.h"
#include "utils.h"
#include "notes.h"
#include "messages.h"


class Audio
{
  public:
    explicit Audio(byte);
    void SetDebugPort(SoftwareSerial* dbgPort);
    void Play(const struct tune& newTune);
    void Play(const byte melody[], const byte durations[], byte length);
    void Update();

  private:
    void StartNote() const;
    SoftwareSerial* debugPort = nullptr;
    byte audioPin;
    bool playing = false;
    uint32_t currentNoteStartTime = 0;
    uint8_t noteIndex = 0;
    struct tune currentTune = {};
};
#endif
