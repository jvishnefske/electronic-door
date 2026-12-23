# Door client firmware

Arduino Uno (ATmega328P) firmware for the RS-485 door client: NFC reader,
door strike, NeoPixel status ring, speaker, serial LCD.

## Build and flash

```sh
pip install platformio==6.2.0
pio run -d door-client/software/driver            # .pio/build/uno/firmware.hex
pio run -d door-client/software/driver -t upload  # stk500v2 programmer over USB
```

Platform and library versions are pinned in `platformio.ini`. The client
holds no credentials: it talks only to the master on the RS-485 bus, and its
bus address is set by the master and stored in EEPROM.

## Releases

CI (`.github/workflows/firmware.yml`) builds every pull request and push.
Pushing a tag `v*` publishes a GitHub release with `door-client-uno.hex`,
`door-client-uno.elf` and `sha256sums.txt`. To flash a release:

```sh
sha256sum -c sha256sums.txt
avrdude -p atmega328p -c stk500v2 -P usb -U flash:w:door-client-uno.hex:i
```

## Protocol code on a host

`src/packetqueue.*`, `src/framing.*` and `src/messages.*` (frame decoding,
MODBUS CRC16, payload decoding) build without Arduino headers:

```sh
CXX=clang++ cmake -S host -B build-host -DDOOR_SANITIZE=ON
cmake --build build-host && ctest --test-dir build-host --output-on-failure
```

Fuzz targets: see `fuzz/README.md`.
