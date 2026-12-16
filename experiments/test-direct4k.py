"""Exercise the ARM control's address checks using disposable sparse files."""
import os
import struct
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
    if (argc == 5 || argc == 6) {
        for (int i = 0; i < 4; i++) files[i] = atoi(argv[i+1]);
        if (argc == 6 && argv[5][0] == 'c') {
            uint64_t first[3];
            int same, phase = atoi(argv[5]+1);
            for (int i = 0; i < 3; i++)
                first[i] = ((uint64_t)i << 32) + 8454144;
            CHECK(reuse_members(phase, first, &same) == 0);
            return controlled_placement(first, phase == REPLACED ? same : 3);
        }
        if (argc == 6 && argv[5][0] != 'a') {
            uint64_t first[3] = {0};
            int same;
            for (int i = 0; i < 3; i++)
                first[i] = ((uint64_t)i << 32) + 8912896;
            int phase = atoi(argv[5]);
            int packed = phase >= 3;
            if (packed) {
                phase -= 3;
                for (int i = 0; i < 3; i++)
                    first[i] = 8912896 + 16*i;
            }
            CHECK(reuse_members(phase, first, &same) == 0);
            if (phase == FIRST)
                for (int i = 0; i < 3; i++)
                    CHECK(first[i] == (packed ? 8912896ULL + 16*i : ((uint64_t)i << 32) + 8912896));
            if (phase == REPLACED)
                CHECK(same == (packed ? 1 : 2));
            return 0;
        }
        if (argc == 6) return check_allocations();
        for (int i = 0; i < 3; i++) CHECK(check_directory_stripe(i) == 0);
        return 0;
    }
    CHECK(argc == 3);
    if (*argv[2] == 'd') return directory_links(".", 1);
    if (*argv[2] == 'v') return directory_links(".", 0);
    if (*argv[2] == 'f') return overwrite_files(".");
    int fd = atoi(argv[1]);
    if (*argv[2] == 'j') return prepare_replay(fd, argv[2][1] == '1');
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
    if profile in ("write4k", "dir4k", "alloc4k", "reuse4k", "reclaim4k"):
        slots = [Path(work) / f"slot{i}" for i in range(3)]
        for i, path in enumerate(slots):
            path.write_bytes(bytes([0x30+i])*4096)
        run("f").check_returncode()
        for i, path in enumerate(slots):
            assert path.read_bytes() == bytes([0xa0+i])*4096
        assert run("f").returncode == 1
        print("ARM overwrite and wrong-seed rejection passed")
    if profile in ("dir4k", "alloc4k", "reuse4k", "reclaim4k"):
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
    if profile in ("ro4k", "write4k", "dir4k", "alloc4k", "reuse4k", "reclaim4k"):
        fixture = "alloc4k" if profile == "reclaim4k" else profile
        assert os.pread(fd, 16, 1024+120).rstrip(b"\0") == ("ts5410-"+fixture).encode()
        assert "--"+profile in (Path(work) / "init").read_text()
        for i in range(3):
            block = subprocess.check_output(["debugfs", "-R", f"blocks /slot{i}",
                                             f"/proc/self/fd/{fd}"], pass_fds=(fd,))
            assert int(block) == (i << 32) + 131072
    if profile in ("alloc4k", "reuse4k", "reclaim4k"):
        def stripe(block, payload, parity=True):
            chunk, offset = divmod(block, 16)
            row, index = divmod(chunk, 3)
            pos = row*65536 + offset*4096
            p = 3 - row % 4
            os.pwrite(members[(p+1+index) % 4], payload, pos)
            if parity:
                xor = 0
                for disk in range(4):
                    if disk != p:
                        xor ^= int.from_bytes(os.pread(members[disk], 4096, pos), "little")
                os.pwrite(members[p], xor.to_bytes(4096, "little"), pos)

        def allocations():
            return subprocess.run(["qemu-arm", exe, *map(str, members), "alloc"],
                                  pass_fds=members, capture_output=True)

        sb = os.pread(fd, 1024, 1024)
        assert struct.unpack_from("<III", sb, 32) == (524288, 32768, 16)
        assert struct.unpack_from("<H", sb, 88)[0] == 256
        for i in range(3):
            group = 16 + 8192*i
            base = group << 19
            desc = os.pread(fd, 64, 4096+64*group)
            for j in range(16):
                gd = os.pread(fd, 64, 4096+64*(group+j))
                lo = struct.unpack_from("<I", gd)[0]
                hi = struct.unpack_from("<I", gd, 32)[0]
                assert (hi << 32 | lo) == base+j
            for k in range(3):
                lo, hi = (struct.unpack_from("<I", desc, off+4*k)[0] for off in (0, 32))
                assert (hi << 32 | lo) == base+16*k
            assert not os.pread(fd, 1, base*4096+512)[0] & 1
            assert not os.pread(fd, 1, (base+16)*4096)[0] & 1
            stripe(base, bytes(512)+bytes([1]))
            stripe(base+16, bytes([1]))
            inode = bytearray(256)
            struct.pack_into("<H2xI", inode, 0, 0o100600, 4096)
            struct.pack_into("<H", inode, 26, 1)
            struct.pack_into("<HHH6xIHHI", inode, 40, 0xf30a, 1, 4, 0, 1, i, 8454144)
            stripe(base+32, inode)
            stripe(base+65536, bytes([0xc0+i])*4096)
        allocations().check_returncode()
        for block, offset, value in [(base, 512, 1), (base+16, 0, 1),
                                     (base+32, 58, 2), (base+65536, 0, 0xc2)]:
            stripe(block, bytes(offset+1) if block != base+32 else inode[:58]+bytes(1))
            assert allocations().returncode == 1
            stripe(block, inode if block == base+32 else bytes(offset)+bytes([value]))
        allocations().check_returncode()
        stripe(base+16, bytes([3]), parity=False)
        assert allocations().returncode == 1
        print("ARM allocation checks rejected bad bitmaps, extent, data and parity")
    if profile == "reclaim4k":
        def controlled(phase):
            return subprocess.run(["qemu-arm", exe, *map(str, members), f"c{phase}"],
                                  pass_fds=members, capture_output=True)
        for i in range(3):
            gdt = 1 + (16+8192*i)//64
            stripe(gdt, os.pread(fd, 4096, gdt*4096))
        stripe(base+16, bytes([1]))
        controlled(0).check_returncode()
        assert controlled(1).returncode == 1
        for i in range(3):
            base = (i << 32) + 8388608
            stripe(base+16, bytes(1))
            stripe(base, bytes(513))
        controlled(1).check_returncode()
        for i in range(3):
            base = (i << 32) + 8388608
            stripe(base+16, bytes([1]))
            stripe(base, bytes(512)+bytes([1]))
            stripe(base+65536, bytes([0xd0+i])*4096)
        controlled(2).check_returncode()
        stripe(base, bytes(512)+bytes([2]))
        struct.pack_into("<I", inode, 60, 8454160)
        stripe(base+32, inode)
        stripe(base+65552, bytes([0xd2])*4096)
        result = controlled(2)
        assert result.returncode == 1 and b"same == 3" in result.stderr
        print("ARM controlled reuse accepted all three windows and rejected relocation")
    if profile == "reuse4k":
        def check_phase(phase):
            return subprocess.run(["qemu-arm", exe, *map(str, members), str(phase)],
                                  pass_fds=members, capture_output=True)

        assert "--linear4k" in (Path(work) / "init").read_text()
        for i in range(3):
            group = 17 + 8192*i
            gdt = 1 + group//64
            desc = bytearray(os.pread(fd, 4096, gdt*4096))
            desc[64*(group%64)+18] &= ~2
            stripe(gdt, desc)

        def populate(phase):
            for i in range(3):
                base = (i << 32) + 8388608
                moved = phase == 2 and i == 2
                block = base + 524288 + (160 if moved else 0)
                stripe(base+16, bytes([int(phase != 1)]))
                stripe(base+1, bytes([0, 4] if moved else [int(phase != 1), 0]))
                struct.pack_into("<HI", inode, 58, i, block & 0xffffffff)
                stripe(base+32, inode)
                stripe(block, bytes([(0xd0 if phase == 2 else 0xc0)+i])*4096)

        populate(0)
        check_phase(0).check_returncode()
        assert check_phase(1).returncode == 1
        populate(1)
        check_phase(1).check_returncode()
        stripe(base+1, bytes([1]))
        assert check_phase(1).returncode == 1
        populate(2)
        check_phase(2).check_returncode()
        stripe(base+1, bytes([1, 4]))
        assert check_phase(2).returncode == 1
        populate(2)
        stripe(base+524448, bytes([0xc2])*4096)
        assert check_phase(2).returncode == 1
        # Reproduce the observed low-window pair, then swap their ownership.
        for phase in range(3):
            stripe(8388609, bytes([0 if phase == 1 else 7, 0]))
            for i in range(3):
                table = (i << 32) + 8388640
                block = 8912896 + 16*([1, 0, 2][i] if phase == 2 else i)
                stripe(table-16, bytes([int(phase != 1)]))
                struct.pack_into("<HI", inode, 58, 0, block)
                stripe(table, inode)
                stripe(block, bytes([(0xd0 if phase == 2 else 0xc0)+i])*4096)
            result = check_phase(phase+3)
            result.check_returncode()
            if phase != 1:
                assert b"Data window mask 0x1 " in result.stdout
        stripe(8388609, bytes([5]))
        assert check_phase(5).returncode == 1
        print("ARM low-window placement, ownership swap and missing cluster tests passed")
        print("ARM reuse checks passed for free, reused and moved clusters and rejected stale state")
    if profile == "replay4k":
        init = (Path(work) / "init").read_text()
        assert "--nocommit4k && /bin/probe-raid5 --replay4k" in init
        assert os.pread(fd, 16, 1144).rstrip(b"\0") == b"ts5410-replay4k"
        for commit in (False, True):
            if commit:
                os.ftruncate(fd, 0)
                os.ftruncate(fd, 38 << 40)
                run("u").check_returncode()
            homes = [((i << 32)+196608)*4096 for i in range(3)]
            before = [os.pread(fd, 4096, pos) for pos in homes]
            after = [os.pread(fd, 4096, (262146+i)*4096) for i in range(3)]
            assert all(a != b for a,b in zip(before, after))
            run("j1" if commit else "j0").check_returncode()
            target = f"/proc/self/fd/{fd}"
            subprocess.run(["e2fsck", "-E", "journal_only", "-fy", target],
                           pass_fds=(fd,), check=True)
            assert not os.pread(fd, 1, 1120)[0] & 4
            assert [os.pread(fd, 4096, pos) for pos in homes] == (after if commit else before)
            subprocess.run(["e2fsck", "-fn", target], pass_fds=(fd,), check=True)
            print(f"ARM fixture and independent replay verified for commit={commit}")
    subprocess.run(["e2fsck", "-fn", f"/proc/self/fd/{fd}"], pass_fds=(fd,), check=True)
    print("ARM unpack and three seed reads passed on the 38 TiB fixture")
