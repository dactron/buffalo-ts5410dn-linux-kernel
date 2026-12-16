"""Pack only populated 4 KiB blocks of a disposable ext4 image."""
import errno
import os
import struct
import subprocess
import sys
import tempfile

replay = sys.argv[2:] == ["replay4k"]
directories = replay or sys.argv[2:] in (["dir4k"], ["alloc4k"], ["reuse4k"])
overwrite = directories or sys.argv[2:] == ["write4k"]
windows = overwrite or sys.argv[2:] == ["ro4k"]
SIZE = (38 if windows or sys.argv[2:] == ["raid5"] else 40) << 40
BLOCK = 4096
fd = os.memfd_create("ext4-probe")
os.ftruncate(fd, SIZE)


def run(*args, commands=None, allowed=(0,)):
    result = subprocess.run([*args, f"/proc/self/fd/{fd}"], pass_fds=(fd,),
                            input=commands, capture_output=True, text=True)
    if result.returncode not in allowed:
        raise RuntimeError(result.stdout + result.stderr)
    return result.stdout.strip()


run("mke2fs", "-q", "-F", "-t", "ext4", "-b", "4096", "-C", "65536",
    *(["-L", "ts5410-" + sys.argv[2]] if windows else []),
    "-J", "size=32,location=262144" if overwrite else "size=32", "-N", "65536", "-O", "bigalloc,64bit,^resize_inode,sparse_super2",
    "-E", "lazy_journal_init=1,lazy_itable_init=1,nodiscard")
# Use the same low address bits to expose wraparound in either high bit.
blocks = [(tib << 28) + 131072 for tib in (0, 16, 32)]
with tempfile.TemporaryDirectory() as work:
    seed = work + "/seed"
    with open(seed, "wb") as stream:
        stream.write(b"S" * BLOCK)
    commands = ""
    for i, block in enumerate(blocks):
        commands += (f'write "{seed}" /slot{i}\neo /slot{i}\n'
                     f"set_bmap 0 {block}\nec\n")
    run("debugfs", "-w", "-f", "-", commands=commands)

# Move existing single-block directories, preserving the inode-based
# checksums. Each directory has the same local index in its own window.
dirblocks = [(i << 32) + 196608 for i in range(3)]
if directories:
    for i, block in enumerate(dirblocks):
        name = f"/win{i}"
        run("debugfs", "-w", "-R", f"mkdir {name}")
        old = int(run("debugfs", "-R", f"blocks {name}"))
        data = os.pread(fd, BLOCK, old * BLOCK)
        run("debugfs", "-w", "-f", "-",
            commands=f"eo {name}\nset_bmap 0 {block}\nec\n")
        os.pwrite(fd, data, block * BLOCK)

if replay:
    for i in range(3):
        run("debugfs", "-w", "-R", f"ln /slot{i} /win{i}/before")

# set_bmap edits extents only. Reconcile allocation maps, then require a clean check.
run("e2fsck", "-fy", allowed=(0, 1))
run("e2fsck", "-fn")
if directories:
    for i, block in enumerate(dirblocks):
        assert int(run("debugfs", "-R", f"blocks /win{i}")) == block
        print(f"Directory /win{i} at block {block}")
if overwrite:
    journal = list(map(int, run("debugfs", "-R", "blocks <8>").split()))
    if len(journal) < 8192 or max(journal) >= 1 << 32:
        raise RuntimeError("Journal outside low window")
    print("Journal block range", min(journal), max(journal))
    for i in range(3):
        location = run("debugfs", "-R", f"imap /slot{i}")
        if not location.splitlines()[0].endswith("block group 0") or int(
                location.split("located at block ")[1].split(",")[0]) >= 1 << 32:
            raise RuntimeError("Expected group-zero inode")
for i, block in enumerate(blocks):
    if run("debugfs", "-R", f"blocks /slot{i}") != str(block):
        raise RuntimeError(f"slot{i} mapping changed")
    os.pwrite(fd, bytes([0x30 + i]) * BLOCK, block * BLOCK)
    print(f"slot{i} at byte {block * BLOCK}")

if replay:
    old = [os.pread(fd, BLOCK, b*BLOCK) for b in dirblocks]
    with tempfile.TemporaryDirectory() as work:
        payload = work + "/transaction"
        with open(payload, "wb") as stream:
            for i, b in enumerate(dirblocks):
                run("debugfs", "-w", "-f", "-",
                    commands=f"unlink /win{i}/before\nln /slot{i} /win{i}/after\n")
                stream.write(os.pread(fd, BLOCK, b*BLOCK))
                os.pwrite(fd, old[i], b*BLOCK)
        targets = ",".join(map(str, dirblocks))
        print(run("debugfs", "-w", "-f", "-", commands=
                  f"jo -c -v 3\njw -b {targets} {payload}\njc\n"))
    assert journal[:6] == list(range(262144, 262150))
    desc = os.pread(fd, BLOCK, journal[1]*BLOCK)
    for i, offset in enumerate((12, 44, 60)):
        lo, flags, hi = struct.unpack_from(">III", desc, offset)
        assert hi << 32 | lo == dirblocks[i]
        assert flags == (0, 2, 10)[i]
    assert os.pread(fd, 12, journal[5]*BLOCK) == struct.pack(">III", 0xc03b3998, 2, 1)
    assert os.pread(fd, 1, 1024+96)[0] & 4

with open(sys.argv[1], "wb") as out:
    pos = 0
    while pos < SIZE:
        try:
            pos = os.lseek(fd, pos, os.SEEK_DATA)
        except OSError as exc:
            if exc.errno == errno.ENXIO:
                break
            raise
        end = os.lseek(fd, pos, os.SEEK_HOLE)
        while pos < end:
            data = os.pread(fd, BLOCK, pos)
            if any(data):
                out.write(struct.pack("<Q", pos) + data)
            pos += BLOCK
    print(f"Packed {out.tell()} bytes")
