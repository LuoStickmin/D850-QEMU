# Allocator chain and free-block layout (2026-12-06)

> Follow-up to `D850_P0_分配链结论.md`. This page records the heap setup, the
> allocator internals and the **verified free-block node layout**, plus one
> successful "inject a free block -> alloc returns a block -> boot continues"
> experiment.
>
> **2026-12-14 correction**: the later "0x1FF0 request" noted at the end of
> §5 is context-unconfirmed; the allocator head read has r7=`0xD3`, not
> `0x1FF0`. See [heap-fixture.md](heap-fixture.md) §7.11. This page is kept
> as the historical trace.

## 1. Trigger chain (recap)

```text
0x400040FA  bl 0x4001402C        ; device/image open
0x400040FE/0x40004100: cmp r0,#0 ; <=0 -> print + 0x4002C814 (monitor)
0x400141A6  bl 0x40017EB0        ; alloc(0x2FF0)
0x400141AA  ldr r4,=0xFFDF0000
0x400141B0  beq  0x400143D2      ; alloc==0 -> open returns 0xFFDF0000
```

## 2. Heap setup (confirmed correct)

- `0x40004328` copies start/end from a descriptor into `0x4007C564/568`
  (measured start=0x400E96CC, end=0x42400000)
- the pool check at `0x40017ECC` sees `end > start` and passes
- `0x40017EF4-40017F16` turns the pool into a **2 KiB page pool**
  - `pages = (end - align2k(start)) / 0x800` (~17000 pages)
  - descriptor `0x400E9FF4`: `[+0]=pages [+4]=pages [+0xC]=page area`
  - `0x40017F16` sets the bump cursor to end (by design)
- heap descriptor at `0x400EA050`; bin heads at `0x400EA060` (small) and
  `0x400EA064` (large)
- `0x40018F86` initialises the bins to **self-linked empty** (at `0x40018FC6`)

> So space is plentiful; the boot simply never links the page-pool blocks into
> the bins, hence the empty list and alloc returning 0.

## 3. Allocator internals (`0x400189F4`)

```text
entry: r0 = size, r1 = 0x400EA050 (heap descriptor)
r6 = 0x4007C630 (function vector 0x400097A0/A4/AC/B0)
r8 = 0x42400000

40018A24  cmp.w r5, r2, lsr #2   ; small/large split
40018A2A  ldr   r3, [r0, #4]     ; large bin head
40018A2E  cmp   r3, r1           ; == sentinel -> empty -> return 0
40018A32  ldr   r0, [r3, #-8]    ; block end
40018A36  subs  r0, r0, r3       ; block size
40018A38  cmp   r0, r5
40018A3A  bhi   0x40018A40       ; bigger -> next
40018A3C  bhs   0x40018A64       ; equal -> take
40018A40  ldr   r3, [r3, #4]     ; next (large list walks +4)
```

Take (`0x40018A64`):

```text
40018A68  ldr  ip,[r3,#8]        ; tree next
40018A6C  add  r0,r3,#8
40018A70  cmp  ip,r0
40018A72  beq  0x40018AB6        ; self -> no tree next
40018A74  ldr  r1,[r3,#0xC]      ; tree prev
40018A76  str  ip,[r1]
...
40018AB6  ldr  r1,[r3]           ; bin next
40018ABA  cmp  r1,r0
40018ABC  beq  0x40018AC8        ; self -> no bin next
...
40018AC8  sub.w r0,r3,#8
40018AD0  bl   0x40019046        ; split
```

## 4. Free-block node layout (**verified**)

```text
[node-8]   block end address
[node+0]   bin next   (self = none)
[node+4]   bin prev / sentinel (0x400EA060)
[node+8]   tree next  (self = node+8)
[node+0xC] tree prev
```

## 5. Successful experiment (gdb injection)

Injected before `0x400141A6` (node at `0x400EB000`, inside the mapped heap area):

```text
[0x400EA064] = 0x400EB000
[0x400EB000] = 0x400EB000
[0x400EB004] = 0x400EA060
[0x400EB008] = 0x400EB008
[0x400EB00C] = 0x400EB008
[0x400EAFF8] = 0x400EC000        ; end = node + 0x1000
```

Result:

```text
ALLOC RETURN: r0 = 0x400EB000    ok
then 0x400141A6 was hit again (r0 = 0x1FF0) -> the boot asked for the next block
```

So the layout is right and, once the alloc succeeds, the boot continues past
`0x4001402C`.

## 6. Next steps

1. Turn the injection into a one-shot machine fixture (e.g. make `0x400EA064`
   a read-triggered MMIO that returns the node and prepares its fields on the
   first read), then run 150 s and check whether `0x40004102` is reached;
2. or find the real "page pool -> bin" function and supply the missing call;
3. note: the node must live in a **mapped** heap area (`0x400F0000` did not take
   gdb writes, so it is unmapped; `0x400EB000` works).
