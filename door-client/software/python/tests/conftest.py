"""Stand-ins for the door client's database, hardware and terminal, shared by the tests of its tools.

The tools import ``backend`` (a MySQL connection made at import time), RPi.GPIO, wiringpi2 and the
SPI-Py ``spi`` module, and prompt through cli_helper.getInput. The ``tools`` fixture puts scripted
versions of all of them in place and imports each tool fresh, so every test starts from a clean state.
"""

import builtins
import importlib
import logging.config
import subprocess
import sys
import types
from pathlib import Path

import pytest

PYTHON_DIR = Path(__file__).resolve().parents[1]

# Modules of the door client that a test imports fresh.
TOOL_MODULES = [
    "cli_helper", "get_user", "edit_user", "enroll", "unenroll", "rm_user", "show_user", "show_logs",
    "override", "database_cli", "rpi", "MFRC522",
]


class IntegrityError(Exception):
    """MySQLdb.IntegrityError: a key that is already assigned."""


class FakeBackend:
    """The parts of backend.backend the tools call, over an in-memory user table."""

    def __init__(self):
        self.users = {}
        self.calls = []
        self.next_user_id = 100
        self.add_user_fails = False
        self.enroll_error = None
        self.logs = (0, [])

    def add(self, user_id, email, first, last, status="active", tags=(), rfids=()):
        self.users[user_id] = {
            "userID": user_id, "email": email, "firstName": first, "lastName": last,
            "status": status, "tags": list(tags), "rfids": list(rfids),
        }
        return self.users[user_id]

    def getValidTags(self):
        return ["admin", "member", "shop"]

    def getValidStatuses(self):
        return ["active", "inactive"]

    def getUserByUserID(self, user_id):
        return self.users.get(int(user_id))

    def getUserByEmail(self, email):
        return next((u for u in self.users.values() if u["email"] == email), None)

    def getUserByKeyID(self, nfc_id):
        return next((u for u in self.users.values() if nfc_id in u["rfids"]), None)

    def getAllUsers(self):
        return list(self.users.values())

    def getLogs(self, filters):
        self.calls.append(("getLogs", filters))
        return self.logs

    def addUser(self, email, first, last, password, tags):
        self.calls.append(("addUser", email, first, last, password, tags))
        if self.add_user_fails:
            return None
        self.next_user_id += 1
        self.add(self.next_user_id, email, first, last, tags=tags or [])
        return self.next_user_id

    def updateUser(self, user_id, **fields):
        self.calls.append(("updateUser", user_id, fields))

    def enroll(self, nfc_id, user_id, steal):
        self.calls.append(("enroll", nfc_id, user_id, steal))
        if self.enroll_error:
            raise self.enroll_error

    def unenroll(self, user_id, nfc_id):
        self.calls.append(("unenroll", user_id, nfc_id))

    def rmUser(self, user_id):
        self.calls.append(("rmUser", user_id))

    def log(self, *args, **kwargs):
        self.calls.append(("log", args, kwargs))


class ScriptedInput:
    """cli_helper.getInput with answers from a list; records each prompt and its options."""

    def __init__(self):
        self.answers = []
        self.prompts = []

    def __call__(self, prompt, default=None, options=None, password=False):
        self.prompts.append((prompt, default, options, password))
        if not self.answers:
            raise AssertionError("unexpected prompt: " + prompt)
        answer = self.answers.pop(0)
        if isinstance(answer, BaseException):
            raise answer
        return answer


class FakeWiringPi(types.ModuleType):
    """wiringpi2: pin modes, levels and the PWM buzzer."""

    def __init__(self):
        super().__init__("wiringpi2")
        self.modes = {}
        self.levels = {}
        self.pwm = {}
        self.setup_calls = 0

    def wiringPiSetupPhys(self):
        self.setup_calls += 1

    def pinMode(self, pin, mode):
        self.modes[pin] = mode

    def digitalWrite(self, pin, value):
        self.levels[pin] = bool(value)

    def digitalRead(self, pin):
        return self.levels.get(pin, False)

    def pwmSetMode(self, mode):
        self.pwm["mode"] = mode

    def pwmSetClock(self, divisor):
        self.pwm["clock"] = divisor

    def pwmWrite(self, pin, value):
        self.pwm[pin] = value


def fake_gpio_module():
    gpio = types.ModuleType("RPi.GPIO")
    gpio.BCM, gpio.BOARD, gpio.IN, gpio.OUT, gpio.LOW, gpio.HIGH = "BCM", "BOARD", 1, 0, 0, 1
    gpio.mode = None
    gpio.pins = {}
    gpio.outputs = {}

    def setmode(mode):
        gpio.mode = mode

    def setup(pin, direction):
        gpio.pins[pin] = direction

    def output(pin, value):
        gpio.outputs[pin] = value

    gpio.setmode, gpio.setup, gpio.output = setmode, setup, output
    package = types.ModuleType("RPi")
    package.GPIO = gpio
    return package, gpio


class Tools:
    """Access to the fakes, and fresh imports of the door client's tools."""

    def __init__(self, monkeypatch):
        self.monkeypatch = monkeypatch
        self.backend = FakeBackend()
        self.input = ScriptedInput()
        self.wiringpi = FakeWiringPi()
        self.rpi_package, self.gpio = fake_gpio_module()
        self.commands = []
        self.command_options = []
        self.command_results = {}
        self.logging_configs = []

    def install(self):
        mp = self.monkeypatch
        mp.syspath_prepend(str(PYTHON_DIR))
        for name in TOOL_MODULES:
            mp.delitem(sys.modules, name, raising=False)
        backend_module = types.ModuleType("backend")
        backend_module.backend = self.backend
        mysqldb = types.ModuleType("MySQLdb")
        mysqldb.IntegrityError = IntegrityError
        mp.setitem(sys.modules, "backend", backend_module)
        mp.setitem(sys.modules, "MySQLdb", mysqldb)
        mp.setitem(sys.modules, "wiringpi2", self.wiringpi)
        mp.setitem(sys.modules, "RPi", self.rpi_package)
        mp.setitem(sys.modules, "RPi.GPIO", self.gpio)
        # config.yml names log files on the Pi; record the configuration instead of opening them.
        mp.setattr(logging.config, "dictConfig", self.logging_configs.append)
        mp.setattr(subprocess, "run", self._run)
        mp.setattr(subprocess, "call", self._call)
        mp.setattr(subprocess, "Popen", self._popen)
        cli_helper = importlib.import_module("cli_helper")
        mp.setattr(cli_helper, "getInput", self.input)
        return self

    def load(self, name):
        return importlib.import_module(name)

    def answer(self, *answers):
        self.input.answers.extend(answers)

    def result_for(self, program, stdout="", stderr="", returncode=0):
        self.command_results[program] = subprocess.CompletedProcess([program], returncode, stdout, stderr)

    def _run(self, args, **kwargs):
        self.commands.append(("run", list(args)))
        self.command_options.append(kwargs)
        return self.command_results.get(args[0], subprocess.CompletedProcess(args, 0, "", ""))

    def _call(self, args, **kwargs):
        self.commands.append(("call", list(args)))
        self.command_options.append(kwargs)
        return 0

    def _popen(self, args, **kwargs):
        self.commands.append(("popen", list(args)))
        self.command_options.append(kwargs)
        return types.SimpleNamespace(pid=1234)


@pytest.fixture
def tools(monkeypatch):
    return Tools(monkeypatch).install()


@pytest.fixture
def no_sleep(monkeypatch):
    slept = []
    import time
    monkeypatch.setattr(time, "sleep", slept.append)
    return slept


@pytest.fixture
def terminal(monkeypatch):
    """Answers that input() returns, in order."""
    answers = []
    monkeypatch.setattr(builtins, "input", lambda _prompt="": answers.pop(0))
    return answers
