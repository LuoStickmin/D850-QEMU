# Console attempt: object and service stub in place, the guest still ignores them (2026-11-29)

> This page records an **unfinished** attempt so it does not get repeated.
> Result: the `console=on` machine-side plumbing is installed and self-tests
> fine, but the guest's `putc`/`getc` never read the literals we patch. The
> working hypothesis is that the guest executes a **second copy of the window
> in DRAM** (VA→PA is not identity).

## 1. Goal and ABI

The `watch` round established that `putc 0x40001EDC` / `getc 0x40001EB2` read
`[0x4007C3D0]` (console object) and then go through `0x40028708` (write) /
`0x400286D0` (read), which take the device routine from `[0x4007C5D0]`. Both
wrappers build this structure:

```text
r0 = &{handle, len, buf, consumed_ptr}
r1 = 0x80840400 (write) / 0x80830400 (read)
r2 = caller LR
return r0 = 0 on success; consumed_ptr receives the byte count
```

So fabricating the object and the stub should bypass the missing registration.

## 2. What was done (`console=on`)

- object `0x400F0100 = {0x100, 1, 0, 0}` (`[+4]` is the handle, must be non-zero);
- pointer slot `0x400F0300 = object`, `0x400F0304 = stub`;
- ARM stub at `0x400F0000` (assembled with `arm-none-eabi-as`, 128 B) that
  implements the ABI: write `len` bytes to TX or fetch one byte from RX, store
  the count in `consumed`, return 0;
- TX/RX registers `0x400F0200/04/08` (MMIO, wired to the serial chardev and a
  bounded input buffer);
- literals repointed: `0x40001F28` (object), `0x40028704/3C` (service slot);
- input from `console-input` (`Help\n`), output to `-serial file:...uart.log`.

One real bug was fixed on the way: the bootrom used to be loaded with
`rom_add_blob_fixed`, which writes at reset and would overwrite the init-time
patches; it now `memcpy`s into RAM at machine init.

## 3. Results

| Check | Result |
| --- | --- |
| machine-side self-test (host read of `0x4007C3D0`) | ✅ `0x400f0100` |
| object/stub/input installed | ✅ `console object 0x400f0100, stub 0x400f0000, 5 input bytes` |
| guest TBs translated | ✅ `0x40001eb2`, `0x40001edc`, `0x400021ee`, `0x40002302` |
| guest reads `0x4007C3D0` through the page overlay | ❌ only the self-test hit the callback |
| poison `0x40001F28 = 0xDEADBEE0` | ❌ the guest never reads it (no `0xdeadbee0` access) |
| stub `0x400F0000` | ❌ never executed |
| `uart.log` | ❌ still one byte `0x04` (from another debug path) |

## 4. Hypothesis: the guest runs a DRAM copy of the window

M1's evidence is that the payload's TTBR1 maps `0x40000000..` to physical
`0x80000000`. If the real-reset page tables do the same, then:

- instruction fetch `VA 0x40002302` → `PA 0x80002302`;
- data read `VA 0x4007C3D0` → `PA 0x8007C3D0`;
- every patch we make at `PA 0x4000xxxx` (bootrom RAM) is invisible.

That also explains the write-watch anomaly: the assisted path caught 182 writes
(it really wrote `PA 0x4007C000`), while the real reset caught **zero** — most
likely not "nobody wrote" but "wrote `PA 0x8007Cxxx`". **The "zero writes"
conclusion in `d850-watch.en.md` §4 needs that caveat.**

## 5. One build decides it

Write the same poison to both places and see which one is read:

```text
PA 0x40001F28  -> 0xDEADBEE0     (bootrom RAM, tried: no hit)
PA 0x80001F28  -> 0xDEADBEE0     (DRAM copy)
```

- a hit at `0x80001F28` confirms the DRAM copy; move the object/stub/slot to
  `0x800F0000` and watch `0x8007C000` instead;
- no hit at either → read TTBR0/TTBR1/TTBCR (the `D850DBG` hook can be reused)
  and resolve the real PA from the tables.

## 6. Reproduce

```sh
cd /path/to/D850-QEMU
printf 'Help\n' > runs/console/in.txt
$QEMU -M nikon-d850,payload-base=0x10020000,entry=0x1037cba8,\
flash-size=0x2000000,bootrom=runs/bootrom_seg3.bin,console=on,\
console-input=runs/console/in.txt \
  -cpu cortex-a15,midr=0x410FC0F4 -m 128M -smp 2 -display none -monitor none \
  -serial file:runs/console/uart.log -D runs/console/qemu.log \
  -d in_asm,int,guest_errors -no-reboot -nic none \
  -kernel "$FW/b1330_131.bin"
```

Watch for the `console self-test` / `console object` lines in
`runs/console/qemu.err`, a `\nTM> ` prompt in `uart.log`, and `d850-con: tx`
lines in `qemu.log`.
