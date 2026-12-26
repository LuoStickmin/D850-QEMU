# service 0x28: sticky marker passes the check; next error is 0xFFD60000 (2026-12-26)

> Probe on 1.1.47 + local fixture changes.  env: `D850_HEAP_FIXTURE=1
> D850_SERVICE_ACK=1 D850_SVC_STICKY=1 D850_POOL_END=0x40720000
> D850_POOL_CURSOR=0x400E9000`, `-smp 2`, `midr=0x410FC0F4`.

## 1. What was tried

- `D850_SVC_RELOC`: patch the table-base literal 0x40013064 -> 0x40140000
  (dram8000 + bootrom RAM).  dram-only patch had no effect (guest reads the
  bootrom RAM at 0x40000000); patching the bootrom too changed the failure to
  the old `DFAR=0x8` pool path.  Abandoned.
- `D850_SVC_STICKY`: 4-byte MMIO at PA 0x800F7674.  Reads come from DRAM;
  a zero write (the zero-fill 0x10235618 that allocates over 0x400F7660) is
  ignored and the marker stays 0x103A49F0.

## 2. Result with the sticky marker

gdb, breakpoints on the check 0x40012FCE:

```text
CHECK r4=400f70b0 f4=103a49f0
CHECK r4=400f6eb0 f4=103a49f0
CHECK r4=400f6e70 f4=103a49f0
CHECK r4=400f7670 f4=103a49f0     <- service 0x28 entry now has the marker
== AFTER-HANDLER r0=4007c6fc r5=0
== DISP-RETURN r5=0  (x4)
```

So the 0x28 check passes and the dispatcher returns 0 (success) — the handler
at [0x103A49B0]=0x40012BA3 was called.

## 3. Still fails, now with 0xFFD60000

```text
AT444A r0=ffd60000 lr=10021ab1
```

0x4000444A is `cmp r0,#0` after `bl 0x40018988` (start_system stage 0x35,
0x40004440..0x4000444C).  r0 < 0 -> 0x4000444E prints `!ERROR! start_system`
-> monitor.  Before the sticky fix this was 0xFFD70000; now it is 0xFFD60000.

The caller is payload code around 0x10021A94:

```asm
10021A8E  movs r1,#0x28
10021A94  blx  0x101E2074      ; service call, now returns 0
10021A98  movs r4,r0
10021A9A  bne   0x10021AA8
10021A9C  ldr   r0,[sp,#4]
10021A9E  str   r5,[r0]
10021AA0  blx  0x1038B218
10021AA4  movs r4,r0
10021AA6  beq   0x10021AB2
...
10021AB2  bl   0x1002606A
```

## 4. Next

Trace 0x10021A9C.. (0x1038B218 / 0x1002606A) to see which call returns
0xFFD60000.  This is now the only failure left before start_system completes.


## 5. Follow-up: the 0xFFD60000 comes from the second dispatcher 0x40011AEE

The payload call at 0x10021A94 (blx 0x101E2074 -> ARM veneer -> 0x40011AEE,
r0=1, r1=0x28, r2=sp+4) returns 0xFFD60000.

At 0x40011B36 (after l 0x40021670):

`	ext
AT-B14 r0=1 r1=28
AT-B36 r0=0 r4=400f7670 f4=103a4970 r1=80
0x400f7670: 0x00000800 0x103a4970 0x20000000 0x00001555
`

0x40011B36: cmp r0,#0; itte ne; ldrne r0,[r4,#4]; cmpne r0,#0;
ldreq r7,=0xFFD60000; beq 0x40011B60 -> error because r0 (the bitmap test)
is 0.

0x40021670 is a bit test: r0 = bitmap pointer, r1 = bit index; returns
(byte[r0 + (r1>>3)] & (0x80 >> (r1&7))).  Here r1 = sb = r0(entry)-1 = 0,
r0 = [r7+4] with r7 = [0x40011C90] = 0x4007C6CC.

So the second dispatcher rejects class 1 bit 0: the permission bitmap at
[0x4007C6D0] does not have bit 0 set at this moment.  Next: dump
[0x4007C6CC]/[0x4007C6D0] and the bitmap bytes; find who should set it.
