# service 0x28: the marker is zeroed by a later allocation (2026-12-26)

> Probe run on 1.1.47 (bea2a52), `D850_HEAP_FIXTURE=1 D850_SERVICE_ACK=1`,
> `-smp 2`, `midr=0x410FC0F4`, `bootrom=runs/bootrom_seg3.bin`.

## 1. At the check point (0x40012FCE) the 0x28 entry has no marker

Four hits. First three are other entries; the fourth is the 0x28 entry:

```text
hit 1  r4=0x400F70B0  [r4+4]=0x103A49F0
hit 2  r4=0x400F6EB0  [r4+4]=0x103A49F0
hit 3  r4=0x400F6E70  [r4+4]=0x103A49F0
hit 4  r4=0x400F7670  [r4+4]=0x00000000   <-- service 0x28, check fails (r5 = r7 = 0xFFD70000)
```

- table base `[0x4007C6F0]=0x400F6CB0`
- header `0x4007C6E8: count=0x78, 0x10, base=0x400F6CB0, end=0x400F8AB0`
- `[0x400F7674] = 0` at check time (the fixed entry printed by 1.1.45 must have been a different moment).

## 2. The table init DOES write the marker

`0x40012D20` loop (i = 0..0x77, stride 0x40) writes the marker `r4=0x103A49F0`
to `[r2+4]` (`0x40012D46 stm`).

```text
LOOP i=0..0x77
MARK r2=0x400F7670 r4=0x103A49F0     <-- the 0x28 entry gets the marker
```

## 3. Then a zero-after-alloc wipes it

VA watch on `0x400F7674`:

```text
WVA pc=0x40012D48 val=0x103A49F0      (the init)
WVA pc=0x1023562C val=0x00000000      (the wipe)
```

`0x10235618` is the payload zero-fill routine (`r0=dest, r1=len`; it always
writes 0 — `mov.w r2,#0` inside).  Breakpoint at its entry, with the correct
condition on `r1`:

```text
ZSTORE r0=0x400F7660 r1=0xD0 savedlr=0x40018F01
```

Caller context (`0x40018EF2..0x40018F02`):

```asm
40018EF2  bl   0x400189F4     ; alloc()
40018EF6  movs r4,r0
40018EF8  itt  ne
40018EFA  movne r1,r5        ; len = requested size
40018EFC  blxne 0x400179A0   ; -> 0x10235618 zero-fill
40018F00  mov  r0,r4
40018F02  pop  {r4,r5,r6,pc}
```

So an allocation of 0xD0 bytes returned **0x400F7660**, and the allocator's
own zero-after-alloc cleared 0x400F7660..0x400F7730 (r1 = 0xD0) — which
includes the 0x400F7674 marker.

## 4. Why that address: the heap fixture overlaps the service table

`d850_heap_fixture_next()` served nodes at `0x400EB000 + i*0x4000`:

```text
i=0 0x400EB000 (..0x400EF000)
i=1 0x400EF000 (..0x400F3000)
i=2 0x400F3000 (..0x400F7000)   <-- covers the table start 0x400F6CB0
i=3 0x400F7000 (..0x400FB000)   <-- covers the entry 0x400F7670
```

The service table is `0x400F6CB0..0x400F8AB0` (120 x 0x40).  The block
0x400F7660 lies inside the i=3 fixture node.

## 5. Relocating the nodes is not enough

Changed `d850_heap_fixture_next()` to skip the table (`i>=2 -> 0x400F9000 +
(i-2)*0x4000`).  Rebuilt, rerun:

```text
heap fixture serve 0x400eb000
heap fixture serve 0x400ef000          (only two nodes served)
...
heap small head write value=0x400f6440 ... 0x400f7650 0x400f7748
WVA pc=0x40012D48 val=0x103A49F0
WVA pc=0x1023562C val=0
```

The guest's own small-bin head still walks into 0x400F6xxx..0x400F7xxx
(0x400F6440, 0x400F7460, 0x400F75F0, 0x400F7638, 0x400F7650, 0x400F7748) and
the same 0xD0 allocation zeroes the entry again.  So the fixture address is
only one source: the allocator (split remainder / page pool) still reaches
the service table range.

## 6. Conclusion

- the check is not wrong: the marker really is written and then zeroed;
- the zeroing is an ordinary "alloc then zero" (0x40018EFC) for 0xD0 bytes at
  0x400F7660, overlapping the service table;
- the root conflict is that the guest heap (fixture + page pool splitting)
  and the service table `0x400F6CB0..0x400F8AB0` share the same addresses;
- next: keep the heap out of the table range for the whole boot (e.g. reserve
  /relocate the table, or make the allocator not hand out that span), not
  just move the fixture nodes.
