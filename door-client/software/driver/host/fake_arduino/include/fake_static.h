// Storage for the stand-ins' own state: built on first use and never destroyed, because global
// firmware objects still use the Arduino objects from their destructors, after other statics are gone.
#ifndef FAKE_ARDUINO_STATIC_H
#define FAKE_ARDUINO_STATIC_H

#include <memory>

namespace fake_arduino {

// The one T of the host build, for the life of the process.
template <typename T>
T& the() {
    static T* const instance = std::construct_at(std::allocator<T>{}.allocate(1));
    return *instance;
}

}  // namespace fake_arduino

#endif
