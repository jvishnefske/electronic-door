#ifndef UTILS_H
#define UTILS_H

#include "platform.h"
#include "definitions.h"

//#define LOG_LVL 4

#define LOG_ERROR(t)    ((void)0)
#define LOG_WARNING(t)  ((void)0)
#define LOG_INFO(t)     ((void)0)
#define LOG_DEBUG(t)    ((void)0)
#define LOG_DUMP(t)     ((void)0)

// Logging writes to the debug port the caller has set; a class whose port
// has not been set yet (for instance during construction) logs nothing.
template <typename Port, typename Text>
inline void LogTo(Port* port, const Text& text)  {
  if (port != nullptr)  {
    port->print(text);
  }
}

#if LOG_LVL > 0
  #undef LOG_ERROR
  #define LOG_ERROR(t)    LogTo(debugPort, t)
#if LOG_LVL > 1
  #undef LOG_WARNING
  #define LOG_WARNING(t)  LogTo(debugPort, t)
#endif
#if LOG_LVL > 2
  #undef LOG_INFO
  #define LOG_INFO(t)     LogTo(debugPort, t)
#endif
#if LOG_LVL > 3
  #undef LOG_DEBUG
  #define LOG_DEBUG(t)    LogTo(debugPort, t)
#endif
#if LOG_LVL > 4
  #undef LOG_DUMP
  #define LOG_DUMP(t)     LogTo(debugPort, t)
#endif
#endif

#ifdef __AVR__
//from Adafruit
// Bytes between the top of the heap and the stack (the distance from the heap end to a stack local).
// __heap_start (a linker symbol) and __brkval (avr-libc's heap end, null until the first malloc)
// are only read here, so they are declared const.
inline int freeRam ()
{
  extern const char __heap_start;
  extern const char* const __brkval;
  const char stackMarker = 0;
  const char *heapEnd = (__brkval == nullptr) ? &__heap_start : __brkval;
  return static_cast<int>(&stackMarker - heapEnd);
}
#endif

// Number of elements in a C array (the target's toolchain has no std::size).
template <typename T, size_t N>
constexpr size_t ArraySize(const T (&)[N])  {
  return N;
}

//copy contents of array1 to array 2
inline void arrayCopy (const uint8_t* array1, uint8_t* array2, uint8_t length, uint8_t offset=0)  {
  for (uint8_t i = 0; i < length; i++)  {
    array2[i] = array1[i + offset];
  }
}

#endif
