# Write watch on the boot-monitor control block: `0x4007C3B8` / `0x4007C3D0` / `0x4007C5D0`

> 2026-11-29. Goal: find **who** fills these three locations at run time — the
> shell table `0x4007C3B8`, the console object `0x4007C3D0` and the service
> dispatch slot `0x4007C5D0`. All three live in RAM inside the 7 MiB
> `--bootrom` window, so the unmodelled-access probe cannot see them. The
> machine therefore grew a `watch=on` option: the `0x4007C000..0x4007CFFF`
> page is served by an MMIO overlay that forwards to the same RAM and logs
> every write with its PC.

## 1. Why these three

```asm
; putc 0x40001EDC                ; getc 0x40001EB2
0x40001EDE  ldr r0, =0x4007C3D0   0x40001EB6  ldr r0, =0x4007C3D0
0x40001EE2  ldr r0, [r0]          0x40001EB8  ldr r0, [r0]
0x40001EE4  cmp r0, #0            0x40001EBA  cmp r0, #0
0x40001EEC  beq -> return -1      0x40001EC2  beq -> return -1
0x40001EFC  blx 0x40028708        0x40001EC8  bl  0x40001BB6
```

`0x40028708` (write) and `0x400286D0` (read) then take the real device routine
from `[0x4007C5D0]`:

```asm
0x40028714  ldr r3, =0x4007C5D0
0x40028724  ldr r3, [r3]
0x40028728  blx r3            ; r0 = {handle,len,buf,consumed}, r1 = 0x80840400
```

In the image `[0x4007C3D0] = 0` and `[0x4007C5D0] = 0`, so putc/getc always
return -1 and the shell spins at `0x40002302` — the tail PC of every run, and
the reason `uart=0B`.

## 2. The probe (`qemu/nikon-d850-lab.c`)

- new machine option `watch=on`;
- a 4 KiB `MemoryRegionOps` at `0x4007C000` that forwards reads and writes to
  the bootrom RAM (`memory_region_get_ram_ptr` + offset) and, on writes, logs:

  ```text
  d850-watch: pc=0x........ wr addr=0x4007c... size=N value=0x........  [<-- hot]
  ```

- `hot` marks the three locations above; the rom loader's fill at reset
  (pc=0) is not logged.

## 3. Validating the probe

Assisted init (`--init`, entry `0x1037CE30`, 8 s):

```text
d850-watch: pc=0x1037d60c wr addr=0x4007c2e0 size=4 value=0x00000010
d850-watch: pc=0x1037d61c wr addr=0x4007c2e4 size=4 value=0x00000001
d850-watch: pc=0x4002909c wr addr=0x4007c348 size=4 value=0x00711880
d850-watch: pc=0x4000095e wr addr=0x4007c34c size=4 value=0x103a3f70
d850-watch: pc=0x10235628 wr addr=0x4007c000 size=4 value=0x00000000   (zero-fill of 0x4007C000..)
...
```

182 lines in total. The first two are exactly the documented init writes
`0x4007C2E0=0x10`, `0x4007C2E4=1`, so the probe works both before and after
the MMU is enabled.

## 4. Result: the real reset writes this page **zero** times in 30 s

```text
-M nikon-d850,payload-base=0x10020000,entry=0x1037cba8,...,bootrom=runs/bootrom_seg3.bin,watch=on
-cpu cortex-a15,midr=0x410FC0F4 -smp 2
qemu-system-arm: info: nikon-d850: watching writes in 0x4007c000..0x4007d000
d850-watch lines: 0
```

The same run does reach `0x40028FF8` and the boot monitor at `0x40002302`
(see [m2-rerun.en.md](m2-rerun.en.md)), so this is not "it never got there".

In other words: **the shell table, the console object and the service slot are
pure static data; the code we execute never fills them.**

> ⚠️ Added 2026-11-29: this "zero writes" result may be an artifact of the
> **VA→PA mapping** — if the guest reads/writes a DRAM copy of the window
> (`0x40000000 → 0x80000000`), the writes land at `0x8007Cxxx` and are missed
> here. See [console-attempt.en.md](console-attempt.en.md). The assisted init
only writes `0x4007C2E0/4`, `0x4007C348/34C` and zero-fills `0x4007C000..0x4007C0B4`
(PC `0x10235628/2C`) — never those three slots.

## 5. Static cross-check: where the registration is and why it did not run

- `[0x4007C3D0]` has only two references in the window: `0x40001F28` (the putc
  literal) and `0x40000A5C` (another literal pool). The code using that literal
  is at `0x400009A2`:

  ```asm
  0x400009A2  ldr r0, =0x4007C3D0
  0x400009A4  str r4, [r0]          ; register the console object
  ```

  It is part of the `0x4000094C` function. The assisted path turns away at
  `0x4000097C` (`blx 0x400179A8` → `0x10235618`) and never reaches it; the
  real-reset trace contains `0x40000998`, but the write probe recorded nothing,
  so `0x400009A4` really did not execute (or took another edge).
- `[0x4007C5D0]` has **72** references in the window, concentrated in the
  service stubs at `0x400279B0..` — it is the device-I/O dispatch pointer for
  everything, not just the console.
- `[0x4007C3B8]` has a single reference (the parser at `0x400020F0`), and the
  static table only holds `Help`.

## 6. Conclusion and next step

1. The console is not "missing a printf"; the whole I/O dispatch slot
   `[0x4007C5D0]` is 0. Until it is filled, no prompt, no echo and no `Help`.
2. The registration code exists (`0x400009A4`), but neither of our paths runs
   it. Two options next:
   - **Follow the branch at `0x4000094C`**: find the condition that leads from
     `0x4000097C`/`0x40000998` to `0x400009A4` (probably a device probe or a
     return-value check) and supply it;
   - **Fabricate the objects**: put a `{handle=1}` object in bootrom RAM, point
     `[0x4007C3D0]` at it, and fill `[0x4007C5D0]` with a stub implementing the
     ABI above (r0 = struct pointer, r1 = `0x80840400` or the read opcode,
     return 0 on success) that drives the QEMU chardev. That immediately gives
     a prompt, and lets us feed `Help`.

## 7. Reproduce

```sh
# build (the overlay already has the watch)
cp qemu/nikon-d850-lab.c qemu/nikon-d850-lab.h $QEMU/hw/arm/
ninja -C $QEMU/build qemu-system-arm

# real reset with the write watch
timeout -s INT 30 $QEMU/build/qemu-system-arm \
  -M nikon-d850,payload-base=0x10020000,entry=0x1037cba8,flash-size=0x2000000,\
bootrom=runs/bootrom_seg3.bin,watch=on \
  -cpu cortex-a15,midr=0x410FC0F4 -m 128M -smp 2 -display none -monitor none \
  -serial null -D runs/watch/qemu.log -d in_asm,int,guest_errors \
  -no-reboot -nic none -kernel "$FW/b1330_131.bin"
grep -a d850-watch runs/watch/qemu.log
```

The assisted entry is the same with `entry=0x1037ce30` plus
`bootrom-tables=on,bootrom-arg=0x00708000`.
