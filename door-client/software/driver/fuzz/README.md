# Fuzz targets

libFuzzer targets for the door client's RS-485 protocol code, built on a host
with ASan and UBSan (`host/CMakeLists.txt`, `-DDOOR_FUZZ=ON`).

| Target | Input | Oracles |
| --- | --- | --- |
| `fuzz_frame_decoder` | raw bus bytes | accepted frames are in bounds, CRC valid, and re-encode/decode unchanged |
| `fuzz_packet_roundtrip` | header fields, payload, line noise | oversized payloads refused; encode/decode round trip; decoder resynchronises after noise plus two stop bytes |
| `fuzz_messages` | function byte + payload | address, tune, light pattern, unlock time and LCD text decoders stay in bounds and return the payload's values |

Seeds are kept as hex text in `seeds/<target>/*.hex` (frames include one captured
from the legacy server's test script); `python3 seeds.py` writes them out as
binary inputs under `seed-corpus/<target>/` in the current directory. `frame.dict` holds the reserved frame bytes.

```sh
CXX=clang++ cmake -S host -B build-fuzz -DDOOR_FUZZ=ON && cmake --build build-fuzz
python3 fuzz/seeds.py
mkdir -p work && ./build-fuzz/fuzz_frame_decoder work seed-corpus/fuzz_frame_decoder \
  -dict=fuzz/frame.dict -max_total_time=60
```

Without `-DDOOR_FUZZ=ON` (any compiler), each target is linked with `replay_main.cpp`
instead of libFuzzer and `ctest` replays `seeds/<target>` (`<target>_seeds`; `.hex` files are
decoded as hex text), so the seeds and oracles are checked on every host build and measured
by the coverage job.

CI (`.github/workflows/fuzz.yml`) runs each target for 60 s on pull requests
and pushes, 600 s daily, and on demand; the corpus is kept in the Actions cache.
A crash is a bug: fix the code and add the input as a regression test in
`host/test_protocol.cpp`.
