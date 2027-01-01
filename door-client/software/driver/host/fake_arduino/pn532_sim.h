// A model of the NXP PN532 on the fake SPI bus (user manual UM0701-02, sections 6.2 and 7), for
// the door client's reader tests. It answers GetFirmwareVersion, SAMConfiguration, RFConfiguration
// and InListPassiveTarget (106 kbps type A), written from the manual, not from the PN532 library.
#ifndef FAKE_PN532_SIM_H
#define FAKE_PN532_SIM_H

#include <stdint.h>

#include <vector>

namespace fake_arduino {

class pn532_sim {
public:
    explicit pn532_sim(uint8_t chip_select_pin);
    ~pn532_sim();
    pn532_sim(const pn532_sim&) = delete;
    pn532_sim& operator=(const pn532_sim&) = delete;

    bool alive = true;                 // false: never ready, as with no reader on the bus
    int revive_after_writes = 0;       // while dead: come back to life on this many-th command frame
    bool corrupt_ack = false;          // the next ACK frame comes back damaged
    bool corrupt_response = false;     // the next response frame has a bad checksum
    std::vector<uint8_t> card_uid;     // empty: no card in the field
    std::vector<uint8_t> commands;     // every command code received, in order

private:
    uint8_t on_transfer(uint8_t out);
    void on_chip_select(uint8_t pin, uint8_t level);
    void run_command(const std::vector<uint8_t>& data);
    static std::vector<uint8_t> frame(const std::vector<uint8_t>& data);

    uint8_t cs_pin_;
    bool selected_ = false;
    int operation_ = -1;              // first byte after select: 1 write, 2 status, 3 read
    std::vector<uint8_t> written_;
    std::vector<uint8_t> out_;        // bytes a data read returns
    std::vector<uint8_t> response_;   // the response frame, sent after the ACK
    bool ready_ = false;
    bool ack_pending_ = false;
};

}  // namespace fake_arduino

#endif
