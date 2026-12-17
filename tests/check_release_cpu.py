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


def switch_ranges(start, end, image_base, disassembly, read_words):
    """Recognize MSVC x64 switch destinations embedded in the code section.

    LINK disassembles the entire section, including arrays of 32-bit image
    offsets after a function. Require a dispatch through the array and
    verify its entries point back to instructions in the same function.
    """
    lines = re.findall(rb"(?m)^[ \t]*([0-9A-Fa-f]{16}):[ \t]+([^\r\n]+)", disassembly)
    boundaries = {int(address, 16) for address, _ in lines}
    code = [b" ".join(line.lower().split()) for _, line in lines]
    for i, line in enumerate(code):
        load = re.fullmatch(rb"mov (\w+),dword ptr \[(\w+)\+\w+\*4\+([0-9a-f]+)h\]", line)
        if not load or i < 1 or i + 2 >= len(code):
            continue
        dest, base, offset = load.groups()
        # mov ecx,[base+index*4+table] / add rcx,base / jmp rcx.
        # A compact switch can translate the index with MOVZX first.
        reg = b"r" + dest[1:] if dest.startswith(b"e") else dest.removesuffix(b"d")
        lea = i - 1
        if code[lea].startswith(b"movzx "):
            lea -= 1
        if (lea < 0 or code[lea] != b"lea %s,[%016xh]" % (base, image_base)
                or code[i + 1] != b"add %s,%s" % (reg, base)
                or code[i + 2] != b"jmp " + reg):
            continue
        table = image_base + int(offset, 16)
        if not int(lines[i + 2][0], 16) < table < end or table % 4:
            continue
        limit = table
        for word in read_words(table, end):
            target = image_base + word
            if not start <= target < table or target not in boundaries:
                break
            limit += 4
        if limit - table >= 12:
            yield table, limit


def inspect_function(linker, exe, start, end, image_base):
    def dump(mode, begin, stop):
        return subprocess.check_output(
            [linker, "/dump", mode, f"/range:0x{begin:X},0x{stop - 1:X}", exe])

    def words(table, stop):
        cursor = table
        for row in dump("/rawdata:4", table, stop).splitlines():
            fields = row.split()
            if not fields or fields[0] != b"%016X:" % cursor:
                continue
            for field in fields[1:5]:
                if not re.fullmatch(rb"[0-9A-Fa-f]{8}", field) or cursor + 4 > stop:
                    return
                yield int(field, 16)
                cursor += 4

    listing = dump("/disasm:nobytes", start, end)
    return list(switch_ranges(start, end, image_base, listing, words))


def check(build):
    exe = build / "Release" / "tinta.exe"
    cache = (build / "CMakeCache.txt").read_text(encoding="utf-8")
    linker = re.search(r"^CMAKE_LINKER:FILEPATH=(.+)$", cache, re.M)[1]
    objects = {}
    symbol = re.compile(rb"^\s+\w+:\w+\s+\S+\s+([0-9a-fA-F]{16}) f\s+(?:i\s+)?(\S+\.obj)$")
    link_map = exe.with_suffix(".map").read_bytes()
    base = re.search(rb"Preferred load address is ([0-9a-fA-F]+)", link_map)
    image_base = int(base[1], 16) if base else None
    for line in link_map.splitlines():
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
    tables = {}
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
                # Only inspect suspect functions. An unrecognized layout,
                # missing bound or malformed table must still fail the check.
                if image_base and i < len(starts):
                    if i not in tables:
                        tables[i] = inspect_function(linker, exe, starts[i-1], starts[i], image_base)
                    if any(lo <= addr < hi for lo, hi in tables[i]):
                        print("Verified switch table data:", line.strip().decode("ascii"))
                        continue
                failures.append((objects[starts[i-1]] + b" " + line.strip()).decode("ascii"))
    if dump.returncode or not checked:
        sys.exit("Cannot disassemble Tinta code")
    print(f"Checked {checked} instructions in application code")
    if failures:
        sys.exit("Unexpected vector instructions in baseline build:\n" + "\n".join(failures))


if __name__ == "__main__":
    check(Path(sys.argv[1]))
