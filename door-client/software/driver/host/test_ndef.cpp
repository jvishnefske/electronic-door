// Host test of the PN532 library's MIFARE Classic NDEF URI writer, against the simulated PN532
// in fake_arduino/ (which stores the blocks the library writes to the card).
#include <algorithm>
#include <array>
#include <iostream>
#include <source_location>
#include <string>
#include <vector>

#include "PN532.h"
#include "PN532_SPI.h"
#include "SPI.h"
#include "fake_arduino.h"
#include "pn532_sim.h"

namespace {

struct Tally {
  int failures = 0;
  int checks = 0;
};

Tally& tally() {
  static Tally counts;
  return counts;
}

void Check(bool ok, const std::source_location& where = std::source_location::current()) {
  tally().checks++;
  if (!ok) {
    std::cout << where.file_name() << ':' << where.line() << ": FAILED\n";
    tally().failures++;
  }
}

using Bytes = std::vector<uint8_t>;
constexpr uint8_t kChipSelect = 10;

// The NDEF URI helper lays the record out over the three data blocks of a MIFARE Classic sector:
// TLV 03, record header D1 01, payload length, type 'U', URI identifier, the URI, then the 0xFE
// terminator TLV, followed by the sector trailer with the NDEF key A.
void TestNdefUri() {
  fake_arduino::reset();
  fake_arduino::pn532_sim card(kChipSelect);
  PN532_SPI spi(SPI, kChipSelect);
  PN532 nfc(spi);
  nfc.begin();
  const std::string alphabet = "abcdefghijklmnopqrstuvwxyz0123456789ABCDEFGH";
  for (size_t len : {1u, 6u, 7u, 8u, 15u, 22u, 23u, 24u, 30u, 38u}) {
    card.classic_blocks.clear();
    const std::string url = alphabet.substr(0, len);
    Check(nfc.mifareclassic_WriteNDEFURI(2, 0x03, url.c_str()) == 1);
    Check(card.classic_blocks.size() == 4);
    Bytes data;
    for (uint8_t block = 8; block < 11; block++) {
      data.insert(data.end(), card.classic_blocks[block].begin(), card.classic_blocks[block].end());
    }
    const Bytes header = {0x00, 0x00, 0x03, static_cast<uint8_t>(len + 5), 0xD1, 0x01,
                          static_cast<uint8_t>(len + 1), 0x55, 0x03};
    Check(std::equal(header.begin(), header.end(), data.begin()));
    Check(std::string(data.begin() + 9, data.begin() + 9 + len) == url);
    Check(data[9 + len] == 0xFE);
    Check(std::all_of(data.begin() + 10 + len, data.end(), [](uint8_t b) { return b == 0; }));
    const std::array<uint8_t, 6> ndef_key_a = {0xD3, 0xF7, 0xD3, 0xF7, 0xD3, 0xF7};
    Check(std::equal(ndef_key_a.begin(), ndef_key_a.end(), card.classic_blocks[11].begin()));
  }
  card.classic_blocks.clear();
  Check(nfc.mifareclassic_WriteNDEFURI(2, 0x03, "") == 0);
  Check(nfc.mifareclassic_WriteNDEFURI(2, 0x03, alphabet.substr(0, 39).c_str()) == 0);
  Check(nfc.mifareclassic_WriteNDEFURI(0, 0x03, "a") == 0);
  Check(nfc.mifareclassic_WriteNDEFURI(16, 0x03, "a") == 0);
  Check(card.classic_blocks.empty());
}

}  // namespace

int main() {
  TestNdefUri();
  if (tally().failures != 0) {
    std::cout << tally().failures << " of " << tally().checks << " check(s) failed\n";
    return 1;
  }
  std::cout << "all " << tally().checks << " NDEF checks passed\n";
  return 0;
}
