# service 0x28: the entry marker is zeroed by a later allocation (2026-12-26)

> Run on 1.1.47 (bea2a52): `D850_HEAP_FIXTURE=1 D850_SERVICE_ACK=1`,
> `-smp 2`, `midr=0x410FC0F4`, `bootrom=runs/bootrom_seg3.bin`.

## 1. At the check point (0x40012FCE) the 0x28 entry has no marker

```text
hit 1  r4=0x400F70B0  [r4+4]=0x103A49F0
hit 2  r4=0x400F6EB0  [r4+4]=0x103A49F0
hit 3  r4=0x400F6E70  [r4+4]=0x103A49F0
hit 4  r4=0x400F7670  [r4+4]=0x00000000   <-- service 0x28, check fails
```

Table base `[0x4007C6F0]=0x400F6CB0`; header at 0x4007C6E8:
count=0x78, 0x10, base=0x400F6CB0, end=0x400F8AB0.

## 2. The table init writes the marker

The loop at 0x40012D20 (i = 0..0x77, stride 0x40) writes 0x103A49F0 to
`[entry+4]`; a breakpoint at 0x40012D46 saw `r2=0x400F7670, r4=0x103A49F0`.

## 3. A zero-after-alloc wipes it

VA watch on 0x400F7674:

```text
WVA pc=0x40012D48 val=0x103A49F0     (init)
WVA pc=0x1023562C val=0x00000000     (wipe)
```

0x10235618 is the payload zero-fill (r0=dest, r1=len, always 0):

```text
ZSTORE r0=0x400F7660 r1=0xD0 savedlr=0x40018F01
```

Caller (0x40018EF2..0x40018F02): `bl 0x400189F4` (alloc) → `movne r1,r5` →
`blxne 0x400179A0` (zero-fill).  So a 0xD0-byte allocation returned
0x400F7660 and the zero-fill cleared 0x400F7660..0x400F7730, including the
marker at 0x400F7674.

## 4. Why: the heap fixture overlaps the service table

`d850_heap_fixture_next()` served nodes at `0x400EB000 + i*0x4000`:

```text
i=2 0x400F3000..0x400F7000   covers table start 0x400F6CB0
i=3 0x400F7000..0x400FB000   covers entry 0x400F7670
```

The service table is 0x400F6CB0..0x400F8AB0 (120 x 0x40).

## 5. Relocating the nodes alone is not enough

Skipped the table (i>=2 -> 0x400F9000 + (i-2)*0x4000).  Only two nodes are
served (0x400EB000, 0x400EF000) but the guest's small-bin head still walks
through 0x400F6440 ... 0x400F7650 0x400F7748, and the same 0xD0 alloc zeroes
the entry again (same watch result).

## 6. Conclusion

The marker is written, then wiped by an ordinary alloc-then-zero for 0xD0
bytes at 0x400F7660 because the guest heap and the service table share the
same address range.  Moving the fixture nodes is not enough: the allocator's
split remainder / page pool still reaches 0x400F6xxx..0x400F7xxx.  Next: keep
the heap out of 0x400F6CB0..0x400F8AB0 for the whole boot (reserve or
relocate the table).
