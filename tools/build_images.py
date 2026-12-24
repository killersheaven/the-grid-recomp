"""Build working images from a Zeus 2 ROM set the way MAME's ROM_LOAD32_WORD does.
Usage: python -I build_images.py <set_dir> <out_dir> <prog_prefix>
Writes maindata.bin (32-bit LE words, CPU 0xA00000+) and bankeddata.bin.
Output is game-derived: keep it next to the game files, never in a repo."""
import argparse
from pathlib import Path


def interleave(low_path, high_path):
    low, high = low_path.read_bytes(), high_path.read_bytes()
    if not low or len(low) != len(high) or len(low) % 2:
        raise ValueError(
            f"{low_path.name} and {high_path.name} must have equal, nonzero, even byte lengths"
        )

    result = bytearray(len(low) * 2)
    result[0::4] = low[0::2]
    result[1::4] = low[1::2]
    result[2::4] = high[0::2]
    result[3::4] = high[1::2]
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("set_dir", type=Path)
    parser.add_argument("out_dir", type=Path)
    parser.add_argument("prog_prefix")
    args = parser.parse_args()

    try:
        program = b"".join(
            interleave(args.set_dir / f"{args.prog_prefix}.u{slot}",
                       args.set_dir / f"{args.prog_prefix}.u{slot + 1}")
            for slot in (10, 12)
        )
        bank = b"".join(
            interleave(args.set_dir / f"the_grid.u{slot}",
                       args.set_dir / f"the_grid.u{slot + 1}")
            for slot in (18, 20, 22)
        )
        args.out_dir.mkdir(parents=True, exist_ok=True)
        (args.out_dir / "maindata.bin").write_bytes(program)
        (args.out_dir / "bankeddata.bin").write_bytes(bank)
    except (OSError, ValueError) as error:
        parser.exit(1, f"build_images: {error}\n")
    print(len(program), len(bank))


if __name__ == "__main__":
    main()
