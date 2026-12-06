# The stock path's two SVCs: `svc #4` and its dispatch table (2026-12-04)

> After the 0x400E8464 alias fix, the stock path no longer faults with
> `DFAR=0xC`; it reaches stage-2 and issues **two `svc #4`** calls. This page
> records where they come from and where they go.

## 1. Where they come from

```asm
; 0x400288C0 (ARM, inside the window)
400288C0  push {r4, lr}
400288C4  svc  #4
400288C8  pop  {r4, pc}
```

gdb hits the SVC vector `0x10020008` twice with `LR = 0x400288C8`, i.e. both
come from this one `svc #4`.

Arguments:

| Hit | r0 | r1 | r2 | r3 |
|---|---|---|---|---|
| 1 | `0x40711438` | `0x80050100` | `0x400043A1` | `0` |
| 2 | `0` | `0x80010000` | `0x40001B31` | `0x400044E4` |

`r2` is a Thumb pointer (`...A1/...31`) and the second `r3` lands at
`0x400044E4`, next to the `init_kernel` error string.

## 2. The dispatch table

The SVC vector handler at `0x4002E070` does this for `4 <= imm <= 0x1b`:

```asm
4002E114  ldr lr, =0x407033BC
4002E118  ldr lr, [lr]          ; table base
4002E11C  ldr lr, [lr, ip, lsl #2]
4002E124  bxne lr               ; 0 -> default path 0x4002E160
```

At run time:

```text
[0x407033BC] = 0x4007BE48
0x4007BE48: 0x400290E8 0 0 0
0x4007BE58: 0x4002915C 0 0 0      ; <- table[4] = the SVC #4 handler
```

So `svc #4` has a real handler: `0x4002915C`.

## 3. The handler `0x4002915C`

```asm
4002915C  msr  cpsr_c, #0x93        ; to SVC
40029160  mrc  p15,0,ip,c0,c0,5     ; MPIDR
40029164  and  ip, ip, #3
40029168  ldr  lr, =<per-core base>
4002916C  ldr  lr, [lr, #0x30]
40029170  sub  ip, ip, lr
40029178  ldr  lr, [lr]
4002917C  ldr  lr, [lr, ip, lsl #2] ; per-core stack/table
40029180  stmdb lr!, {sp}
40029184  mov  sp, lr
4002918C  mov  r2, #0x80000000
40029190  bic  r1, r1, r2
40029194  lsr  r1, r1, #0x10        ; index by (r1 & 0x7fffffff) >> 16
40029198  ldr  ip, [lr, r1, lsl #2]!
```

It picks a per-core stack from MPIDR and then indexes a table with
`(r1 & 0x7fffffff) >> 16`: a **cross-core/service dispatch**, not a print.
The `0x8005...`/`0x8001...` values in r1 are service numbers with bit 31 set.

## 4. Where it ends

```text
exceptions: 2 x SVC (no data abort)
0x40028FF8 hit once (stage-2)
0x40002302 never hit, but 0x4000239E/23B6/23B8 are
last PCs: 0x40001BE4/1ECC/1ED6 -> 0x4000239E -> 0x400023B6/23B8
uart: empty; 0x40004400 (init_kernel) never hit
```

`0x4000239E` is a **second monitor input loop** (`adr r0,#0xb8; bl puts;
bl getc; cmp -1; b 0x4000239E`), so the stock path still ends in the monitor -
but no longer through an exception fallback.

## 4.1 What the table really is (`0x103A3430`)

The literal at `0x40029188` is `0x103A3430` (a payload VA), indexed by
`(r1 & 0x7fffffff) >> 16`:

```text
0x103A3430: [0] 0x40000A4D  [1] 0x4000238F  [2] 0x40002109  [3] 0x40002153
            [4] 0x4000218F  [5] 0x4000222B  [6] 0x4000202F  ...
```

The two calls:

| SVC | r1 | index | target | what it is |
|---|---|---|---|---|
| 1 | `0x80050100` | 5 | `0x4000222A` | **print the string at `[r0]`** (`ldr r5,[r4]`, then `bl 0x40001EDC` per byte) |
| 2 | `0x80010000` | 1 | `0x4000238E` | **monitor main-loop entry** (the `0x4000239E` prompt/getc loop follows) |

So the stock path does not "crash into the monitor": it **calls the monitor on
purpose**:

```text
init_kernel failed (r3=0x400044E4 points at the "init_kernel" error string)
  -> SVC #4 index 5: print the error (no console object in stock, so uart stays empty)
  -> SVC #4 index 1: enter the monitor main loop at 0x4000238E
```

## 4.2 Who really calls svc #4 (the earlier 0x40018F86 guess is withdrawn)

Breaking at the stub `0x400288C0` and reading `LR` gives the real callers:

| Hit | LR | r0 | r1 | meaning |
|---|---|---|---|---|
| 1 | `0x4002C9C4` (ARM, call at `0x4002C9C0`) | `0x40711438` -> `[r0]=0x400044E4` | `0x80050100` | print the "init_kernel" error string |
| 2 | `0x40001B31` (Thumb, call at `0x40001B30`) | `0` | `0x80010000` | enter the monitor main loop |

`0x40711438`'s first word is `0x400044E4`, the `!ERROR! init_kernel` string; the
second call only carries r0=0 and r1=0x80010000 (index 1 = monitor entry). The
order is **print the error, then enter the monitor**, both from boot code inside
the window, not from an exception vector.

> Withdrawn: the previous revision treated `0x40004392 -> 0x40018F86` as the
> failure test. Disassembly shows `0x40018F86` builds a descriptor chain and ends
> with `movs r0,#0`, i.e. it always returns 0 - it is not the failure point.

## 4.3 The decision block itself (`0x40004380`)

The print call's caller is the decision block (gdb read `LR=0x400043A1` at
`0x4002C9AC`):

```asm
40004380  bl   0x400174A4
40004384  bl   0x40017EB8
40004388  cmp  r0, #0
4000438A  blt  0x4000439A        ; early exit straight to the error print
4000438C  movs r0, #0x17
4000438E  bl   0x400174A4
40004392  bl   0x40018F86
40004396  cmp  r0, #0
40004398  bge  0x400043A8        ; success
4000439A  adr  r0, =0x400044E4   ; "init_kernel" error string
4000439C  blx  0x4002C9AC        ; print (svc #4 index 5)
400043A0  pop.w {r4, lr}
400043A4  b.w  0x4002C810        ; -> monitor
```

> Addresses corrected: the earlier dump started at `0x4000438D`, one byte off;
> `0x4000438C` is the aligned start, and the running copy is **byte-identical**
> to `bootrom_seg3.bin` over this block (`... 00 28 06 da 52 a0 ...`).

Key: the error branch can be reached by the **early exit at `0x4000438A`**,
without going through `0x40018F86`. Following `0x40017EB8` gives the real test:

```asm
40017EB8  push {r4,r5,r6,lr}
40017EBA  bl   0x40018942        ; always returns 0 (writes one global)
40017EBE  cmp  r0, #0
40017EC0  blt  0x40017F18
40017EC2  ldr  r0, =0x4007C568
40017EC4  ldr  r5, =0x4007C564
40017EC6  ldr  r2, =0x400E9FF4
40017EC8  ldr  r4, [r0]          ; r4 = [0x4007C568]
40017ECA  ldr  r0, [r5]          ; r0 = [0x4007C564]
40017ECC  cmp  r4, r0
40017ECE  it   lo
40017ED0  ldrlo r0, [pc,#0x70]
40017ED2  blo  0x40017F18        ; [C568] < [C564] -> error
```

So: **when the pool/heap end `[0x4007C568]` is below its start `[0x4007C564]`,
init_kernel fails immediately.** Those two words are boundaries in the
`0x4007C5xx` static area and must be initialised by the loader/bootarg; our
bootarg leaves them unset, so the pool range is invalid.

Later gdb probes (`0x40004399` etc.) hit the secondary-core path
(`LR=0x1037CFD4`, `sp=0x97FFFF00`; CPU#1 runs the same boot code and `r0=1` goes
down the success branch), not CPU#0's failing test - re-tests must filter by CPU
thread.


### 4.4 Runtime measurement (CPU#0, break at `0x40017ECC`)

```text
hit 1: r4 = [0x4007C568] = 0x00000000   (pool end)
       r0 = [0x4007C564] = 0x40716738   (pool start)
       -> 0 < 0x40716738 -> blo -> error
```

In another run the start became `0x400EAC78` (it varies with allocation/timing) while
the end stayed **0**: the start is written, the end never is.

Experiment: writing `[0x4007C568] = 0x40720000` at that breakpoint lets the check
pass; boot continues and still reaches the monitor entry `0x4000238E`
(`LR=0x400291A4`, through the svc #4 dispatch). So this is the **first** failing
check; more follow (or the monitor is the normal end of this path).


### 4.5 Giving the pool an end (experiment)

The machine model now has a switch (`D850_POOL_END=<hex>`: at init the value is
written straight into PA `0x8007C568`). A 60 s stock run with
`D850_POOL_END=0x40720000`:

```text
info: nikon-d850: pool end 0x40720000 stored at PA 0x8007C568
0x40017ECC (the pool check) no longer triggers
0x40028FF8 (stage-2) hit once
monitor loop 0x40002302 hit
new Data Abort: DFSR 0xa0e, DFAR 0x8      <- the next null pointer (+0x8)
```

So supplying the pool boundary removes the original failure; boot reaches
stage-2 and the monitor, then hits the next unset pointer at `+0x8`. The next
round locates that object the same way (break on the data-abort vector and read
`r5`/`r0`).

> Note: the `-machine poolend=` QOM property does not take effect in this build
> (QEMU reports "Parameter ... is unexpected", while `payload-base`/`strict`
> from the same class_init work), so the experiment uses an environment
> variable; the property needs cleanup later.


### 4.6 Where `DFAR=0x8` is: the payload memset

`-d exec,int` shows the last executed TB before the abort:

```text
Trace 0: ... [00000080/0000000010235618/000000c0/ff020000]
Taking exception 4 [Data Abort] on CPU 0
...with DFSR 0xa0e DFAR 0x8
```

so the fault is at **`0x10235618`** (payload, Thumb):

```text
10235618  mov.w r2, #0        ; value = 0
1023561C  push  {lr}
1023561E  mov   r3, r2
10235620  mov   ip, r2
10235622  mov   lr, r2
10235624  subs  r1, #0x20     ; length -= 32 (vectorised memset loop)
```

This is the **zeroing/init routine** (the same memset the write watch saw clearing
the `0x4007C000` area). `DFAR=0x8` means its destination pointer is 0 (writing at
`0+8`), i.e. the allocator returned null or the caller passed an uninitialised
pointer.

Combined with 4.5: after the pool end is supplied the allocator starts handing
out pointers and this memset runs; the next question is **who calls
`0x10235618` and where `r0` (destination) comes from**.


### 4.7 The real source of `DFAR=0x8`: `[0xFFD70000]` reads 0

Every call to `0x10235618` with `D850_POOL_END=0x40720000`:

| # | r0 dest | r1 len | r2 value | caller |
|---|---|---|---|---|
| 1 | `0x407033BC` | `0x54` | `1` | `0x40000967` |
| 2 | `0x4007BE48` | `0x480` | `0` | `0x4000345D` |
| 3 | **`0x8`** | `0x28` | `8` | **`0x40017583`** |

The third one is the fault. Caller context:

```asm
40017560  ldr  r7, =0xFFD70000     ; peripheral register base
40017562  ldrd r1, r0, [sp, #0x18]
40017566  ldr  r2, [r7]            ; r2 = [0xFFD70000] - unmodelled, reads 0
40017568  subs r1, r0, r1
4001756A  adds r4, r1, #1
4001756C  adds r2, r2, #7
4001756E  bic  r0, r2, #7
40017572  str  r0, [r7]
40017574  ldr  r1, [r6]
40017576  str  r0, [r1, #0x44]
4001757E  blx  0x400179A8          ; wrapper adds 8, tail-calls memset
```

So `[0xFFD70000]` is used as a **memory pointer**; the machine does not model that
register, reads 0, the wrapper adds 8 and calls `memset(8, 0x28, 8)` -> `DFAR=0x8`.

**Next thing to supply is the `0xFFD70000` register** (looks like a display/DMA
base or cursor register), with a valid DRAM pointer (e.g. the frame-buffer base),
not another pool tweak.


### 4.8 Correction: `0x400179A8` is a veneer; memset sees the caller's r0

Static disassembly:

```text
0x400179A8: 04 f0 1f e5    ldr pc,[pc,#-4]     ; veneer
0x400179AC: 19 56 23 10    .word 0x10235619    ; = memset 0x10235618|1
```

So the wrapper does **not** modify `r0`; the memset receives exactly what the call
site passed. Back at `0x40017566`:

```asm
40017566  ldr  r2, [r7]        ; r2 = [0xFFD70000]
4001756C  adds r2, r2, #7
4001756E  bic  r0, r2, #7      ; r0 = ([0xFFD70000] + 7) & ~7
4001757E  blx  0x400179A8      ; -> memset
```

memset saw `r0 = 8`, so **`[0xFFD70000]` read 1..8** at that moment (1+7 aligns to
8), i.e. neither the catch-all 0 nor `disp_mr`'s `0x40740000`.

The "reads 0" inference is therefore withdrawn; the open questions are:

1. is `r7` still `0xFFD70000` in the running copy (is the literal at `0x400176D4`
   rewritten);
2. which PA/address space the read lands in (does a `d850-disp: rd` line appear);
3. if the read never reaches `disp_mr`, this matches branch A (Secure/VA->PA) in
   the separate analysis note.


### 4.9 Conclusion: the memset destination comes from the pool cursor `[0x4007C564]`

Measured at `0x40017566` (`D850_POOL_END=0x40720000`, `-smp 1`):

```text
r7 = 0x4007C564        <- literal at 0x400176D0 (not 0x400176D4/0xFFD70000)
r6 = 0x400E8464
[0x4007C564] = 0x400E96CC
after one step r2 = 0x400E96CC -> dst = 0x400E96D0 (valid)
```

Code:

```asm
40017566  ldr  r2, [r7]        ; r2 = [0x4007C564] (pool cursor)
4001756C  adds r2, r2, #7
4001756E  bic  r0, r2, #7      ; dst = (cursor + 7) & ~7
40017572  str  r0, [r7]        ; cursor = aligned value
4001757E  blx  0x400179A8      ; veneer -> memset 0x10235618
```

So **a cursor value of 1 gives dst = 8 -> `DFAR=0x8`**; a normal heap pointer makes the
memset land on a valid address. `0xFFD70000` is unrelated to this path (the section
4.7 inference is withdrawn; the 4.8 veneer finding stands).

Next: find where `[0x4007C564]`'s initial value comes from (loader/bootarg/copy), or
give the model a real heap base and check whether `DFAR=0x8` disappears.


### 4.10 Cross-check: D850's "peer wait" is the two-A-core MPIDR rendezvous

The D7500 result (`b1450_112`): the wait on `0x800e7a8c/90` is not an M-core
handshake but two A-cores each writing their own word via MPIDR; both non-zero
releases, and the guest's `sev` wakes `wfe`.

D850's static counterpart (confirmed):

```asm
1037CC70  bl   0x1037D06C
1037CC74  dsb  ish
1037CC78  bl   0x1037D048        ; each core writes its own word
1037CC7C  ldr  r0, =0x400E845C
1037CC80  add  r0, r0, #0x40000000
1037CC84  wfe
1037CC88  ldr  r1, [r0]          ; wait word0 != 0
1037CC90  beq  0x1037CC84
1037CC94  ldr  r1, [r0, #4]      ; wait word1 != 0
1037CC9C  beq  0x1037CC84

; helper (0x1037D048):
1037D048  mrc  p15,0,r0,c0,c0,5  ; MPIDR
1037D04C  and  r0,r0,#3
1037D054  mul  r1,r0,#4           ; offset = 4*cpuid
1037D05C  ldr  r0, =0x400E845C
1037D060  add  r0, r0, #0x40000000
1037D064  str  r2,[r0, r1]        ; word[cpuid] = 1
```

Instruction-for-instruction the same as D7500, only the address differs
(`0x800e7a8c` vs `0x800E845C`).

### 4.11 Machine fix: the peer stub is now opt-in; use `-smp 2`

The machine used to install a `bootpeer` page that returned 1 for reads of
`0x45C/0x60` and ignored writes - i.e. it **faked the second A-core**. It is now
installed only with `D850_PEER_STUB=1`.

Measured (`D850_POOL_END` + `D850_POOL_CURSOR`, 45 s):

| Config | Result |
|---|---|
| `-smp 1` | helper `0x1037D048`/`0x1037D064` hit, then stuck in the `wfe` loop at `0x1037CC84` waiting for the second word - never wakes |
| `-smp 2` | passes the barrier, no longer stuck at `0x1037CC84`, last PCs at `0x1037E71x` (timer/clock init) |
| `-smp 2` + `D850_PEER_STUB=1` (old) | also passes, but that was the fake |

**Conclusion: D850 follows the same EXPEED-5 convention (>= 2 A-cores);
`-smp 2` is the correct setup and the host stub should go.**

Next: with `-smp 2` the boot now sits at `0x1037E71x` (`str r0,[r3,#0x33c]` and
friends, the `0x51340000` clock block), so the next first-failure is that
clock/timer model.


### 4.12 Wiring the console: `!ERROR! init_kernel` + `TM>` (needs the peer stub)

On top of the current fixes (`D850_POOL_END` / `D850_POOL_CURSOR` /
`D850_SERVICE_ACK`):

| Config | Output |
|---|---|
| `console=on` + old peer stub (`D850_PEER_STUB=1`) | `!ERROR! init_kernel\r\n\r\nTM> `, 2 SVCs, sits in the monitor |
| `console=on`, **no** stub (natural rendezvous) | uart still 1 byte; CPU0 falls to `0x00000FF0` (halt sled), QEMU exits 0 |
| no console | uart 1 byte; CPU0 reaches putc / the `0x40028708` print service (object 0, so silent) |

Notes:

- **Enabling the console diverts the path** (consistent with `console-side-effects`):
  with the stub it prints and enters the monitor; without the stub CPU1 is stuck at
  `0x40028A90/98` (121 trace lines) and CPU0 ends at `0xFF0`;
- so to have both the real rendezvous and visible output, CPU1's `0x40028A98` must
  be unstuck first.

Passive confirmation: without the console, the print service still receives the
string at `0x400044E4` = `!ERROR! init_kernel` (matching the SVC trace), so the
message itself carries no new information.

## 5. Reading

- `svc #4` is a **legitimate cross-core service call**, not a missing table
  (table[4] is valid);
- the `0x8005xxxx`/`0x8001xxxx` service numbers need a peer reply, and a
  single core never gets there (`-smp 1` stalls in the payload's `0x51340000`
  clock init);
- the main line should therefore be **`-smp 2` (A15 + peer)**, with `-smp 1`
  only as a control. Next: find the table `0x4002915C` indexes (the `[lr]`
  global) and what the peer must answer.
