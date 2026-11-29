# Base correction: the b1330 payload is based at `0x10020000`, not `0x10000000`

> 2026-11-28. This is a **correction page**: every payload address
> (`0x103xxxxx`, `0x1023xxxx`) written in 0.1.x..0.3.1 is labelled against
> `base=0x10000000` and is therefore **`0x20000` low**. The `0x400xxxxx`
> boot-ROM window addresses are unaffected.
>
> Checked against `b1330_131.bin` (25,671,414 B, sha256
> `97e1da12a91c9b08e7857c38a01090e770b7309407de9a8e9bed2d5a81204003`).
> No QEMU was needed: every item below is a byte in the file or an existing
> log under `runs/`.

## 1. The rule

```text
VA = file + 0x10020000      file = VA − 0x10020000
```

`file 0 = VA 0x10020000`; the file starts with the ARM vector table. Loading
the image at `0x10000000` puts every absolute reference inside the payload
`0x20000` too low relative to the boot ROM.

## 2. Five independent proofs

### 2.1 file 0x0 is the vector table and reset points at a real handler

```text
file 0x00  e59ff018  ldr pc,[pc,#0x18]   -> [0x20] = 0x1037CBA8   reset
file 0x04  e59ff018                      -> [0x24] = 0x4002DFC0   undef
file 0x08  e59ff018                      -> [0x28] = 0x4002E070   svc
file 0x0C  e59ff018                      -> [0x2C] = 0x4002E0E8   pabt
file 0x10  e59ff018                      -> [0x30] = 0x4002E0F8   dabt
file 0x14  e320f000  nop
file 0x18  ea00000d  b
file 0x1C  e59ff018                      -> [0x3C] = 0x4002E12C   fiq
file 0x44  "Ver.1.31"
```

With the correct base, `0x1037CBA8` is file `0x35CBA8`:

```text
0x1037CBA8  ldr pc,[pc,#0x4f0]     ; [0x1037D0A0] = 0x1037CBB0
0x1037CBB0  msr cpsr_fsxc,#0xd3
0x1037CBB4  mov r0,#1
0x1037CBB8  mcr p15,0,r0,c9,c12,5   ; caches/predictor off
...
```

That is a self-consistent cold-reset sequence. The 0.1.0 statement "the reset
word is a boot-service sled, not an entry" read file `0x37CBA8` (a different
stub, `0x20000` away) and **does not hold**.

### 2.2 The VBAR literal points back to file 0

The init's `VBAR = 0x10020000` literal sits at file `0x35D134`. Only with
`base=0x10020000` does it point at the vector table at file 0x0; with
`0x10000000` it points at the Thumb code at file `0x20000` — which is exactly
how 0.2.9 got "the exception vector lands on data and recurses".

### 2.3 Segment records are `{src, dst, len}`

From file `0x35F7A0`, 12 bytes per record:

```text
0x35F7A0  src=0x117AE290 dst=0x40000000 len=0x002F0D8
0x35F7AC  src=0x117DD380 dst=0x4002F100 len=0x0012BA8
0x35F7C4  src=0x1182A0C8 dst=0x4007C2C8 len=0x006C1AC
0x35F7DC  src=0x1182A0C0 dst=0x4007BE40 len=0x0000008
```

`0x117AE290 − 0x10020000 = 0x178E290`, matching the Fenestra live delta. The
0.1.4 ALT build used `0x17AE290` (= `0x117AE290 − 0x10000000`), `0x20000` too
high; 0.1.5 fixed the boot-ROM window but not the payload base.

### 2.4 Shell table name pointers

First entry at `0x4007C3B8` (with segment 3 loaded):

```text
name=0x117A01F0 -> file 0x17801F0 = "Help"
alias=0x117A01EC -> file 0x17801EC = "H"
handler=0x40001FD3
```

With `0x10000000` these decode to an empty string, `"_H"` and instruction
bytes respectively.

### 2.5 The ARM→Thumb veneer target

Boot-ROM veneer `0x400179A8` (`ldr pc,[pc,#-4]`, literal `0x10235619`). With
the correct base its target `0x10235618` is file `0x215618`, immediately
preceded by `bx lr` (file `0x21560C`) and `add ip,pc,#1; bx ip` (file
`0x215610/14`) — the standard ARM→Thumb entry. With the wrong base it lands in
the middle of a cp1 instruction at file `0x235618`.

So the 0.1.7/0.1.8 claim that "the EXPEED custom cp1 makes the GUI undef" was
most likely the same shift. It has since been re-tested: see §5.

## 3. Mapping table (payload VAs: add `0x20000`)

| Old label | Correct VA | What it is |
| --- | --- | --- |
| `0x10000000` | `0x10020000` | vector table / image base |
| `0x1035CE30` | `0x1037CE30` | in-image init installer |
| `0x1035D134` | `0x1037D134` | `VBAR=0x10020000` literal |
| `0x1035D144` | `0x1037D144` | hand-off literal `0x40028FF8` |
| `0x1035D17C/180/184` | `0x1037D17C/180/184` | boot-service slots (`bx lr`) |
| `0x1035D424` | `0x1037D424` | TTBCR / `mcrr` sequence |
| `0x1035D45C` | `0x1037D45C` | `mcrr p15,#1,r0,r1,c2` (A9 undef) |
| `0x1035D5D4` | `0x1037D5D4` | IFAR of the first fetch after MMU on |
| `0x1037CC0C` | `0x1037CC0C` | MIDR gate (**already correct**: derived from the reset word) |
| `0x1035F7A0` (segment table) | `0x1037F7A0` | first segment record |
| `0x10383400` (second table) | `0x103A3400` | file 0x383400 |
| `0x10235618` | same bytes (file `0x235618`), correct VA `0x10435618` | cp1 instruction |

**Two kinds of address.** The table applies to *labels of code/data
locations*. Literal constants stored in the image do **not** shift:
`TTBR0=0x10389000`, `TTBR1=0x10380000`, page tables `0x10381C80`/`0x10384FF8`,
`VBAR=0x10020000`, `TTBCR=0xB1003104`, hand-off `0x40028FF8` are byte values —
copy them as they are. What changes is which VA / file offset those bytes live
at.

`run.py` defaults are now `payload-base=0x10020000` and `--init` entry
`0x1037CE30`.

## 4. Runtime evidence

`runs/real-reset-bootram.log` (2026-11-28 08:36, a one-off script outside
`tools/`):

```text
-M nikon-d850,payload-base=0x10020000,entry=0x1037cba8,... -cpu cortex-a15,midr=0x410FC0F4
0x1037CBA8 -> 0x1037CD3C (bootarg writes 0x40708000) -> init -> lr=0x40028888
```

The same log shows the MIDR gate (`0x1037CC0C`) is passed with
`midr=0x410FC0F4`, and that the run reaches the service call at `0x40028868`.

## 5. Re-run results (2026-11-28)

- `0x10235618` **no longer undefines** with the correct base (assisted init,
  0 exceptions end to end);
- `--init` at `0x1037CE30` reaches `0x40028FF8`;
- with segment 3 in the boot ROM, `0x4007C3B8 = Help/H/0x40001FD3` and
  `[0x4007C5D0]` is still 0 (runtime slot).

Details in [m2-rerun.en.md](m2-rerun.en.md); build recipe in
[../docs/build-wsl.en.md](../docs/build-wsl.en.md).
