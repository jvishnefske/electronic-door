// See pn532_sim.h.
#include "pn532_sim.h"

#include "fake_arduino.h"

#include <algorithm>
#include <cstddef>

namespace fake_arduino {

namespace {

constexpr uint8_t kDataWrite = 0x01;
constexpr uint8_t kStatusRead = 0x02;
constexpr uint8_t kDataRead = 0x03;
constexpr uint8_t kHostToPn532 = 0xD4;
constexpr uint8_t kPn532ToHost = 0xD5;

}  // namespace

pn532_sim::pn532_sim(uint8_t chip_select_pin) : cs_pin_(chip_select_pin) {
    board().spi_device = [this](uint8_t out) { return on_transfer(out); };
    board().on_digital_write = [this](uint8_t pin, uint8_t level) { on_chip_select(pin, level); };
}

pn532_sim::~pn532_sim() {
    board().spi_device = nullptr;
    board().on_digital_write = nullptr;
}

std::vector<uint8_t> pn532_sim::frame(const std::vector<uint8_t>& data) {
    // PREAMBLE, START CODE, LEN, LCS, TFI, data, DCS, POSTAMBLE
    auto length = static_cast<uint8_t>(data.size() + 1);
    std::vector<uint8_t> out = {0x00, 0x00, 0xFF, length, static_cast<uint8_t>(0x100 - length), kPn532ToHost};
    uint8_t sum = kPn532ToHost;
    for (uint8_t b : data) {
        out.push_back(b);
        sum = static_cast<uint8_t>(sum + b);
    }
    out.push_back(static_cast<uint8_t>(0x100 - sum));
    out.push_back(0x00);
    return out;
}

void pn532_sim::on_chip_select(uint8_t pin, uint8_t level) {
    if (pin != cs_pin_) {
        return;
    }
    if (level == 0) {
        selected_ = true;
        operation_ = -1;
        written_.clear();
        return;
    }
    if (!selected_) {
        return;
    }
    selected_ = false;
    if (operation_ == kDataWrite && !alive && revive_after_writes > 0) {
        revive_after_writes--;
        alive = revive_after_writes == 0;
    }
    if (operation_ == kDataWrite && alive) {
        // 00 00 FF LEN LCS D4 cmd params... DCS 00
        if (written_.size() >= 8 && written_[5] == kHostToPn532) {
            std::vector<uint8_t> data(written_.begin() + 6, written_.end() - 2);
            out_ = {0x00, 0x00, 0xFF, 0x00, 0xFF, 0x00};  // ACK
            if (corrupt_ack) {
                out_[4] = 0x00;
                corrupt_ack = false;
            }
            ack_pending_ = true;
            ready_ = true;
            run_command(data);
        }
    } else if (operation_ == kDataRead) {
        if (ack_pending_) {
            ack_pending_ = false;
            out_ = response_;
            ready_ = !response_.empty();
        } else {
            out_.clear();
            ready_ = false;
        }
    }
}

uint8_t pn532_sim::on_transfer(uint8_t out) {
    if (!selected_) {
        return 0;
    }
    if (operation_ < 0) {
        operation_ = out;
        return 0;
    }
    switch (operation_) {
    case kDataWrite:
        written_.push_back(out);
        return 0;
    case kStatusRead:
        return (alive && ready_) ? 0x01 : 0x00;
    case kDataRead: {
        if (out_.empty()) {
            return 0;
        }
        uint8_t b = out_.front();
        out_.erase(out_.begin());
        return b;
    }
    default:
        return 0;
    }
}

void pn532_sim::run_command(const std::vector<uint8_t>& data) {
    if (data.empty()) {
        response_.clear();
        return;
    }
    uint8_t command = data[0];
    commands.push_back(command);
    std::vector reply = {static_cast<uint8_t>(command + 1)};
    switch (command) {
    case 0x02:  // GetFirmwareVersion: IC, Ver, Rev, Support
        reply.insert(reply.end(), {0x32, 0x01, 0x06, 0x07});
        break;
    case 0x14:  // SAMConfiguration
    case 0x32:  // RFConfiguration
        break;
    case 0x4A:  // InListPassiveTarget: NbTg, Tg, SENS_RES, SEL_RES, NFCIDLength, NFCID
        if (card_uid.empty()) {
            reply.push_back(0x00);
        } else {
            reply.insert(reply.end(), {0x01, 0x01, 0x00, 0x04, 0x08, static_cast<uint8_t>(card_uid.size())});
            reply.insert(reply.end(), card_uid.begin(), card_uid.end());
        }
        break;
    case 0x40:  // InDataExchange: Tg, then the card command; only MIFARE Classic WRITE (0xA0) here
        if (data.size() != 20 || data[1] != 0x01 || data[2] != 0xA0) {
            response_.clear();
            return;
        }
        std::copy(data.begin() + 4, data.end(), classic_blocks[data[3]].begin());
        reply.push_back(0x00);  // Status: no error
        break;
    default:
        response_.clear();
        return;
    }
    response_ = frame(reply);
    if (corrupt_response) {
        uint8_t& checksum = response_[response_.size() - 2];
        checksum = std::to_integer<uint8_t>(~std::byte{checksum});
        corrupt_response = false;
    }
}

}  // namespace fake_arduino
