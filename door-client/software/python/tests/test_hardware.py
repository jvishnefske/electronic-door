"""MFRC522.py, rpi.py and door-lock.py, with the SPI bus, GPIO and the door's processes replaced.

The SPI stand-in is a small register model of the NXP MFRC522 (datasheet sections 8.1.2 and 10)
with one MIFARE Classic card in its field, written independently of MFRC522.py.
"""

import os
import runpy
import signal
import sys
import types

import pytest

from conftest import PYTHON_DIR

COMMAND_REG, COMM_IRQ_REG, DIV_IRQ_REG, ERROR_REG, STATUS2_REG = 0x01, 0x04, 0x05, 0x06, 0x08
FIFO_DATA_REG, FIFO_LEVEL_REG, CONTROL_REG, BIT_FRAMING_REG = 0x09, 0x0A, 0x0C, 0x0D
CRC_RESULT_H, CRC_RESULT_L, TX_CONTROL_REG = 0x21, 0x22, 0x14
CALC_CRC, TRANSCEIVE, AUTHENT, SOFT_RESET = 0x03, 0x0C, 0x0E, 0x0F
UID = [0x04, 0x11, 0x22, 0x33]
KEY = [0xFF] * 6
NFC_READ = "/home/pi/code/makeictelectronicdoor/nfc-read"


def crc_a(data):
    """ISO/IEC 14443-3 CRC_A, low byte first."""
    crc = 0x6363
    for byte in data:
        byte ^= crc & 0xFF
        byte = (byte ^ (byte << 4)) & 0xFF
        crc = ((crc >> 8) ^ (byte << 8) ^ (byte << 3) ^ (byte >> 4)) & 0xFFFF
    return [crc & 0xFF, crc >> 8]


class ClassicCard:
    """A MIFARE Classic card: REQA, ANTICOLLISION, SELECT, READ and the two-step WRITE."""

    def __init__(self):
        self.blocks = {}
        self.pending_write = None
        self.nak_writes = False

    def respond(self, frame, last_bits):
        """(data, valid bits in the last byte, ErrorReg) or None for no answer."""
        if frame == [0x26] and last_bits == 7:
            return ([0x04, 0x00], 0, 0)
        if frame == [0x93, 0x20]:
            return (UID + [UID[0] ^ UID[1] ^ UID[2] ^ UID[3]], 0, 0)
        if len(frame) == 9 and frame[:2] == [0x93, 0x70] and frame[7:] == crc_a(frame[:7]):
            return ([0x08] + crc_a([0x08]), 0, 0)
        if len(frame) == 4 and frame[0] == 0x30 and frame[2:] == crc_a(frame[:2]):
            data = self.blocks.get(frame[1], [0] * 16)
            return (data + crc_a(data), 0, 0)
        if len(frame) == 4 and frame[0] == 0xA0:
            self.pending_write = frame[1]
            return ([0x04 if self.nak_writes else 0x0A], 4, 0)
        if len(frame) == 18 and self.pending_write is not None:
            self.blocks[self.pending_write] = frame[:16]
            self.pending_write = None
            return ([0x0A], 4, 0)
        return None


class Mfrc522Chip(types.ModuleType):
    """The SPI-Py module MFRC522.py imports as `spi`, wired to a model of the reader chip."""

    def __init__(self):
        super().__init__("spi")
        self.regs = [0] * 64
        self.fifo = []
        self.card = ClassicCard()
        self.opened = None
        self.frames = []
        self.irq_dead = False
        self.auth_key = KEY

    def openSPI(self, device, speed):
        self.opened = (device, speed)

    def transfer(self, data):
        address_byte, value = data
        address = (address_byte >> 1) & 0x3F
        if address_byte & 0x80:
            return (0, self._read(address))
        self._write(address, value)
        return (0, 0)

    def _read(self, address):
        if address == FIFO_DATA_REG:
            return self.fifo.pop(0) if self.fifo else 0
        if address == FIFO_LEVEL_REG:
            return len(self.fifo)
        if address == COMM_IRQ_REG and self.irq_dead:
            return 0
        return self.regs[address]

    def _write(self, address, value):
        if address in (COMM_IRQ_REG, DIV_IRQ_REG):
            # Set1/Set2 (bit 7): 1 sets the marked bits, 0 clears them.
            if value & 0x80:
                self.regs[address] |= value & 0x7F
            else:
                self.regs[address] &= ~value & 0xFF
        elif address == FIFO_LEVEL_REG:
            if value & 0x80:
                self.fifo = []
        elif address == FIFO_DATA_REG:
            self.fifo.append(value)
        elif address == COMMAND_REG:
            self.regs[COMMAND_REG] = value
            self._command(value & 0x0F)
        elif address == BIT_FRAMING_REG:
            self.regs[BIT_FRAMING_REG] = value & 0x7F
            if value & 0x80 and self.regs[COMMAND_REG] == TRANSCEIVE:
                self._transceive()
        else:
            self.regs[address] = value

    def _command(self, command):
        if command == SOFT_RESET:
            self.regs = [0] * 64
            self.fifo = []
        elif command == CALC_CRC:
            self.regs[CRC_RESULT_L], self.regs[CRC_RESULT_H] = crc_a(self.fifo)
            self.fifo = []
            self.regs[DIV_IRQ_REG] |= 0x04
        elif command == AUTHENT:
            data, self.fifo = self.fifo, []
            if len(data) == 12 and data[2:8] == self.auth_key and data[8:12] == UID:
                self.regs[STATUS2_REG] |= 0x08
                self.regs[ERROR_REG] = 0
                self.regs[COMM_IRQ_REG] |= 0x10
            else:
                self.regs[ERROR_REG] = 0x01  # ProtocolErr
                self.regs[COMM_IRQ_REG] |= 0x01

    def _transceive(self):
        frame, self.fifo = self.fifo, []
        self.frames.append(frame)
        reply = self.card.respond(frame, self.regs[BIT_FRAMING_REG] & 0x07) if self.card else None
        if reply is None:
            self.regs[COMM_IRQ_REG] |= 0x01  # timer: nothing received
            self.regs[ERROR_REG] = 0
            return
        self.fifo, last_bits, self.regs[ERROR_REG] = list(reply[0]), reply[1], reply[2]
        self.regs[CONTROL_REG] = (self.regs[CONTROL_REG] & 0xF8) | last_bits
        self.regs[COMM_IRQ_REG] |= 0x30


@pytest.fixture
def chip(tools, monkeypatch):
    spi = Mfrc522Chip()
    monkeypatch.setitem(sys.modules, "spi", spi)
    return spi


@pytest.fixture
def reader(tools, chip):
    return tools.load("MFRC522").MFRC522()


# ---- MFRC522.py ----

def test_init_sets_up_the_chip(tools, chip, reader):
    assert chip.opened == ("/dev/spidev0.0", 1000000)
    assert tools.gpio.mode == "BOARD"
    assert tools.gpio.outputs[22] == 1
    assert chip.regs[0x2A] == 0x8D  # timer
    assert chip.regs[0x2B] == 0x3E
    assert chip.regs[TX_CONTROL_REG] & 0x03 == 0x03  # antenna on
    reader.AntennaOff()
    assert chip.regs[TX_CONTROL_REG] & 0x03 == 0


def test_request_anticollision_and_select(chip, reader, capsys):
    status, bits = reader.MFRC522_Request(reader.PICC_REQIDL)
    assert status == reader.MI_OK
    assert bits == 16
    status, uid = reader.MFRC522_Anticoll()
    assert status == reader.MI_OK
    assert uid[:4] == UID
    assert reader.MFRC522_SelectTag(uid) == 0x08
    assert "Size: 8" in capsys.readouterr().out
    assert chip.frames[-1][:2] == [0x93, 0x70]


def test_no_card_and_bad_answers(chip, reader):
    chip.card = None
    status, _ = reader.MFRC522_Request(reader.PICC_REQIDL)
    assert status == reader.MI_ERR
    status, _ = reader.MFRC522_Anticoll()
    assert status == reader.MI_NOTAGERR  # the timer ran out
    assert reader.MFRC522_SelectTag(UID + [0]) == 0
    chip.card = types.SimpleNamespace(respond=lambda _frame, _bits: ([1, 2, 3, 4, 0xFF], 0, 0))
    assert reader.MFRC522_Anticoll()[0] == reader.MI_ERR  # BCC does not match
    chip.card.respond = lambda _frame, _bits: ([1, 2, 3], 0, 0)
    assert reader.MFRC522_Anticoll()[0] == reader.MI_ERR  # too short
    chip.card.respond = lambda _frame, _bits: ([1], 0, 0x02)  # ParityErr
    assert reader.MFRC522_ToCard(reader.PCD_TRANSCEIVE, [0x30, 0])[0] == reader.MI_ERR
    chip.irq_dead = True
    assert reader.MFRC522_ToCard(reader.PCD_TRANSCEIVE, [0x30, 0])[0] == reader.MI_ERR


def test_received_length_counts_partial_bytes(chip, reader):
    chip.card = types.SimpleNamespace(respond=lambda _frame, _bits: ([0x0A], 4, 0))
    status, data, length = reader.MFRC522_ToCard(reader.PCD_TRANSCEIVE, [0xA0, 4])
    assert (status, data, length) == (reader.MI_OK, [0x0A], 4)
    # A command that ends on no interrupt at all runs out of polls.
    assert reader.MFRC522_ToCard(reader.PCD_IDLE, [])[0] == reader.MI_ERR


def test_authenticate_read_and_write(chip, reader, capsys):
    data = list(range(16))
    assert reader.MFRC522_Auth(reader.PICC_AUTHENT1A, 8, KEY, UID) == reader.MI_OK
    reader.MFRC522_Write(8, data)
    assert chip.card.blocks[8] == data
    reader.MFRC522_Read(8)
    out = capsys.readouterr().out
    assert "4 backdata &0x0F == 0x0A 10" in out
    assert "Data written" in out
    assert "Sector 8 " + str(data) in out
    reader.MFRC522_StopCrypto1()
    assert chip.regs[STATUS2_REG] & 0x08 == 0


def test_authentication_and_write_failures(chip, reader, capsys):
    chip.auth_key = [0] * 6
    assert reader.MFRC522_Auth(reader.PICC_AUTHENT1A, 8, KEY, UID) == reader.MI_ERR
    out = capsys.readouterr().out
    assert "AUTH ERROR!!" in out
    assert "AUTH ERROR(status2reg & 0x08) != 0" in out
    chip.card.nak_writes = True
    reader.MFRC522_Write(8, [0] * 16)
    assert "Data written" not in capsys.readouterr().out
    chip.card = None
    reader.MFRC522_Read(8)
    assert "Error while reading!" in capsys.readouterr().out


def test_second_write_step_refused(chip, reader, capsys):
    card = chip.card
    steps = []

    def respond(frame, _bits):
        steps.append(frame)
        return ([0x0A], 4, 0) if len(steps) == 1 else ([0x04], 4, 0)

    card.respond = respond
    reader.MFRC522_Write(8, [1] * 16)
    assert "Error while writing" in capsys.readouterr().out


def test_dump_classic_1k(chip, reader, capsys):
    chip.card.blocks[0] = [9] * 16
    reader.MFRC522_DumpClassic1K(KEY, UID)
    out = capsys.readouterr().out
    assert out.count("Sector ") == 64
    assert "Sector 0 " + str([9] * 16) in out
    chip.auth_key = [1] * 6
    reader.MFRC522_DumpClassic1K(KEY, UID)
    assert capsys.readouterr().out.count("Authentication error") == 64


# ---- rpi.py ----

def load_rpi(tools, pn532=True):
    tools.result_for("/usr/bin/nfc-list", stderr="" if pn532 else "nfc-list: Timeout")
    return tools.load("rpi")


def test_rpi_sets_up_pins_and_finds_the_pn532(tools, chip):
    rpi = load_rpi(tools)
    control = rpi.interfaceControl
    assert control.PN532
    assert tools.wiringpi.setup_calls == 1
    assert tools.wiringpi.modes[12] == 2  # PWM buzzer
    assert tools.wiringpi.modes[19] == 0
    assert tools.wiringpi.modes[7] == 1
    assert tools.gpio.pins == {9: tools.gpio.IN, 10: tools.gpio.IN}
    assert tools.wiringpi.pwm["clock"] == 750


def test_rpi_reads_uids_from_nfc_read(tools, chip):
    control = load_rpi(tools).interfaceControl
    tools.result_for(NFC_READ, stdout="04aabbcc\n")
    assert control.nfcGetUID() == "04aabbcc"
    tools.result_for(NFC_READ, stdout="")
    assert control.nfcGetUID() is None


def test_rpi_falls_back_to_the_mfrc522(tools, chip):
    control = load_rpi(tools, pn532=False).interfaceControl
    assert not control.PN532
    assert control.nfcGetUID() == "04112233"
    chip.card = None
    assert control.nfcGetUID() is None


def test_rpi_outputs(tools, chip, no_sleep):
    control = load_rpi(tools).interfaceControl
    levels = tools.wiringpi.levels
    control.setPowerStatus(True)
    assert levels[13] is False  # LEDs are active low
    assert levels[15] is True
    assert levels[7] is False
    control.setPowerStatus(False)
    assert levels[13] is True
    control.unlockDoor(timeout=3)
    assert no_sleep == [3]
    assert levels[7] is False
    assert tools.wiringpi.pwm[12] == 0
    control.showBadCardRead(blinkCount=2, blinkPeriod=0.1)
    assert no_sleep[1:] == [0.1] * 4
    levels[19], levels[21] = True, False
    assert control.checkDoors() == [True, False]
    control.cleanup()
    assert set(tools.wiringpi.modes.values()) == {0}


# ---- door-lock.py ----

class DoorInterface:
    """rpi.interfaceControl for door-lock.py: scripted door switches and card reads."""

    def __init__(self, steps, pn532=True):
        self.steps = list(steps)
        self.doors = [0, 0]
        self.PN532 = pn532
        self.card = None
        self.events = []

    def checkDoors(self):
        if not self.steps:
            raise KeyboardInterrupt
        self.doors, self.card = self.steps.pop(0)
        return list(self.doors)

    def nfcGetUID(self):
        return self.card

    def setPowerStatus(self, on):
        self.events.append(("power", on))

    def unlockDoor(self):
        self.events.append("unlock")

    def showBadCardRead(self):
        self.events.append("deny")

    def cleanup(self):
        self.events.append("cleanup")


def run_door_lock(tools, monkeypatch, steps, pn532=True):
    interface = DoorInterface(steps, pn532)
    rpi = types.ModuleType("rpi")
    rpi.interfaceControl = interface
    monkeypatch.setitem(sys.modules, "rpi", rpi)
    handlers = {}
    monkeypatch.setattr(signal, "signal", lambda sig, handler: handlers.setdefault(sig, handler))
    monkeypatch.setattr("time.sleep", lambda _seconds: None)
    killed = []
    monkeypatch.setattr(os, "kill", lambda pid, sig: killed.append((pid, sig)))
    tools.result_for("/bin/pidof", stdout="41 42\n")
    with pytest.raises(SystemExit):
        runpy.run_path(str(PYTHON_DIR / "door-lock.py"), run_name="__main__")
    return interface, handlers, killed


def test_door_lock_grants_denies_and_tracks_doors(tools, monkeypatch):
    tools.backend.add(7, "a@example.org", "Alice", "Smith", rfids=["good"])
    tools.backend.add(8, "b@example.org", "Bob", "Jones", status="inactive", rfids=["lapsed"])
    steps = [
        ([1, 0], None),      # door 1 opens
        ([0, 1], "good"),    # door 1 closes (arm away), door 2 opens, member badge
        ([0, 0], "lapsed"),  # door 2 closes, inactive member
        ([0, 0], "stranger"),
    ]
    interface, handlers, killed = run_door_lock(tools, monkeypatch, steps)
    assert interface.events == [("power", True), "unlock", "deny", "deny", ("power", False), "cleanup"]
    logs = [c[1] for c in tools.backend.calls if c[0] == "log"]
    assert logs == [("unlock", "good", 7), ("deny", "lapsed", 8), ("deny", "stranger")]
    scripts = [c[1][0] for c in tools.commands if c[0] == "run" and c[1][0].endswith(".sh")]
    assert scripts == ["/home/pi/code/makeictelectronicdoor/vista/arm-away.sh",
                       "/home/pi/code/makeictelectronicdoor/vista/disarm.sh"]
    assert killed == [(41, signal.SIGTERM), (42, signal.SIGTERM)]  # nfc-poll stopped
    assert signal.SIGTERM in handlers


def test_door_lock_sigterm_cleans_up(tools, monkeypatch):
    interface, handlers, killed = run_door_lock(tools, monkeypatch, [], pn532=False)
    assert killed == []  # no nfc-poll to stop without a PN532
    with pytest.raises(SystemExit):
        handlers[signal.SIGTERM](signal.SIGTERM, None)
    assert interface.events.count("cleanup") == 2
