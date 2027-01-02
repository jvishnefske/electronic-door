// Storage for the stand-ins' own state: built on first use and never destroyed, because global
// firmware objects still use the Arduino objects from their destructors, after other statics are gone.
#ifndef FAKE_ARDUINO_STATIC_H
#define FAKE_ARDUINO_STATIC_H

namespace fake_arduino {

template <typename T>
union never_destroyed {
    T value;
    never_destroyed() : value() {}
    ~never_destroyed() {}
    never_destroyed(const never_destroyed&) = delete;
    never_destroyed& operator=(const never_destroyed&) = delete;
};

// The one T of the host build, for the life of the process.
template <typename T>
T& the() {
    static never_destroyed<T> holder;
    return holder.value;
}

}  // namespace fake_arduino

#endif
