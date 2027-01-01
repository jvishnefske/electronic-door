"""The user-management command-line tools (get_user, edit_user, enroll, unenroll, rm_user, show_user,
show_logs, override, database_cli) and cli_helper, against the stand-ins in conftest.py."""

import importlib
import os
import runpy
import sys

import pytest

from conftest import PYTHON_DIR, IntegrityError

ALICE_EMAIL = "alice@example.org"


def add_alice(tools, **extra):
    return tools.backend.add(7, ALICE_EMAIL, "Alice", "Smith", **extra)


def run_main(tools, monkeypatch, script, *args):
    """Runs a tool as `python3 script args`."""
    monkeypatch.setattr(sys, "argv", [script, *args])
    return runpy.run_path(str(PYTHON_DIR / script), run_name="__main__")


# ---- cli_helper ----

@pytest.fixture
def cli_helper(monkeypatch, tmp_path):
    monkeypatch.syspath_prepend(str(PYTHON_DIR))
    monkeypatch.delitem(sys.modules, "cli_helper", raising=False)
    module = importlib.import_module("cli_helper")
    monkeypatch.setattr(module, "historyFile", str(tmp_path / "history"))
    return module


def test_put_message_colours_by_severity(cli_helper, capsys):
    cli_helper.putMessage("plain")
    cli_helper.putMessage("done", level=cli_helper.severity.OK)
    cli_helper.putMessage("careful", "x", level=cli_helper.severity.WARNING)
    cli_helper.putMessage("broken", level=cli_helper.severity.ERROR)
    lines = capsys.readouterr().out.splitlines()
    assert lines[0] == "plain" + " " * 40 + "|" + cli_helper.colors.ENDC
    assert lines[1].startswith(cli_helper.colors.OK + "done")
    assert lines[2].startswith(cli_helper.colors.WARNING + "careful")
    assert lines[2].endswith("|x" + cli_helper.colors.ENDC)
    assert lines[3].startswith(cli_helper.colors.ERROR + "broken")
    assert "!" in lines[3]


def test_get_input_normalises_and_checks_options(cli_helper, terminal, capsys):
    terminal.extend(["  YES ", "maybe", "n", ""])
    assert cli_helper.getInput("Shout") == "yes"
    assert cli_helper.getInput("Continue?", options=["y", "n"]) == "n"  # "maybe" is refused first
    assert "Invalid option!" in capsys.readouterr().out
    assert cli_helper.getInput("Name", default="bob") is None  # empty answer


def test_get_input_reads_passwords_without_echo(cli_helper, monkeypatch):
    prompts = []
    monkeypatch.setattr(cli_helper, "getpass", lambda prompt: prompts.append(prompt) or "S3cret")
    assert cli_helper.getInput("Password", password=True) == "S3cret"  # case is kept
    assert prompts[0].startswith("Password")


def test_get_input_restores_history_on_ctrl_c(cli_helper, monkeypatch):
    def interrupted(_prompt=""):
        raise KeyboardInterrupt

    monkeypatch.setattr("builtins.input", interrupted)
    with pytest.raises(KeyboardInterrupt):
        cli_helper.getInput("Name")


def test_validate_email_and_parse_filters(cli_helper, capsys):
    assert cli_helper.validateEmail("a@b.org")
    assert not cli_helper.validateEmail("nobody")
    assert not cli_helper.validateEmail(None)
    assert cli_helper.parseFilters(["status:active", "tags: admin, shop"]) == {
        "status": "active", "tags": ["admin", "shop"]}
    assert cli_helper.parseFilters(["status"]) is None
    assert cli_helper.parseFilters(["a:b:c"]) is None
    assert capsys.readouterr().out.count("Invalid filter syntax") == 2


# ---- get_user ----

def test_get_user_by_id_email_or_prompt(tools, capsys):
    add_alice(tools)
    get_user = tools.load("get_user")
    assert get_user.getUser(7, confirm=False)["email"] == ALICE_EMAIL
    assert get_user.getUser(ALICE_EMAIL, confirm=False)["userID"] == 7
    tools.answer("7", "y")
    assert get_user.getUser()["userID"] == 7
    tools.answer("not an id", "alice@example.org", "n")
    assert get_user.getUser("not an id") is None  # invalid, re-asked, then not confirmed
    assert get_user.getUser(99, confirm=False) is None
    out = capsys.readouterr().out
    assert "Found user [7] 'Alice Smith'" in out
    assert "Invalid search criteria." in out
    assert "User not found." in out


# ---- edit_user ----

def test_add_user_with_prompts(tools, capsys):
    add_alice(tools)
    edit_user = tools.load("edit_user")
    tools.answer(
        "-", "bad", ALICE_EMAIL, "bob@example.org",  # e-mail: refused three times
        None, "Bob",                                 # first name is required
        "Jones",
        "-", "retired", "active",                    # status
        "admin, wizard", "admin, shop",              # tags
        "pw1", "pw2", "pw3", "pw3",                  # password, mismatched once
    )
    assert edit_user.editUser() == 0
    assert tools.backend.calls[-1] == ("addUser", "bob@example.org", "Bob", "Jones", "pw3", ["admin", "shop"])
    out = capsys.readouterr().out
    assert "Adding new user" in out
    assert "Not a valid e-mail address" in out
    assert "e-mail address is already in use!" in out
    assert "This field is required" in out
    assert "Cannot delete status; edit instead." in out
    assert "Invalid status 'retired'" in out
    assert "Invalid tag 'wizard'" in out
    assert "Passwords do not match" in out
    assert "User [101] added to the database" in out


def test_add_user_failure_is_reported(tools, capsys):
    edit_user = tools.load("edit_user")
    tools.backend.add_user_fails = True
    tools.answer(None, None)  # status and tags left unset, then an empty password
    assert edit_user.editUser(email="carol@example.org", firstName="Carol", lastName="Diaz", password="-") == 1
    assert tools.backend.calls[-1][4] == ""  # "-" removes the password
    out = capsys.readouterr().out
    assert "Password will be removed!" in out
    assert "Failed to add user" in out


def test_edit_existing_user(tools, capsys):
    add_alice(tools, tags=["member"])
    edit_user = tools.load("edit_user")
    tools.answer("-", None, None, None, None, "-", None)  # e-mail twice, names, status, tags, password
    assert edit_user.editUser(userID="7") == 0
    name, user_id, fields = tools.backend.calls[-1]
    assert (name, user_id) == ("updateUser", 7)
    assert fields == {"email": None, "firstName": None, "lastName": None, "status": None,
                      "tags": "", "password": None}
    assert tools.input.prompts[1][1] == ALICE_EMAIL  # the stored value is offered
    assert tools.input.prompts[5][1] == "member"
    out = capsys.readouterr().out
    assert "Editing user [7] 'Alice Smith'" in out
    assert "Cannot delete e-mail; edit instead." in out
    assert "Information for user [7] has been updated" in out


def test_edit_unknown_user_id_does_nothing(tools):
    edit_user = tools.load("edit_user")
    assert edit_user.editUser(userID="55") is None
    assert tools.backend.calls == []


def test_edit_user_command_line(tools, monkeypatch, capsys):
    add_alice(tools)
    tools.answer(None, None, None)  # status, tags, password
    run_main(tools, monkeypatch, "edit_user.py", "-u", "7", "-e", "new@example.org", "-f", "Al", "-l", "S")
    assert tools.backend.calls[-1][2]["email"] == "new@example.org"
    tools.answer(KeyboardInterrupt())
    run_main(tools, monkeypatch, "edit_user.py")  # Ctrl+C at the first prompt exits quietly
    assert "Information for user [7] has been updated" in capsys.readouterr().out


# ---- enroll ----

class FakeInterface:
    """rpi.interfaceControl for enroll and override: a reader that returns the queued reads."""

    def __init__(self, reads=()):
        self.reads = list(reads)
        self.power = []
        self.cleanups = 0
        self.unlocks = 0

    def setPowerStatus(self, on):
        self.power.append(on)

    def nfcGetUID(self):
        read = self.reads.pop(0) if self.reads else None
        if isinstance(read, BaseException):
            raise read
        return read

    def cleanup(self):
        self.cleanups += 1

    def unlockDoor(self):
        self.unlocks += 1


@pytest.fixture
def enroll(tools, monkeypatch, no_sleep, tmp_path):
    monkeypatch.setattr(os, "geteuid", lambda: 0)
    module = tools.load("enroll")
    monkeypatch.setattr(module, "doorLockPipedLog", str(tmp_path / "piped-door-lock.log"))
    interface = FakeInterface()
    monkeypatch.setattr(module, "interface", interface, raising=False)  # the reader these tests script
    rpi = type(sys)("rpi")
    rpi.interfaceControl = interface
    monkeypatch.setitem(sys.modules, "rpi", rpi)
    tools.result_for("/usr/bin/pgrep", stdout="")
    return module


def test_enroll_reads_the_logging_configuration(tools, enroll):
    assert tools.logging_configs[0]["version"] == 1
    assert "enroll" in tools.logging_configs[0]["loggers"]


def test_enroll_needs_root(tools, enroll, monkeypatch, capsys):
    monkeypatch.setattr(os, "geteuid", lambda: 1000)
    enroll.enroll(7, "04aabbcc")
    assert "Root is required" in capsys.readouterr().out
    assert tools.backend.calls == []


def test_enroll_with_given_key(tools, enroll, capsys):
    add_alice(tools)
    enroll.enroll(7, "04aabbcc", steal=True)
    assert tools.backend.calls == [("enroll", "04aabbcc", 7, True)]
    assert "User [7] enrolled with ID: 04aabbcc" in capsys.readouterr().out


def test_enroll_key_typed_in(tools, enroll):
    add_alice(tools)
    tools.answer("m", "04ddeeff")
    enroll.enroll(7)
    assert tools.backend.calls == [("enroll", "04ddeeff", 7, False)]


def test_enroll_duplicate_key(tools, enroll, capsys):
    add_alice(tools)
    tools.backend.enroll_error = IntegrityError()
    enroll.enroll(7, "04aabbcc")
    out = capsys.readouterr().out
    assert "Key is already assigned!" in out
    assert "User not enrolled" in out


def test_enroll_unknown_user(tools, enroll):
    enroll.enroll(99, "04aabbcc")
    assert tools.backend.calls == []


def test_enroll_from_reader_pauses_door_lock(tools, enroll, monkeypatch, no_sleep, capsys):
    add_alice(tools)
    tools.result_for("/usr/bin/pgrep", stdout="321\n")

    def gone(_pid, _sig):
        raise ProcessLookupError

    monkeypatch.setattr(os, "kill", gone)
    enroll.interface.reads = [None, None, "04112233"]
    tools.answer("r")
    enroll.enroll(7)
    assert tools.backend.calls == [("enroll", "04112233", 7, False)]
    assert ["/sbin/stop", "door-lock"] in [c[1] for c in tools.commands]
    assert ("popen", ["/sbin/start", "door-lock"]) in tools.commands  # restarted afterwards
    assert enroll.interface.power == [True, False, True, False, True, False]
    assert enroll.interface.cleanups == 1
    assert no_sleep.count(enroll.READ_INTERVAL_SECONDS) == 2
    assert "Swipe card now" in capsys.readouterr().out


def test_enroll_from_reader_gives_up(tools, enroll, capsys):
    add_alice(tools)
    tools.answer("y", "n")  # retry once, then stop
    enroll.enroll(7, reader=True)
    assert tools.input.prompts[0][0] == "Couldn't read card. Retry?"
    assert enroll.interface.power.count(True) == 2 * enroll.READ_ATTEMPTS
    assert "Did not enroll user" in capsys.readouterr().out
    assert tools.backend.calls == []


def test_enroll_quiet_read_and_interrupts(tools, enroll, capsys):
    add_alice(tools)
    enroll.enroll(7, reader=True, quiet=True)  # one pass, no prompts
    assert tools.input.prompts == []
    enroll.interface.reads = [KeyboardInterrupt()]
    enroll.enroll(7, reader=True)  # Ctrl+C while reading
    assert "Did not enroll user" in capsys.readouterr().out
    enroll.interface.reads = [RuntimeError("SPI gone")]
    with pytest.raises(RuntimeError):
        enroll.enroll(7, reader=True)
    assert "Unexpected error" in capsys.readouterr().out


def test_kill_door_lock_results(tools, enroll, monkeypatch):
    assert enroll.killDoorLock() == 1  # not running
    tools.result_for("/usr/bin/pgrep", stdout="321 322\n")
    signals = []
    monkeypatch.setattr(os, "kill", lambda pid, sig: signals.append((pid, sig)))
    assert enroll.killDoorLock() == -1  # still there after stop
    assert signals == [(321, 0)]


def test_enroll_command_line(tools, enroll, monkeypatch):
    add_alice(tools)
    monkeypatch.setitem(sys.modules, "enroll", enroll)
    run_main(tools, monkeypatch, "enroll.py", "-u", "7", "-n", "04aabbcc")
    assert tools.backend.calls[-1] == ("enroll", "04aabbcc", 7, False)


# ---- unenroll, rm_user ----

def test_unenroll_named_key_or_each_key(tools, capsys):
    add_alice(tools, rfids=["k1", "k2"])
    unenroll = tools.load("unenroll")
    unenroll.unenroll(7, "k2")
    assert tools.backend.calls == [("unenroll", 7, "k2")]
    tools.answer("n", "y")
    unenroll.unenroll(7)
    assert tools.backend.calls[-1] == ("unenroll", 7, "k2")
    assert len(tools.backend.calls) == 2
    out = capsys.readouterr().out
    assert "Found 2 NFC cards." in out
    assert "Key un-enrolled" in out


def test_unenroll_user_without_keys(tools, capsys):
    add_alice(tools)
    tools.backend.add(8, "dan@example.org", "Dan", "Lee", rfids=["only"])
    unenroll = tools.load("unenroll")
    unenroll.unenroll(7)
    assert "User is not enrolled" in capsys.readouterr().out
    tools.answer("y")
    unenroll.unenroll(8)
    assert "Found 1 NFC card." in capsys.readouterr().out
    unenroll.unenroll(99)
    assert tools.backend.calls == [("unenroll", 8, "only")]


def test_rm_user_needs_two_yeses(tools, capsys):
    add_alice(tools)
    rm_user = tools.load("rm_user")
    tools.answer("y", "yes", "no")
    rm_user.rmUser(7)
    assert tools.backend.calls == []
    tools.answer("y", "yes", "yes")
    rm_user.rmUser(7)
    assert tools.backend.calls == [("rmUser", 7)]
    assert "User 7: 'Alice Smith' has been deleted." in capsys.readouterr().out
    tools.answer("n")
    rm_user.rmUser(7)
    assert len(tools.backend.calls) == 1


def test_unenroll_and_rm_user_command_lines(tools, monkeypatch):
    add_alice(tools, rfids=["k1"])
    run_main(tools, monkeypatch, "unenroll.py", "-u", "7", "-n", "k1")
    tools.answer("y", "yes", "yes")
    run_main(tools, monkeypatch, "rm_user.py", "-u", "7")
    tools.answer("7", KeyboardInterrupt())
    run_main(tools, monkeypatch, "get_user.py")
    assert tools.backend.calls == [("unenroll", 7, "k1"), ("rmUser", 7)]


# ---- show_user, show_logs ----

def test_show_user_tables(tools, capsys):
    add_alice(tools, tags=["admin"], rfids=["k1"])
    tools.backend.add(8, "dan@example.org", "Dan", "Lee", status="inactive", tags=["member"])
    show_user = tools.load("show_user")
    assert show_user.showUser(getAll=True) == 0
    out = capsys.readouterr().out
    assert "alice@example.org" in out
    assert "dan@example.org" in out
    assert show_user.showUser(filters={"status": "active", "tags": ["admin"]}) == 0
    out = capsys.readouterr().out
    assert "alice@example.org" in out
    assert "dan@example.org" not in out
    assert show_user.showUser(filters={"userID": 8}) == 0
    assert "dan@example.org" in capsys.readouterr().out
    assert show_user.showUser(filters={"shoeSize": "9"}) == 1
    assert show_user.showUser(userID=7) == 0
    assert "Alice" in capsys.readouterr().out
    assert show_user.showUser(email="nobody@example.org") == 0
    assert "Alice" not in capsys.readouterr().out


def test_show_user_command_line(tools, monkeypatch, capsys):
    add_alice(tools)
    run_main(tools, monkeypatch, "show_user.py", "-a", "-f", "status:active")
    assert "alice@example.org" in capsys.readouterr().out
    run_main(tools, monkeypatch, "show_user.py", "-u", "7", "-f", "status:active")
    assert "Ignoring filters" in capsys.readouterr().out
    with pytest.raises(SystemExit):
        run_main(tools, monkeypatch, "show_user.py", "-a", "-f", "nonsense")


def test_show_logs(tools, monkeypatch, capsys):
    show_logs = tools.load("show_logs")
    row = {"logID": 1, "timestamp": "2026-12-01", "logType": "unlock", "userID": 7, "rfid": "k1", "message": "hi"}
    tools.backend.logs = (0, [row])
    show_logs.showAllLogs({"logType": "unlock"})
    assert tools.backend.calls[-1] == ("getLogs", {"logType": "unlock"})
    assert "unlock" in capsys.readouterr().out
    tools.backend.logs = (1, "bad filter")
    show_logs.showAllLogs({"x": "y"})
    tools.backend.logs = None
    show_logs.showAllLogs()
    assert capsys.readouterr().out.count("Invalid filter string") == 2
    tools.backend.logs = (0, [row])
    run_main(tools, monkeypatch, "show_logs.py", "-f", "logType:unlock")
    assert tools.backend.calls[-1] == ("getLogs", {"logType": "unlock"})


# ---- override ----

def test_override_unlocks_and_restarts_door_lock(tools, monkeypatch, no_sleep, tmp_path, capsys):
    enroll_module = tools.load("enroll")
    monkeypatch.setattr(enroll_module, "doorLockPipedLog", str(tmp_path / "piped-door-lock.log"))
    interface = FakeInterface()
    rpi = type(sys)("rpi")
    rpi.interfaceControl = interface
    monkeypatch.setitem(sys.modules, "rpi", rpi)
    tools.result_for("/usr/bin/pgrep", stdout="321\n")

    def gone(_pid, _sig):
        raise ProcessLookupError

    monkeypatch.setattr(os, "kill", gone)
    run_main(tools, monkeypatch, "override.py", "delivery", "at", "the", "door")
    assert tools.backend.calls[0] == ("log", ("message",), {"message": "Unlock door: delivery at the door"})
    assert interface.unlocks == 1
    assert ("popen", ["/sbin/start", "door-lock"]) in tools.commands
    assert "Locking door back" in capsys.readouterr().out


def test_override_without_door_lock_running(tools, monkeypatch, no_sleep):
    interface = FakeInterface()
    interface.unlockDoor = lambda: (_ for _ in ()).throw(KeyboardInterrupt())
    rpi = type(sys)("rpi")
    rpi.interfaceControl = interface
    monkeypatch.setitem(sys.modules, "rpi", rpi)
    tools.result_for("/usr/bin/pgrep", stdout="")
    override = tools.load("override")
    override.doUnlock("test")
    assert not any(c[0] == "popen" for c in tools.commands)


# ---- database_cli ----

def test_database_cli_runs_each_tool(tools, monkeypatch, tmp_path, capsys):
    database_cli = tools.load("database_cli")
    history = tmp_path / "history"
    history.write_text("")
    monkeypatch.setattr(database_cli, "historyFile", str(history))
    cli = database_cli.DatabaseCLI()
    assert "DB_CMD>" in cli.prompt
    assert cli.emptyline() is False
    for command in ["showlogs -f a:b", "showuser -a", "adduser", "edituser -u 7", "rmuser -u 7",
                    "enroll -u 7", "unenroll -u 7"]:
        cli.onecmd(command)
    for topic in ["showlogs", "showuser", "adduser", "edituser", "rmuser", "enroll", "unenroll", "exit"]:
        cli.onecmd("help " + topic)
    ran = [c[1] for c in tools.commands]
    assert ["./show_logs.py", "-f", "a:b"] in ran
    assert ["/usr/bin/sudo", "./enroll.py", "-u", "7"] in ran
    assert ["./unenroll.py", "-h"] in ran
    assert "close DB_CMD" in capsys.readouterr().out
    with pytest.raises(SystemExit):
        cli.onecmd("exit")


def test_database_cli_ctrl_c(tools, monkeypatch, tmp_path, capsys):
    database_cli = tools.load("database_cli")
    history = tmp_path / "history"
    history.write_text("")
    monkeypatch.setattr(database_cli, "historyFile", str(history))
    cli = database_cli.DatabaseCLI()

    def interrupted(_args):
        raise KeyboardInterrupt

    monkeypatch.setattr(cli, "do_showuser", interrupted)
    cli.onecmd("showuser")  # terminal echo is switched back on
    assert ("call", ["/bin/stty", "echo"]) in tools.commands
    monkeypatch.setattr(database_cli.Cmd, "cmdloop", lambda self, intro=None: interrupted(None))
    with pytest.raises(SystemExit):
        cli.cmdloop()
    assert "Caught Ctrl+C, exiting" in capsys.readouterr().out
