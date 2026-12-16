"""Run the ARM range selector on four sparse files, without block devices."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parent
with tempfile.TemporaryDirectory() as work:
    src = Path(work) / "check.c"
    src.write_text("""
#define REBUILD_TEST
#include "probe-rebuild.c"
int main(void)
{
    (void)preflight; (void)rebuild;
    for (int i = 0; i < 4; i++) {
        char name[] = "diskXXXXXX";
        disks[i] = mkstemp(name);
        CHECK(disks[i] >= 0 && unlink(name) == 0);
        CHECK(ftruncate(disks[i], 4 * GIB) == 0);
    }
    off_t wanted[4];
    for (int i = 0; i < 4; i++) {
        wanted[i] = GIB + i * SMALL;
        for (int j = 0; j < i; j++)
            CHECK(pwrite(disks[i], "x", 1, GIB + (j+1)*SMALL - 1) == 1);
        CHECK(pwrite(disks[i], "x", 1, wanted[i] + SMALL) == 1);
    }
    CHECK(select_ranges(NULL) == 0 && !memcmp(scratch, wanted, sizeof(wanted)));
    CHECK(select_ranges(wanted) == 0);
    CHECK(pwrite(disks[2], "x", 1, wanted[2] + SMALL - 1) == 1);
    CHECK(select_ranges(wanted) == 1);
    CHECK(!allowed(0) && !allowed(GIB+1) && !allowed(100*GIB));
    CHECK(allowed(150*GIB-SMALL) && !allowed(150*GIB));
    CHECK(ftruncate(disks[0], GIB + 1) == 0);
    CHECK(select_ranges(NULL) == 1);
    puts("PASS: range selection, boundaries, changed range and short read");
    return 0;
}
""")
    subprocess.run(["arm-linux-gnueabihf-gcc", "-static", "-O2", "-Wall", "-Werror",
                    "-I", root, src, "-o", "check"], cwd=work, check=True)
    subprocess.run(["qemu-arm", "./check"], cwd=work, check=True)
