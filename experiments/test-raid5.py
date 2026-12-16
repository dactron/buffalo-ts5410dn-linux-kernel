"""Check the packed filesystem and exercise the ARM stripe checker without MD."""
import os
from pathlib import Path
import struct
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
image = root / "output/lpae16/boot-raid5/raid5-probe.uImage"
with tempfile.TemporaryDirectory() as work:
    src = Path(work) / "check.c"
    exe = Path(work) / "check"
    src.write_text("""#define main probe_main
#include "probe-raid5.c"
#undef main
int main(int argc, char **argv) {
    if (argc == 2) return verify_reads(atoi(argv[1]));
    if (argc == 6) {
        for (int i = 0; i < 4; i++) files[i+4] = atoi(argv[i+2]);
        return verify_small();
    }
    if (argc == 4) {
        for (int i = 1; i < 4; i++) files[i] = atoi(argv[i]);
        return verify_survivors();
    }
    if (argc != 5) return 2;
    for (int i = 0; i < 4; i++) files[i] = atoi(argv[i+1]);
    return check_members();
}
""")
    subprocess.run(["arm-linux-gnueabihf-gcc", "-static", "-O2", "-Wall", "-Werror",
                    "-I", root / "experiments", src, "-o", exe], check=True)

    members = [os.memfd_create("disk") for _ in range(4)]
    for fd in members:
        os.ftruncate(fd, 14 * 10**12)

    def check():
        return subprocess.run(["qemu-arm", exe, *map(str, members)],
                              pass_fds=members, capture_output=True)

    samples = []

    def write(stripe, offset, data):
        samples.append((stripe, offset))
        order = ((0, 1, 2, 3), (3, 0, 1, 2), (2, 3, 0, 1), (1, 2, 3, 0))[stripe % 4]
        patterns = data + [data[0] ^ data[1] ^ data[2]]
        for disk, pattern in zip(order, patterns):
            os.pwrite(members[disk], bytes([pattern])*4096, stripe*65536 + offset)

    for i in range(3):
        stripe, rem = divmod((i << 44) + (1 << 29), 196608)
        values = [0, 0, 0]
        values[rem // 65536] = 160 + i
        write(stripe, rem % 65536, values)
    n = 14 * 10**12 // 65536
    for i in range(4):
        for j in range(0, 65536, 4096):
            write(n-4+i, j, [16*i+x for x in (2, 3, 5)])
    check().check_returncode()

    def survivors():
        return subprocess.run(["qemu-arm", exe, *map(str, members[1:])],
                              pass_fds=members[1:], capture_output=True)

    survivors().check_returncode()
    # Corrupt the parity member for the file above 32 TiB.
    stripe, rem = divmod((32 << 40) + (1 << 29), 196608)
    disk = members[3 - stripe % 4]
    pos = stripe * 65536 + rem % 65536
    saved = os.pread(disk, 1, pos)
    os.pwrite(disk, b"\xff", pos)
    if survivors().returncode != 1:
        raise RuntimeError("Missed bad parity for omitted slot 0")
    os.pwrite(disk, saved, pos)
    print("Three-member XOR check passed and rejected bad parity above 32 TiB")

    small = [os.memfd_create("small") for _ in range(4)]

    def rebuilt():
        return subprocess.run(["qemu-arm", exe, "small", *map(str, small)],
                              pass_fds=small, capture_output=True)

    # Fill three members using an explicit disk rotation. Reconstruct the
    # replacement independently by XORing their chunks.
    for stripe in range(512):
        order = ((0, 1, 2, 3), (3, 0, 1, 2), (2, 3, 0, 1), (1, 2, 3, 0))[stripe % 4]
        chunks = [0] * 4
        for col, disk in enumerate(order[:3]):
            base = (32, 64, 128)[col]
            chunk = b"".join(bytes([base + (stripe*13 + page*7 + col) % 32])*4096
                             for page in range(16))
            chunks[disk] = int.from_bytes(chunk, "little")
        chunks[order[3]] = chunks[0] ^ chunks[1] ^ chunks[2] ^ chunks[3]
        for disk in range(3):
            os.pwrite(small[disk], chunks[disk].to_bytes(65536, "little"), stripe*65536)
    os.ftruncate(small[3], 32 << 20)
    if rebuilt().returncode != 1:
        raise RuntimeError("Blank replacement accepted")
    for pos in range(0, 32 << 20, 65536):
        a, b, c = [int.from_bytes(os.pread(f, 65536, pos), "little") for f in small[:3]]
        os.pwrite(small[3], (a ^ b ^ c).to_bytes(65536, "little"), pos)
    rebuilt().check_returncode()
    os.pwrite(small[3], b"\x00", (32 << 20) - 1)
    if rebuilt().returncode != 1:
        raise RuntimeError("Missed corruption at end of replacement")
    print("Full synthetic rebuild accepted, blank and damaged replacements rejected")

    # Build sparse logical views using only the other three synthetic disks.
    # This exercises the ARM verifier independently of Linux MD.
    for missing in range(4):
        logical = os.memfd_create("degraded")
        for stripe, offset in samples:
            physical = stripe * 65536 + offset
            blocks = [0 if i == missing else
                      int.from_bytes(os.pread(disk, 4096, physical), "little")
                      for i, disk in enumerate(members)]
            blocks[missing] = blocks[0] ^ blocks[1] ^ blocks[2] ^ blocks[3]
            for column in range(3):
                value = blocks[(column - stripe) % 4]
                position = (3 * stripe + column) * 65536 + offset
                os.pwrite(logical, value.to_bytes(4096, "little"), position)

        def verify_view():
            return subprocess.run(["qemu-arm", exe, str(logical)],
                                  pass_fds=(logical,), capture_output=True)

        verify_view().check_returncode()
        os.pwrite(logical, b"\xff", n * 196608 - 1)
        result = verify_view()
        if result.returncode != 1 or b"buf[j] == pattern" not in result.stderr:
            raise RuntimeError(f"Bad read went undetected with slot {missing} missing")
        os.close(logical)
    print("All four synthetic degraded views passed, corrupt reads rejected")
    os.pwrite(members[3 - ((n-1) % 4)], b"\xff", n*65536-1)
    result = check()
    if result.returncode != 1 or b"xor[j] == 0" not in result.stderr:
        raise RuntimeError("Injected parity error was not detected")
    print("ARM checker accepted good stripes and rejected corrupted parity")

    with image.open("rb") as ramdisk:
        ramdisk.seek(64)
        archive = subprocess.check_output(["gzip", "-dc"], stdin=ramdisk)
    pack = subprocess.check_output(["cpio", "-i", "--to-stdout", "ext4.pack"], input=archive)
    fd = os.memfd_create("fs")
    os.ftruncate(fd, 38 << 40)
    for pos in range(0, len(pack), 4104):
        offset, data = struct.unpack_from("<Q4096s", pack, pos)
        os.pwrite(fd, data, offset)
    path = f"/proc/self/fd/{fd}"
    subprocess.run(["e2fsck", "-fn", path], pass_fds=(fd,), check=True)
    for i in range(3):
        data = subprocess.check_output(["debugfs", "-R", f"cat /slot{i}", path], pass_fds=(fd,))
        if data != bytes([48+i])*4096:
            raise RuntimeError(f"Bad slot {i}")
    print("38 TiB image and three seed files verified")
