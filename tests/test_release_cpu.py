"""Check the two MSVC switch layouts seen when releasing Tinta 4.3 (#367)."""
import unittest

from check_release_cpu import switch_ranges


BASE = 0x140000000


def ranges(table, entries, compact=False, jump="rcx"):
    # The destinations are instruction boundaries before the table. Include
    # a real AVX instruction there to make sure it remains outside the range.
    targets = sorted(set(entries))
    start = targets[0] - 64
    lines = [(start, "lea rdx,[0000000140000000h]")]
    if compact:
        lines.append((start + 7, "movzx eax,byte ptr [rdx+rax+000000000021C674h]"))
    lines.extend([
        (start + 15, f"mov ecx,dword ptr [rdx+rax*4+{table:016X}h]"),
        (start + 22, "add rcx,rdx"),
        (start + 25, "jmp " + jump),
        (start + 27, "vpxor xmm0,xmm0,xmm0"),
    ])
    lines.extend((target, "nop") for target in targets)
    listing = "\n".join(f"  {BASE + pc:016X}: {text}" for pc, text in lines).encode()
    return list(switch_ranges(BASE + start, BASE + table + 128, BASE, listing,
                              lambda *_: [*entries, 0xCCCCCCCC, 0xC0EFF9C5]))


class SwitchTests(unittest.TestCase):
    def test_renderer(self):
        # C5 F8 16 00 is decoded as vmovhps if read as code.
        table = 0x172A20
        entries = [0x16F8C5, 0x16FA2F, 0x1724DF, 0x1724DF]
        self.assertEqual(ranges(table, entries), [(BASE + table, BASE + table + 16)])

    def test_editor(self):
        # 42 C4 21 00 58 C4 straddles two entries and looks like vaddps.
        table = 0x21C660
        entries = [0x21C484, 0x21C442, 0x21C458, 0x21C46E, 0x21C49D]
        self.assertEqual(ranges(table, entries, compact=True),
                         [(BASE + table, BASE + table + 20)])

    def test_unverified_data_is_not_excluded(self):
        self.assertEqual(ranges(0x2000, [0x1810, 0x1820]), [])
        self.assertEqual(ranges(0x2000, [0x1810, 0x1820, 0x1830], jump="rbx"), [])
        self.assertEqual(ranges(0x2000, [0x1810, 0x1820, 0x2020]), [])


if __name__ == "__main__":
    unittest.main()
