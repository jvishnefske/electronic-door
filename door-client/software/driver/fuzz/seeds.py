"""Write the fuzz seed inputs, kept as hex text in seeds/<target>/*.hex, as binary files.

Usage: python3 seeds.py
Creates seed-corpus/<target>/<name> in the current directory for every seed, ready to pass to a
libFuzzer target as a corpus directory.
"""
import pathlib
import sys

SEED_DIR = pathlib.Path(__file__).resolve().parent / "seeds"
OUTPUT_DIR = pathlib.Path("seed-corpus")


def materialise() -> int:
    count = 0
    for hex_file in sorted(SEED_DIR.glob("*/*.hex")):
        target_dir = OUTPUT_DIR / hex_file.parent.name
        target_dir.mkdir(parents=True, exist_ok=True)
        data = bytes.fromhex(hex_file.read_text(encoding="ascii"))
        (target_dir / hex_file.stem).write_bytes(data)
        count += 1
    return count


def main() -> int:
    if len(sys.argv) != 1:
        print(__doc__, file=sys.stderr)
        return 2
    print(f"wrote {materialise()} seed inputs to {OUTPUT_DIR}/")
    return 0


if __name__ == "__main__":
    sys.exit(main())
