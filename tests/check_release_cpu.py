"""Check for unintended AVX in ordinary 128-bit x64 code (#367).

Run with the MSVC build directory, built with /MAP. The static runtime
contains CPU-dispatched AVX routines even on an SSE2 build. Use the linker's
map to distinguish its library members from our own object files.
"""
from bisect import bisect_right
from pathlib import Path
import re
import subprocess
import sys


def check(build):
    exe = build / "Release" / "tinta.exe"
    cache = (build / "CMakeCache.txt").read_text(encoding="utf-8")
    linker = re.search(r"^CMAKE_LINKER:FILEPATH=(.+)$", cache, re.M)[1]
    objects = {}
    symbol = re.compile(rb"^\s+\w+:\w+\s+\S+\s+([0-9a-fA-F]{16}) f\s+(?:i\s+)?(\S+\.obj)$")
    for line in exe.with_suffix(".map").read_bytes().splitlines():
        match = symbol.match(line)
        if match:
            addr, obj = match.groups()
            objects[int(addr, 16)] = obj
    if b"main_d2d.obj" not in objects.values():
        sys.exit("No Tinta functions in linker map")
    starts = sorted(objects)
    # MSVC also inlines CPU-dispatched wmemchr/wmemcmp loops (YMM and
    # vzeroupper). #367 used VEX instructions on ordinary XMM registers,
    # including a VPXOR to initialize a string without a processor check.
    instruction = re.compile(rb"^\s+([0-9A-Fa-f]{16}):\s+(\w+)")
    checked = 0
    failures = []
    with subprocess.Popen([linker, "/dump", "/disasm:nobytes", exe],
                          stdout=subprocess.PIPE) as dump:
        for line in dump.stdout:
            match = instruction.match(line)
            if not match:
                continue
            address, mnemonic = match.groups()
            addr = int(address, 16)
            i = bisect_right(starts, addr)
            if not i or b":" in objects[starts[i-1]]:
                continue
            checked += 1
            if (mnemonic.lower().startswith(b"v") and b"xmm" in line.lower()
                    and b"ymm" not in line.lower() and len(failures) < 10):
                failures.append((objects[starts[i-1]] + b" " + line.strip()).decode("ascii"))
    if dump.returncode or not checked:
        sys.exit("Cannot disassemble Tinta code")
    print(f"Checked {checked} instructions in application code")
    if failures:
        sys.exit("Unexpected vector instructions in baseline build:\n" + "\n".join(failures))


if __name__ == "__main__":
    check(Path(sys.argv[1]))
