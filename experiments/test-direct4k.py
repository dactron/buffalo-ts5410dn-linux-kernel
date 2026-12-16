"""Exercise the ARM control's address checks using disposable sparse files."""
import os
from pathlib import Path
import subprocess
import tempfile
import sys

root = Path(__file__).resolve().parents[1]
profile = sys.argv[1] if sys.argv[1:] else "direct4k"
image = root / f"output/lpae16/boot-{profile}/{profile}.uImage"
with tempfile.TemporaryDirectory() as work:
    src = Path(work) / "check.c"
    exe = Path(work) / "check"
    src.write_text("""#define main probe_main
#include "probe-raid5.c"
#undef main
int main(int argc, char **argv) {
    if (argc == 5) {
        for (int i = 0; i < 4; i++) files[i] = atoi(argv[i+1]);
        for (int i = 0; i < 3; i++) CHECK(check_directory_stripe(i) == 0);
        return 0;
    }
    CHECK(argc == 3);
    if (*argv[2] == 'd') return directory_links(".", 1);
    if (*argv[2] == 'v') return directory_links(".", 0);
    if (*argv[2] == 'f') return overwrite_files(".");
    int fd = atoi(argv[1]);
    if (*argv[2] == 'w') return direct_patterns(fd, 1);
    if (*argv[2] == 'r') return direct_patterns(fd, 0);
    CHECK(unpack_from(fd, IMAGE, "ext4.pack") == 0);
    for (int i = 0; i < 3; i++)
        CHECK(verify(fd, ((off_t)i << 44) + (1LL << 29), 0x30+i) == 0);
    return 0;
}
""")
    subprocess.run(["arm-linux-gnueabihf-gcc", "-static", "-O2", "-Wall", "-Werror",
                    "-I", root / "experiments", src, "-o", exe], check=True)
    fd = os.memfd_create("control")
    capacity = (14 * 10**12 // 65536) * 65536 * 3
    os.ftruncate(fd, capacity)

    def run(action):
        return subprocess.run(["qemu-arm", exe, str(fd), action], pass_fds=(fd,),
                              capture_output=True, cwd=work)

    run("w").check_returncode()
    run("r").check_returncode()
    for i, pos in enumerate([0, (16 << 40)-4096, 16 << 40, (32 << 40)-4096,
                             32 << 40, capacity-4096]):
        block = os.pread(fd, 4096, pos)
        assert block == bytes([0x70+i])*4096
        os.pwrite(fd, b"X", pos)
        bad = run("r")
        assert bad.returncode == 1 and b"buf[j] == pattern" in bad.stderr
        os.pwrite(fd, block, pos)
    print("All six offsets verified independently and each corruption detected")
    with image.open("rb") as ramdisk:
        ramdisk.seek(64)
        archive = subprocess.check_output(["gzip", "-dc"], stdin=ramdisk)
    subprocess.run(["cpio", "-id", "ext4.pack", "init", "bin/busybox"], input=archive,
                   cwd=work, check=True)
    subprocess.run(["sh", "-n", "init"], cwd=work, check=True)
    subprocess.run(["qemu-arm", "bin/busybox", "true"], cwd=work, check=True)
    os.ftruncate(fd, 0)
    os.ftruncate(fd, 38 << 40)
    run("u").check_returncode()
    if profile in ("write4k", "dir4k"):
        slots = [Path(work) / f"slot{i}" for i in range(3)]
        for i, path in enumerate(slots):
            path.write_bytes(bytes([0x30+i])*4096)
        run("f").check_returncode()
        for i, path in enumerate(slots):
            assert path.read_bytes() == bytes([0xa0+i])*4096
        assert run("f").returncode == 1
        print("ARM overwrite and wrong-seed rejection passed")
    if profile == "dir4k":
        for i in range(3):
            (Path(work) / f"win{i}").mkdir()
            block = subprocess.check_output(["debugfs", "-R", f"blocks /win{i}",
                                             f"/proc/self/fd/{fd}"], pass_fds=(fd,))
            assert int(block) == (i << 32) + 196608
        run("d").check_returncode()
        run("v").check_returncode()
        (Path(work) / "win1/saved1").unlink()
        assert run("v").returncode == 1
        members = [os.memfd_create("disk") for _ in range(4)]
        for disk in members:
            os.ftruncate(disk, 14*10**12)
        for i in range(3):
            stripe, index = divmod(((i << 44) + (768 << 20)) // 65536, 3)
            parity = 3 - stripe % 4
            data = (parity + 1 + index) % 4
            record = b"\x01\0\0\0\0\x10\x06\x01" + f"saved{i}".encode()
            for disk in (data, parity):
                os.pwrite(members[disk], record, stripe*65536)
        def check_dirs():
            return subprocess.run(["qemu-arm", exe, *map(str, members)],
                                  pass_fds=members, capture_output=True)
        check_dirs().check_returncode()
        os.pwrite(members[parity], b"X", stripe*65536)
        assert check_dirs().returncode == 1
        os.pwrite(members[parity], record, stripe*65536)
        assert check_dirs().returncode == 0
        for disk in (parity, data):
            os.pwrite(members[disk], b"X", stripe*65536+8)
        assert check_dirs().returncode == 1
        print("ARM directory links, member placement and parity checks passed")
    if profile in ("ro4k", "write4k", "dir4k"):
        assert os.pread(fd, 16, 1024+120).rstrip(b"\0") == ("ts5410-"+profile).encode()
        assert "--"+profile in (Path(work) / "init").read_text()
        for i in range(3):
            block = subprocess.check_output(["debugfs", "-R", f"blocks /slot{i}",
                                             f"/proc/self/fd/{fd}"], pass_fds=(fd,))
            assert int(block) == (i << 32) + 131072
    subprocess.run(["e2fsck", "-fn", f"/proc/self/fd/{fd}"], pass_fds=(fd,), check=True)
    print("ARM unpack and three seed reads passed on the 38 TiB fixture")
