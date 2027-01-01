#!/usr/bin/env python3
"""Checks that sonar-project.properties indexes every tracked file exactly once.

The door client's C++ host tests, Arduino stand-ins and libFuzzer harnesses are
sonar.sources, because SonarSource's CFamily analyzer disregards sonar.tests (a
C/C++ file listed there gets no analysis at all); the Python, Node and seed
generator tests are sonar.tests. A file that both sets keep stops the scan
("can't be indexed twice"), a file that neither keeps is never analysed, and so
is a C/C++ file in the test set: each of these is reported.

Run from anywhere: the repository is the one holding this script. Exit status 0
when every tracked file is in exactly one set, 1 otherwise.
"""

import re
import subprocess
import sys
from pathlib import Path

REPO = Path(__file__).absolute().parents[1]
PROPERTIES = "sonar-project.properties"
# File types the CFamily analyzer reads.
CFAMILY_SUFFIXES = (
    ".c",
    ".cc",
    ".cpp",
    ".cxx",
    ".h",
    ".hh",
    ".hpp",
    ".hxx",
    ".ino",
    ".ipp",
    ".tpp",
    ".inl",
)


def read_properties(text):
    """The key/value pairs of a .properties text, continuation lines joined."""
    props = {}
    logical = ""
    for raw in text.splitlines():
        line = raw.strip()
        if not logical and (not line or line.startswith(("#", "!"))):
            continue
        if line.endswith("\\"):
            logical += line[:-1]
            continue
        key, _, value = (logical + line).partition("=")
        props[key.strip()] = value.strip()
        logical = ""
    return props


def split_list(value):
    """A comma-separated property value as a list of its non-empty entries."""
    return [item.strip() for item in value.split(",") if item.strip()]


def glob_to_regex(pattern):
    """A compiled regex for a Sonar path pattern (**, * and ?)."""
    out = []
    i = 0
    while i < len(pattern):
        if pattern.startswith("**/", i):
            out.append("(?:.*/)?")
            i += 3
        elif pattern.startswith("**", i):
            out.append(".*")
            i += 2
        elif pattern[i] == "*":
            out.append("[^/]*")
            i += 1
        elif pattern[i] == "?":
            out.append("[^/]")
            i += 1
        else:
            out.append(re.escape(pattern[i]))
            i += 1
    return re.compile("".join(out) + r"\Z")


def in_set(path, props, roots_key, inclusions_key, exclusions_key):
    """Whether one of the two Sonar file sets keeps path."""
    roots = split_list(props.get(roots_key, ""))
    if not any(path == root or path.startswith(root.rstrip("/") + "/") for root in roots):
        return False
    inclusions = [glob_to_regex(p) for p in split_list(props.get(inclusions_key, ""))]
    if inclusions and not any(rx.match(path) for rx in inclusions):
        return False
    exclusions = [glob_to_regex(p) for p in split_list(props.get(exclusions_key, ""))]
    return not any(rx.match(path) for rx in exclusions)


def classify(path, props):
    """The sets ("main", "test") that keep path, as a tuple."""
    sets = []
    if in_set(path, props, "sonar.sources", "sonar.inclusions", "sonar.exclusions"):
        sets.append("main")
    if in_set(path, props, "sonar.tests", "sonar.test.inclusions", "sonar.test.exclusions"):
        sets.append("test")
    return tuple(sets)


def problems(props, files):
    """One message per file that is not in exactly one set, or C/C++ not in main."""
    messages = []
    for path in files:
        sets = classify(path, props)
        if len(sets) == 2:
            messages.append(f"{path}: indexed as both main and test code")
        elif not sets:
            messages.append(f"{path}: in neither sonar.sources nor sonar.tests, so never analysed")
        elif path.lower().endswith(CFAMILY_SUFFIXES) and sets != ("main",):
            messages.append(f"{path}: C/C++ in sonar.tests, which the CFamily analyzer disregards")
    return messages


def tracked_files(repo):
    """The files git tracks in repo, repo-relative with / separators."""
    listing = subprocess.run(
        ["git", "ls-files", "-z"], cwd=repo, capture_output=True, check=True, text=True
    ).stdout
    return [name for name in listing.split("\0") if name]


def main(repo=REPO):
    props = read_properties((Path(repo) / PROPERTIES).read_text(encoding="utf-8"))
    found = problems(props, tracked_files(repo))
    for message in found:
        print(message, file=sys.stderr)
    if found:
        print(f"{len(found)} file(s) break the SonarCloud scope in {PROPERTIES}", file=sys.stderr)
        return 1
    print("every tracked file is indexed exactly once, C/C++ as main code")
    return 0


if __name__ == "__main__":
    sys.exit(main())
