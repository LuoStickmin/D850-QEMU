# M2 re-run (2026-11-28, correct base `0x10020000`)

> This is **runtime evidence**: QEMU 11.1.0 with the `nikon-d850` overlay was
> built from source inside WSL2 (Ubuntu 22.04 base rootfs, no admin rights, no
> Microsoft Store) and used to re-run the real reset and the assisted init.
> The results support the base correction in
> [bootrom-base.en.md](bootrom-base.en.md) and **retract** the 0.1.7/0.1.8
> "EXPEED custom cp1 must be modelled" conclusion.

## 1. Environment

| Item | Value |
| --- | --- |
| QEMU | 11.1.0, built from source on this host (`arm-softmmu`, 98 MB `qemu-system-arm`, `-M help` lists `nikon-d850`) |
| Host | Windows 10 21H2 19044 (stripped) + WSL2 Ubuntu 22.04.5, gcc 11.4 |
| Target | `arm-softmmu`, TCG, 2 cores |

## 2. Re-run commands

```sh
# rebuild the bootrom (segments 1+2+3, includes the 0x4007C3B8 table)
python3 tools/rebuild_bootrom.py "$FW/b1330_131.bin" \
  --out runs/bootrom_seg3.bin --size 0xE8474

# A. assisted init: correct base and correct entry
python3 tools/run.py --payload "$FW/b1330_131.bin" --init \
  --bootrom runs/bootrom_seg3.bin --boot-tables \
  --timeout 5 --out runs/m2-init-base20000 --trace in_asm

# B. real reset: past the MIDR gate
python3 tools/run.py --payload "$FW/b1330_131.bin" \
  --cpu-extra midr=0x410FC0F4 --smp 2 \
  --bootrom runs/bootrom_seg3.bin \
  --timeout 30 --out runs/m2-realreset-seg3-30s --trace in_asm
```

## 3. Result A: assisted init at `0x1037CE30`

```text
status=timeout  entry=0x1037CE30  exit=0  uart=0B  mmio_events=515
exceptions: undef=0 svc=0 prefetch_abort=0 data_abort=0 irq=0 fiq=0
```

- reaches `0x40028FF8` (the stage-2 hand-off) ✓
- **executes `0x10235618` with no undef** ✓ — with the old base
  (`0x10000000`) those bytes are `44 fc 00 21` (cp1) and produced 4167
  recursive undefs; with the correct base the literal points at file
  `0x215618`, a Thumb function entry (`mov.w r2,#0; push {lr}`).
- afterwards it loops at `0x40002644/0x4000264a`, writing zero bytes to
  `0xC0112088...` (clearing RAM/a work area, not console output), and does not
  leave that loop within 5 s; a 10 s re-run on 2026-11-29 continues to the boot
  monitor at `0x40002302` (same single `DFAR=0xC` data abort, 0 undef).

**Conclusion: the 0.1.7/0.1.8 "the EXPEED custom cp1 must be modelled" claim
is withdrawn** — that undef was an artifact of `payload-base=0x10000000`.

## 4. Result B: real reset at `0x1037CBA8` (30 s)

```text
status=timeout  entry=0x1037CBA8  exit=0  uart=0B  mmio_events=16 (7 unique)
exceptions: data_abort=1, all others 0
```

- passes the MIDR gate: execution continues past `0x1037CC0C` and writes
  registers such as `[0x512D0000]`;
- enters `0x40028FF8` ✓ (`IN: 0x40028ff8`, `OBJD-T: 0060a0e3b08f10ee`);
- finally sits in the boot monitor's input loop: PC
  `0x40002302/0x4000231a/0x4000231c`, via `0x40002104` and
  `0x40001EB2/ED6`;
- the only exception is `Taking exception 4 [Data Abort] ... DFAR=0xc`,
  after which it resumes from `0x10020010` (the vector table) — the same
  non-fatal "1 data abort, DFAR=0xC" recorded in 0.2.9.

In other words: **real reset → stage-2 → boot ROM → boot-monitor command loop**
works with the correct base.

### 4.1 Re-verification (2026-11-29)

Same command, same `qemu-system-arm`, run again:

| Run | Time | Exceptions | MMIO | Key PCs |
| --- | --- | --- | --- | --- |
| A `--init 0x1037CE30` | 10 s | undef=0, data_abort=1 (`DFAR=0xC`) | 527 | `0x40028FF8`, `0x10235618`, `0x400034B8`, `0x4000094C`, ending at `0x40002302` |
| B real reset | 30 s | undef=0, data_abort=1 (`DFAR=0xC`) | 16 (7 unique) | `0x40028FF8` → `0x40002302` |

Both runs reproduce the same conclusion: **no undef, and the real reset reaches
the boot monitor**.

## 5. Result C: shell table and service slot

- In the rebuilt bootrom, `0x4007C3B8 = {0x117A01F0 "Help", 0x117A01EC "H",
  0x40001FD3}` and terminates with name=0 at `+0xC`; `0x4007C5D0` is 0
  (a runtime slot).
- Neither run executed the shell parser `0x40001F38` (there is no console
  input), so the table itself was not exercised at runtime; its static
  contents and the segment-3 mapping are confirmed.
- A bare `--entry 0x40004400` cold jump (experiment C1) runs off into
  `0x4090E4xx`, which shows that the 0.3.1 cold jump must enter from the
  patched shell loop as it did then; the "service slot `0x4007C5D0` is 0"
  finding is unchanged.

## 6. Still open

- make the shell actually parse a command (needs a console input model, or r0
  preset to a command string at the entry);
- find who writes `[0x4007C5D0]` after init;
- natural power-on (mask ROM/PSRAM/PMIC sequencing).
