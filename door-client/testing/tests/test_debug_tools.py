"""The bench tools in door-client/testing: door_control (RS485 framing), debug_cli, CRC16, cli_helper
and the PyCRC example, with the serial port and GPIO replaced."""

import importlib
import runpy
import sys
import types
from pathlib import Path

import pytest

TESTING_DIR = Path(__file__).resolve().parents[1]
LOCAL_MODULES = ["cli_helper", "door_control", "debug_cli", "CRC16"]


class FakeSerial:
    """serial.Serial: records what is written, reads from a queue of bytes."""

    opened = []

    def __init__(self, port, baud):
        FakeSerial.opened.append((port, baud))
        self.port = port
        self.written = []
        self.incoming = []

    def write(self, data):
        self.written.append(bytes(data))

    def read(self):
        if not self.incoming:
            raise KeyboardInterrupt  # nothing more will arrive: stop the caller's loop
        return bytes([self.incoming.pop(0)])


@pytest.fixture
def bench(monkeypatch, tmp_path):
    monkeypatch.syspath_prepend(str(TESTING_DIR))
    for name in LOCAL_MODULES:
        monkeypatch.delitem(sys.modules, name, raising=False)
    monkeypatch.setattr(FakeSerial, "opened", [])
    serial = types.ModuleType("serial")
    serial.Serial = FakeSerial
    gpio = types.ModuleType("RPi.GPIO")
    gpio.BCM, gpio.OUT, gpio.LOW, gpio.HIGH = "BCM", 0, 0, 1
    gpio.levels = []
    gpio.setmode = lambda _mode: None
    gpio.setup = lambda _pin, _direction: None
    gpio.output = lambda pin, level: gpio.levels.append((pin, level))
    package = types.ModuleType("RPi")
    package.GPIO = gpio
    monkeypatch.setitem(sys.modules, "serial", serial)
    monkeypatch.setitem(sys.modules, "RPi", package)
    monkeypatch.setitem(sys.modules, "RPi.GPIO", gpio)
    monkeypatch.setattr("time.sleep", lambda _seconds: None)
    bench = types.SimpleNamespace(gpio=gpio, history=tmp_path / "history")
    bench.history.write_text("")
    return bench


def modbus_crc(data):
    crc = 0xFFFF
    for byte in data:
        crc ^= byte
        for _ in range(8):
            crc = (crc >> 1) ^ 0xA001 if crc & 1 else crc >> 1
    return crc


# ---- door_control ----

def test_send_packet_frames_and_escapes(bench):
    door_control = importlib.import_module("door_control")
    control = door_control.DoorControl()
    assert FakeSerial.opened == [("/dev/ttyAMA0", 9600)]
    assert control.send_packet(function=0x05, payload=[0x01, 0x7E, 0x7D]) == 0
    assert control.ser.written[-1] == bytes([0x7E, 0x10, 0x00, 0x01, 0x05, 3, 0x01, 0x7D, 0x7E, 0x7D, 0x7D,
                                             0xFF, 0xFF, 0x7E])
    # The RS485 driver is enabled for the write and released afterwards.
    assert bench.gpio.levels[-2:] == [(18, 0), (18, 1)]
    control.set_address(0x22)
    control.get_update()
    assert control.ser.written[-1][3:5] == bytes([0x22, 0x0A])
    control.set_port("/dev/ttyUSB1")
    assert FakeSerial.opened[-1] == ("/dev/ttyUSB1", 9600)
    control.ser = None  # no port: nothing to write to
    assert control.send_packet(function=1) == 1


def test_receive_packet_unescapes(bench, capsys):
    door_control = importlib.import_module("door_control")
    control = door_control.DoorControl()
    control.ser.incoming = [0x7E, 0x01, 0x7D, 0x7E, 0x02, 0x7E]
    packet = []
    results = [control.receive_packet(packet) for _ in range(6)]
    assert results == [False, False, False, False, False, True]  # an empty frame start is not a packet
    assert packet == [0x01, 0x7E, 0x02]
    assert "received: 126" in capsys.readouterr().out
    control.ser = None
    assert control.receive_packet([]) is door_control.NO_PORT


def test_crc_checks_and_display(bench, capsys):
    door_control = importlib.import_module("door_control")
    control = door_control.DoorControl()
    body = [0x10, 0x01, 0x00, 0x0A, 0x55]
    crc = modbus_crc(body)
    assert control.compute_CRC(body, len(body)) == crc
    good = body + [crc >> 8, crc & 0xFF]
    assert control.check_CRC(good)
    assert not control.check_CRC(body + [0, 0])
    assert not control.check_CRC([1, 2])
    control.display_packet(good)
    out = capsys.readouterr().out
    assert "transaction ID: 0x10" in out
    assert "function: 10" in out
    assert "ERROR" not in out
    control.display_packet(body + [0, 0])
    assert "ERROR: CRC incorrect" in capsys.readouterr().out
    control.display_packet([1, 2, 3])
    assert "ERROR: Packet too short" in capsys.readouterr().out
    # CRC16() appends the Modbus CRC low byte first.
    assert control.CRC16(b"1234") == b"1234" + bytes([modbus_crc(b"1234") & 0xFF, modbus_crc(b"1234") >> 8])
    control.process_packet([1, 2, 3, 0x05])
    control.process_packet([1, 2, 3, 0x0B])
    assert capsys.readouterr().out.splitlines()[-2:] == ["5", "[1, 2, 3, 11]"]


def test_door_control_main(bench, capsys):
    runpy.run_path(str(TESTING_DIR / "door_control.py"), run_name="__main__")
    assert capsys.readouterr().out.startswith("b'1234")


# ---- CRC16 ----

def test_crc16_table_and_modbus(bench, capsys):
    crc16 = importlib.import_module("CRC16")
    assert crc16.CRC16(modbus_flag=True).calculate("1234") == modbus_crc(b"1234")
    assert crc16.CRC16().calculate("123456789") == 0xBB3D  # CRC-16/ARC check value
    assert crc16.CRC16().calculate("") == 0
    assert crc16.CRC16().calculate(b"bytes") is None
    assert "Please provide a string" in capsys.readouterr().out


# ---- cli_helper (bench copy) ----

def test_bench_cli_helper(bench, monkeypatch, capsys):
    cli_helper = importlib.import_module("cli_helper")
    monkeypatch.setattr(cli_helper, "historyFile", str(bench.history))
    answers = ["Maybe", "Y"]
    monkeypatch.setattr("builtins.input", lambda _prompt="": answers.pop(0))
    assert cli_helper.getInput("Go?", options=["y", "n"]) == "y"
    cli_helper.putMessage("hello", level=cli_helper.severity.OK)
    out = capsys.readouterr().out
    assert "Invalid option!" in out
    assert cli_helper.colors.OK + "hello" in out


# ---- debug_cli ----

@pytest.fixture
def debug(bench, monkeypatch):
    module = importlib.import_module("debug_cli")
    monkeypatch.setattr(module, "historyFile", str(bench.history))
    return module


def test_debug_cli_commands_send_frames(debug, capsys):
    cli = debug.DebugCLI()
    ser = debug.control.ser
    assert cli.emptyline() is False
    cli.onecmd("unlock 5")
    assert ser.written[-1][4:7] == bytes([0x01, 1, 5])
    cli.onecmd("unlock")
    assert ser.written[-1][6] == 0
    cli.onecmd("lock")
    assert ser.written[-1][4] == 0x02
    cli.onecmd("light 2 red 500 3000")
    assert list(ser.written[-1][5:14]) == [8, 2, 0x40, 0, 0, 0x01, 0xF4, 0x0B, 0xB8]
    for colour, rgb in [("green", [0, 0x40, 0]), ("blue", [0, 0, 0x40]), ("pink", [0xFF, 0xFF, 0xFF])]:
        cli.onecmd("light 1 " + colour + " 1 1")
        assert list(ser.written[-1][7:10]) == rgb
    cli.onecmd("light 1 red")
    assert "Usage: light MODE COLOR PERIOD DURATION" in capsys.readouterr().out
    cli.onecmd("port USB1")
    assert FakeSerial.opened[-1] == ("/dev/ttyUSB1", 9600)


def test_debug_cli_play_waits_for_ack(debug, monkeypatch, capsys):
    cli = debug.DebugCLI()
    ser = debug.control.ser
    ser.incoming = [0x7E, 1, 2, 3, 0x01, 0x7E, 0x7E, 1, 2, 3, 0xAA, 0x7E]  # a reply, then the ACK
    cli.onecmd("play scale")
    tones, durations = debug.TUNES["scale"]
    assert list(ser.written[-1][6:6 + 16]) == tones + durations
    assert ser.incoming == []
    ser.incoming = [0x7E, 1, 2, 3, 0xAB, 0x7E]
    cli.onecmd("play fanfare")
    assert "ERROR: Packet NAKed" in capsys.readouterr().out
    cli.onecmd("play nope")
    assert "Unknown tune: nope" in capsys.readouterr().out
    monkeypatch.setattr(debug.control, "ser", None)
    cli.onecmd("play scale")
    assert "Serial Port not set!" in capsys.readouterr().out


def test_debug_cli_lost_port_while_waiting(debug, monkeypatch, capsys):
    cli = debug.DebugCLI()
    sent = []

    def send_packet(**kwargs):
        sent.append(kwargs)
        monkeypatch.setattr(debug.control, "ser", None)  # the port goes away after the write
        return 0

    monkeypatch.setattr(debug.control, "send_packet", send_packet)
    cli.onecmd("play birthday")
    assert sent[0]["function"] == 0x05
    assert "Serial Port not set!" in capsys.readouterr().out


def test_debug_cli_display_until_ctrl_c(debug, capsys):
    cli = debug.DebugCLI()
    debug.control.ser.incoming = [0x7E, 1, 2, 3, 4, 0x7E]
    cli.onecmd("display")  # one update, then the read loop is interrupted
    out = capsys.readouterr().out
    assert "get update" in out
    assert "[1, 2, 3, 4]" in out


def test_debug_cli_completion(debug):
    cli = debug.DebugCLI()
    assert cli.complete_port("", "port ", 5, 5) == ["USB0", "USB1"]
    assert cli.complete_port("USB1", "port USB1", 5, 9) == ["USB1"]
    assert cli.complete_play("", "play ", 5, 5) == ["scale", "fanfare", "birthday"]
    assert cli.complete_play("fa", "play fa", 5, 7) == ["fanfare"]
    assert cli.complete_light("co", "light co", 6, 8) == []
    assert cli.complete_light("", "light", 5, 5) == ["mode ", "color ", "period ", "duration "]
    assert cli.complete_light("", "light color", 11, 11) == ["red ", "green ", "blue "]
    assert cli.complete_light("gr", "light color gr", 12, 14) == ["green "]
    assert cli.complete_light("", "light mode 1 ", 13, 13) == []


def test_debug_cli_exit_and_ctrl_c(debug, monkeypatch, capsys):
    calls = []
    monkeypatch.setattr(debug.subprocess, "call", lambda args: calls.append(args))
    cli = debug.DebugCLI()

    def interrupted(_args):
        raise KeyboardInterrupt

    monkeypatch.setattr(cli, "do_lock", interrupted)
    cli.onecmd("lock")
    assert calls == [["/bin/stty", "echo"]]
    cli.onecmd("help exit")
    assert "close DEBUG_CMD" in capsys.readouterr().out
    with pytest.raises(SystemExit):
        cli.onecmd("exit")
    monkeypatch.setattr(debug.Cmd, "cmdloop", lambda self, intro=None: interrupted(None))
    with pytest.raises(SystemExit):
        cli.cmdloop()
    assert "Caught Ctrl+C, exiting" in capsys.readouterr().out


def test_debug_cli_creates_a_missing_history_file(bench, monkeypatch):
    debug = importlib.import_module("debug_cli")
    missing = bench.history.parent / "new-history"
    monkeypatch.setattr(debug, "historyFile", str(missing))
    debug.DebugCLI()
    assert missing.exists()


# ---- PyCRC example ----

def test_pycrc_example_prints_every_crc(monkeypatch, capsys):
    monkeypatch.syspath_prepend(str(TESTING_DIR / "PyCRC"))
    monkeypatch.setattr("builtins.input", lambda _prompt="": "123456789")
    runpy.run_path(str(TESTING_DIR / "PyCRC" / "pyCRC.py"), run_name="__main__")
    out = capsys.readouterr().out
    assert "The results for 123456789 are" in out
    assert "CRC-CCITT(XModem)       31C3" in out
    assert "CRC-16 (Modbus)         4B37" in out
    assert "CRC-32              CBF43926" in out
