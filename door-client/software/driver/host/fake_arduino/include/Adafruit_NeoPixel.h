// Host stand-in for the Adafruit NeoPixel library: the ring's pixels as last shown.
#ifndef FAKE_ADAFRUIT_NEOPIXEL_H
#define FAKE_ADAFRUIT_NEOPIXEL_H

#include <stdint.h>

#include <algorithm>
#include <vector>

class Adafruit_NeoPixel;

namespace fake_arduino {
// Every pixel strip that exists, so a test can look at the status ring.
inline std::vector<Adafruit_NeoPixel*>& neopixels() {
    static auto* strips = new std::vector<Adafruit_NeoPixel*>;
    return *strips;
}
}  // namespace fake_arduino

using neoPixelType = uint16_t;
constexpr neoPixelType NEO_GRB = 0x52;
constexpr neoPixelType NEO_KHZ800 = 0x0000;

class Adafruit_NeoPixel {
public:
    Adafruit_NeoPixel(uint16_t n, uint16_t pin, neoPixelType type) : pixels(n), shown(n), pin(pin), type(type) {
        fake_arduino::neopixels().push_back(this);
    }
    ~Adafruit_NeoPixel() {
        auto& strips = fake_arduino::neopixels();
        strips.erase(std::remove(strips.begin(), strips.end(), this), strips.end());
    }
    Adafruit_NeoPixel(const Adafruit_NeoPixel&) = delete;
    Adafruit_NeoPixel& operator=(const Adafruit_NeoPixel&) = delete;
    void begin() { begun = true; }
    void show() {
        shown = pixels;
        shows++;
    }
    void setPixelColor(uint16_t n, uint32_t color) {
        if (n < pixels.size()) {
            pixels[n] = color;
        }
    }
    void setBrightness(uint8_t value) { brightness = value; }
    uint16_t numPixels() const { return static_cast<uint16_t>(pixels.size()); }
    static uint32_t Color(uint8_t r, uint8_t g, uint8_t b) {
        return (static_cast<uint32_t>(r) << 16) | (static_cast<uint32_t>(g) << 8) | b;
    }

    std::vector<uint32_t> pixels;
    std::vector<uint32_t> shown;
    uint16_t pin;
    neoPixelType type;
    uint8_t brightness = 255;
    bool begun = false;
    int shows = 0;
};

#endif
