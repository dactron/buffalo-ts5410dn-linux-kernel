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
    CHECK(pwrite(disks[3], "x", 1, GIB + SMALL - 1) == 1);
    CHECK(pwrite(disks[1], "x", 1, 2 * GIB - 1) == 1);
    CHECK(pwrite(disks[0], "x", 1, 2 * GIB + SMALL) == 1);
    CHECK(select_range(0) == 0 && scratch == 2 * GIB);
    CHECK(select_range(2) == 0);
    CHECK(pwrite(disks[2], "x", 1, 2 * GIB) == 1);
    CHECK(select_range(2) == 1);
    CHECK(select_range(100) == 1);
    CHECK(ftruncate(disks[0], GIB + 1) == 0);
    CHECK(select_range(0) == 1);
    puts("PASS: range selection, boundaries, changed range and short read");
    return 0;
}
""")
    subprocess.run(["arm-linux-gnueabihf-gcc", "-static", "-O2", "-Wall", "-Werror",
                    "-I", root, src, "-o", "check"], cwd=work, check=True)
    subprocess.run(["qemu-arm", "./check"], cwd=work, check=True)
