"""Write the fuzz seed inputs, kept as hex text in seeds/<target>/*.hex, as binary files.

Usage: python3 seeds.py OUTPUT_DIR
Creates OUTPUT_DIR/<target>/<name> for every seed, ready to pass to a libFuzzer target as a corpus directory.
"""
import pathlib
import sys

SEED_DIR = pathlib.Path(__file__).resolve().parent / "seeds"


def materialise(output_dir: pathlib.Path) -> int:
    count = 0
    for hex_file in sorted(SEED_DIR.glob("*/*.hex")):
        target_dir = output_dir / hex_file.parent.name
        target_dir.mkdir(parents=True, exist_ok=True)
        data = bytes.fromhex(hex_file.read_text(encoding="ascii"))
        (target_dir / hex_file.stem).write_bytes(data)
        count += 1
    return count


def main(argv: list[str]) -> int:
    if len(argv) != 2:
        print(__doc__, file=sys.stderr)
        return 2
    count = materialise(pathlib.Path(argv[1]))
    print(f"wrote {count} seed inputs")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
