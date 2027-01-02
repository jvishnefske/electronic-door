#!/usr/bin/env python3
"""Pins tools/check_sonar_scope.py: every tracked file is indexed by SonarCloud
exactly once, and C/C++ as main code, because the CFamily analyzer disregards
sonar.tests. A file kept by both sets, by neither, or C/C++ kept only as test
code is reported."""

import importlib.util
import io
import shutil
import subprocess
import tempfile
from contextlib import redirect_stderr, redirect_stdout
from pathlib import Path
from unittest import TestCase, main

p_script = Path(__file__).absolute().parents[2] / "tools" / "check_sonar_scope.py"
_spec = importlib.util.spec_from_file_location("check_sonar_scope", p_script)
scope = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(scope)

SPLIT = """\
# a comment
sonar.sources=\\
  lib,\\
  tests
sonar.tests=tests
sonar.exclusions=tests/**/*.py,\\
  tests/**/*.txt
sonar.test.exclusions=tests/**/*.c,tests/**/*.h
"""


class TestReading(TestCase):
    def test_continuation_lines_and_comments(self):
        props = scope.read_properties(SPLIT)
        self.assertEqual(["lib", "tests"], scope.split_list(props["sonar.sources"]))
        self.assertEqual(
            ["tests/**/*.py", "tests/**/*.txt"], scope.split_list(props["sonar.exclusions"])
        )
        self.assertNotIn("# a comment", props)

    def test_globs_follow_sonar_semantics(self):
        rx = scope.glob_to_regex("tests/**/*.c")
        self.assertTrue(rx.match("tests/a.c"))
        self.assertTrue(rx.match("tests/x/y/a.c"))
        self.assertFalse(rx.match("tests/a.cpp"))
        self.assertFalse(rx.match("lib/a.c"))
        self.assertTrue(scope.glob_to_regex("tests/?.h").match("tests/a.h"))
        self.assertFalse(scope.glob_to_regex("tests/*.h").match("tests/x/a.h"))
        self.assertTrue(scope.glob_to_regex("tests/**").match("tests/x/a.h"))


class TestProblems(TestCase):
    def test_a_clean_split_passes(self):
        props = scope.read_properties(SPLIT)
        files = ["lib/z.c", "tests/a.c", "tests/x/b.h", "tests/x/run.py", "tests/notes.txt"]
        self.assertEqual([], scope.problems(props, files))
        self.assertEqual(("main",), scope.classify("tests/a.c", props))
        self.assertEqual(("test",), scope.classify("tests/x/run.py", props))

    def test_a_file_in_both_sets_or_in_neither_is_reported(self):
        props = scope.read_properties(SPLIT)
        self.assertEqual(
            [
                "tests/keep.json: indexed as both main and test code",
                "top.md: in neither sonar.sources nor sonar.tests, so never analysed",
            ],
            scope.problems(props, ["tests/keep.json", "top.md"]),
        )

    def test_c_left_in_the_test_set_is_reported(self):
        props = scope.read_properties("sonar.sources=lib\nsonar.tests=tests\n")
        self.assertEqual(
            ["tests/a.cpp: C/C++ in sonar.tests, which the CFamily analyzer disregards"],
            scope.problems(props, ["lib/b.c", "tests/a.cpp", "tests/run.py"]),
        )

    def test_inclusions_narrow_a_set(self):
        props = scope.read_properties("sonar.sources=lib\nsonar.inclusions=lib/**/*.c\n")
        self.assertEqual(("main",), scope.classify("lib/a.c", props))
        self.assertEqual((), scope.classify("lib/a.md", props))


class TestMain(TestCase):
    def make_repo(self, properties, files):
        repo = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, repo)
        (repo / scope.PROPERTIES).write_text(properties, encoding="utf-8")
        for name in files:
            path = repo / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text("", encoding="utf-8")
        subprocess.run(["git", "init", "-q"], cwd=repo, check=True)
        subprocess.run(["git", "add", "."], cwd=repo, check=True)
        return repo

    def run_main(self, repo):
        out, err = io.StringIO(), io.StringIO()
        with redirect_stdout(out), redirect_stderr(err):
            status = scope.main(repo)
        return status, out.getvalue(), err.getvalue()

    def test_a_clean_repo_exits_zero(self):
        props = SPLIT.replace(
            "sonar.sources=\\\n  lib,", "sonar.sources=sonar-project.properties,lib,"
        )
        repo = self.make_repo(props, ["lib/z.c", "tests/a.c", "tests/run.py"])
        status, out, err = self.run_main(repo)
        self.assertEqual(0, status)
        self.assertIn("indexed exactly once", out)
        self.assertEqual("", err)

    def test_a_broken_repo_exits_one(self):
        repo = self.make_repo(SPLIT, ["lib/z.c", "tests/a.c"])
        status, _, err = self.run_main(repo)
        self.assertEqual(1, status)
        self.assertIn("sonar-project.properties: in neither", err)
        self.assertIn("1 file(s) break the SonarCloud scope", err)

    def test_this_repository_passes(self):
        status, _, err = self.run_main(scope.REPO)
        self.assertEqual(0, status, err)


if __name__ == "__main__":
    main()
