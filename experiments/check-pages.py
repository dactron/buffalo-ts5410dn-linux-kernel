"""Screen ARM executables and shared objects for larger kernel pages."""
import argparse
import os
from pathlib import Path
import subprocess
import sys


def arm_elf(path):
    if path.is_symlink() or not path.is_file():
        return False
    with path.open("rb") as stream:
        header = stream.read(20)
    # ELF32, little endian, ET_EXEC or ET_DYN, EM_ARM
    return (header[:6] == b"\x7fELF\x01\x01"
            and header[16:20] in (b"\x02\x00\x28\x00", b"\x03\x00\x28\x00"))


def issues(path, page):
    output = subprocess.check_output(
        ["readelf", "-lW", "--", path], env=dict(os.environ, LC_ALL="C"), text=True)
    end = 0
    for line in output.splitlines():
        fields = line.split()
        if fields[:1] != ["LOAD"]:
            continue
        offset, addr, _, filesz, memsz = (int(x, 16) for x in fields[1:6])
        if filesz and (addr - offset) % page:
            yield f"LOAD at {addr:#x} incompatible with file offset {offset:#x}"
        if memsz and addr // page < end:
            yield f"LOAD at {addr:#x} shares a page with the preceding segment"
        end = (addr + memsz + page - 1) // page
    if not end:
        raise ValueError(f"{path} has no loadable segments")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("kib", type=int, choices=[4, 8, 16, 32, 64])
    parser.add_argument("root", type=Path, help="ARM binary or extracted root filesystem")
    args = parser.parse_args()
    paths = args.root.rglob("*") if args.root.is_dir() else [args.root]
    checked = flagged = 0
    for path in paths:
        if arm_elf(path):
            checked += 1
            problems = list(issues(path, args.kib * 1024))
            if problems:
                flagged += 1
                print(path, *problems, sep="\n  ")
    print(f"{args.kib} KiB pages, {checked} ARM ELF files checked, {flagged} flagged")
    return 2 if not checked else int(bool(flagged))


if __name__ == "__main__":
    sys.exit(main())
