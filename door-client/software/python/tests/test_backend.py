"""backend.py's SQL and result handling, through a stand-in for the MySQLdb driver.

backend.py connects at import time with the credentials file named by DOOR_DB_CREDENTIALS, so
the fixture writes one and puts a scripted MySQLdb module in sys.modules first.
"""

import importlib
import secrets
import sys
import types
from pathlib import Path

import pytest

PYTHON_DIR = Path(__file__).resolve().parents[1]
# updateUser's value for "remove the stored password hash".
CLEAR_STORED_HASH = ""


class OperationalError(Exception):
    pass


class FakeCursor:
    def __init__(self, db):
        self.db = db
        self.result = None
        self.lastrowid = None
        self.closed = False

    def execute(self, sql, params=None):
        self.db.executed.append((" ".join(sql.split()), params))
        for fragment, answer in self.db.answers:
            if fragment in sql:
                if isinstance(answer, Exception):
                    raise answer
                self.result = answer(params) if callable(answer) else answer
                break
        else:
            self.result = []
        if "INSERT INTO users" in sql:
            self.lastrowid = self.db.next_user_id

    def fetchall(self):
        return list(self.result)

    def fetchone(self):
        return self.result[0] if self.result else None

    def close(self):
        self.closed = True


class FakeConnection:
    def __init__(self, **kwargs):
        self.kwargs = kwargs
        self.executed = []
        self.answers = []
        self.commits = 0
        self.closed = False
        self.status = "Uptime: 1"
        self.next_user_id = 42

    def cursor(self):
        return FakeCursor(self)

    def commit(self):
        self.commits += 1

    def close(self):
        self.closed = True

    def stat(self):
        return self.status


@pytest.fixture
def backend(tmp_path, monkeypatch):
    connections = []

    def connect(**kwargs):
        connections.append(FakeConnection(**kwargs))
        return connections[-1]

    mysqldb = types.ModuleType("MySQLdb")
    mysqldb.connect = connect
    mysqldb.OperationalError = OperationalError
    mysqldb.IntegrityError = type("IntegrityError", (Exception,), {})
    cursors = types.ModuleType("MySQLdb.cursors")
    cursors.DictCursor = object()
    mysqldb.cursors = cursors
    monkeypatch.setitem(sys.modules, "MySQLdb", mysqldb)
    monkeypatch.setitem(sys.modules, "MySQLdb.cursors", cursors)

    password = secrets.token_hex(8)
    credentials = tmp_path / "DB_CREDENTIALS"
    credentials.write_text(f"doorbot\t{password}\n", encoding="utf-8")
    monkeypatch.setenv("DOOR_DB_CREDENTIALS", str(credentials))
    monkeypatch.syspath_prepend(str(PYTHON_DIR))
    monkeypatch.delitem(sys.modules, "backend", raising=False)

    module = importlib.import_module("backend")
    module.connections = connections
    module.password = password
    yield module
    sys.modules.pop("backend", None)


def db(module):
    return module.backend.db


def test_connects_with_the_credentials_file(backend):
    kwargs = db(backend).kwargs
    assert kwargs["host"] == "localhost"
    assert kwargs["db"] == "MakeICTMemberKeys"
    assert (kwargs["user"], kwargs["passwd"]) == ("doorbot", backend.password)
    assert kwargs["cursorclass"] is sys.modules["MySQLdb.cursors"].DictCursor


def test_reconnects_when_the_server_has_gone_away(backend):
    first = db(backend)
    first.status = "MySQL server has gone away"
    backend.backend.ensureConnection()
    assert first.closed
    second = db(backend)
    assert second is not first
    assert second.kwargs["user"] == "doorbot"
    assert second.commits == 1


def test_enum_values_are_read_from_the_column_type(backend):
    db(backend).answers = [("SHOW COLUMNS FROM logs", [{"Type": "enum('unlock','deny','error')"}])]
    assert backend.backend.getValidLogTypes() == ["unlock", "deny", "error"]
    db(backend).answers = [("SHOW COLUMNS FROM users", [{"Type": "enum('active','locked')"}])]
    assert backend.backend.getValidStatuses() == ["active", "locked"]
    assert db(backend).executed[-1] == ("SHOW COLUMNS FROM users WHERE Field = %s", ("status",))


def test_log_checks_the_type_and_commits(backend):
    conn = db(backend)
    conn.answers = [("SHOW COLUMNS FROM logs", [{"Type": "enum('unlock','deny')"}])]
    backend.backend.log("unlock", rfid="04A1", userID=7, message="front door")
    sql, params = conn.executed[-1]
    assert sql.startswith("INSERT INTO logs")
    assert params == ("unlock", "04A1", 7, "front door")
    commits = conn.commits
    backend.backend.log("deny", commit=False)
    assert conn.commits == commits + 1  # only the enum lookup committed
    with pytest.raises(ValueError):
        backend.backend.log("explode")


def test_get_logs_builds_parameterised_filters(backend):
    conn = db(backend)
    rows = [{"logType": "deny", "userID": 3}]
    conn.answers = [
        ("information_schema.columns", [{"column_name": "logType"}, {"column_name": "userID"}]),
        ("SELECT * FROM logs", rows),
    ]
    assert backend.backend.getLogs({"logType": "deny,unlock", "userID": [3]}) == [0, rows]
    assert conn.executed[-1] == (
        "SELECT * FROM logs WHERE `logType` IN (%s,%s) AND `userID` IN (%s)",
        ["deny", "unlock", 3],
    )
    assert backend.backend.getLogs() == [0, rows]
    assert conn.executed[-1] == ("SELECT * FROM logs", [])
    assert backend.backend.getLogs({"1=1; DROP TABLE logs": "x"}) == [1, None]


def test_get_logs_reports_database_errors_as_none(backend):
    db(backend).answers = [
        ("information_schema.columns", []),
        ("SELECT * FROM logs", OperationalError("lost")),
    ]
    assert backend.backend.getLogs() is None


def test_user_lookups_add_tags_and_keys(backend):
    conn = db(backend)
    conn.answers = [
        ("JOIN userTags", [{"tag": "admin"}, {"tag": "laser"}]),
        ("from rfids WHERE userID", [{"id": "04A1"}]),
        ("WHERE email = %s", [{"userID": 7, "email": "ada@example.org"}]),
        ("WHERE rfids.id = %s", [{"userID": 7}]),
        ("WHERE userID = %s", [{"userID": 7}]),
    ]
    user = backend.backend.getUserByEmail("ada@example.org")
    assert user == {"userID": 7, "email": "ada@example.org", "tags": ["admin", "laser"], "rfids": ["04A1"]}
    assert backend.backend.getUserByKeyID("04A1")["userID"] == 7
    assert backend.backend.getUserByUserID(7)["rfids"] == ["04A1"]
    assert backend.backend.getUser("nickname", "ada") is None


def test_unknown_user_is_none(backend):
    assert backend.backend.getUserByEmail("nobody@example.org") is None


def test_all_users_and_tags(backend):
    conn = db(backend)
    conn.answers = [
        ("JOIN userTags", [{"tag": "member"}]),
        ("from rfids WHERE userID", []),
        ("SELECT * FROM users", [{"userID": 1}, {"userID": 2}]),
        ("SELECT tag FROM tags", [{"tag": "member"}, {"tag": "admin"}]),
    ]
    users = backend.backend.getAllUsers()
    assert [u["tags"] for u in users] == [["member"], ["member"]]
    assert backend.backend.getValidTags() == ["member", "admin"]


def test_update_user_sets_only_given_columns(backend):
    conn = db(backend)
    backend.backend.updateUser(7, email="new@example.org", status="locked", tags=["laser"])
    assert conn.executed[0] == ("UPDATE users SET email=%s, status=%s WHERE userID = %s",
                                ["new@example.org", "locked", 7])
    assert conn.executed[1] == ("DELETE FROM userTags WHERE userID = %s", (7,))
    assert conn.executed[2][1] == (7, "laser")
    conn.executed.clear()
    backend.backend.updateUser(7, password=CLEAR_STORED_HASH)
    assert conn.executed == [("UPDATE users SET passwordHash=%s WHERE userID = %s", [None, 7])]
    conn.executed.clear()
    new_secret = secrets.token_urlsafe(12)
    backend.backend.updateUser(7, password=new_secret)
    stored = conn.executed[0][1][0]
    assert backend.sha512_crypt.verify(new_secret, stored)
    conn.executed.clear()
    backend.backend.updateUser(7, tags="")
    assert conn.executed == [("DELETE FROM userTags WHERE userID = %s", (7,))]


def test_add_user_hashes_the_password_and_tags_the_user(backend):
    conn = db(backend)
    conn.answers = [("from rfids WHERE userID", []), ("WHERE userID = %s", [{"userID": 42}])]
    secret = secrets.token_urlsafe(12)
    assert backend.backend.addUser("ada@example.org", "Ada", "L", password=secret, tags=["member"]) == 42
    insert = conn.executed[0]
    assert insert[1][:3] == ("ada@example.org", "Ada", "L")
    assert backend.sha512_crypt.verify(secret, insert[1][3])
    assert conn.executed[-1][1] == (42, "member")
    conn.executed.clear()
    conn.answers = []
    assert backend.backend.addUser("bob@example.org") is None
    assert conn.executed[0][1] == ("bob@example.org", None, None, None)


def test_remove_user_deletes_every_row(backend):
    conn = db(backend)
    backend.backend.rmUser(9)
    tables = [sql.split()[2] for sql, _ in conn.executed]
    assert tables == ["logs", "rfids", "userTags", "users"]
    assert all(params == (9,) for _, params in conn.executed)


def test_enroll_and_unenroll(backend):
    conn = db(backend)
    conn.answers = [("SHOW COLUMNS FROM logs", [{"Type": "enum('assign','activate')"}])]
    backend.backend.enroll("04A1", 7)
    inserts = [entry for entry in conn.executed if entry[0].startswith("INSERT INTO rfids")]
    assert inserts == [("INSERT INTO rfids (id, userID) VALUES (%(key)s, %(userID)s)",
                        {"key": "04A1", "userID": 7})]
    assert ("UPDATE users SET status='active' WHERE userID=%(userID)s", {"userID": 7}) in conn.executed
    conn.executed.clear()
    backend.backend.enroll("04A1", 8, autoSteal=True)
    assert conn.executed[0][0].endswith("ON DUPLICATE KEY UPDATE userID=%(userID)s")
    conn.executed.clear()
    backend.backend.unenroll(7, "04A1")
    assert conn.executed == [("DELETE FROM rfids WHERE id = %s AND userID = %s", ("04A1", 7))]


def test_failed_login_is_reported(tmp_path, monkeypatch, capsys):
    def refuse(**kwargs):
        raise OperationalError("access denied")

    mysqldb = types.ModuleType("MySQLdb")
    mysqldb.connect = refuse
    mysqldb.cursors = types.SimpleNamespace(DictCursor=object())
    monkeypatch.setitem(sys.modules, "MySQLdb", mysqldb)
    monkeypatch.setitem(sys.modules, "MySQLdb.cursors", mysqldb.cursors)
    credentials = tmp_path / "DB_CREDENTIALS"
    credentials.write_text(f"doorbot\t{secrets.token_hex(8)}", encoding="utf-8")
    monkeypatch.setenv("DOOR_DB_CREDENTIALS", str(credentials))
    monkeypatch.syspath_prepend(str(PYTHON_DIR))
    monkeypatch.delitem(sys.modules, "backend", raising=False)
    with pytest.raises(OperationalError):
        importlib.import_module("backend")
    sys.modules.pop("backend", None)
    assert "Failed to log in to the database as doorbot" in capsys.readouterr().out
