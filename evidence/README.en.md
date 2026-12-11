# Evidence index (2026-12-07)

All sessions are produced by `tools/run.py`; the firmware is a locally supplied
`b1330_131.bin` (D850 C:1.31, SHA-256 `97E1DA12…204003`). The repository does
not ship the firmware.

Pages marked `.en.md` are the English version of the same page; the Chinese
index is [README.md](README.md). The pages added or corrected most recently are
listed first.

| File | What it is | Key result |
|---|---|---|
| [heap-fixture.md](heap-fixture.md) | **Heap fixture and allocator progress (2026-12-12)** | 8 safe nodes make `alloc(0x2FF0)` return `0x400EF000` and the `0x4B0` service allocation pass; the second `0x1FF0` fails in CPU0's `0x40018A2A/0x400190xx` traversal; both fresh-node and replay fixtures are invalid |
| [wfe-doorbell.md](wfe-doorbell.md) | **WFE / rendezvous / doorbell correction (2026-12-07)** | `0xE320F002` is WFE; `0x1037CC84` polls bootpeer `0x800E845C/60`, `0x1037D088/70C` poll `0x513404EC`; the `0x512D0000` doorbell is written 0 at `0x1037CC40` |
| [heap-alloc.en.md](heap-alloc.en.md) / [中文](heap-alloc.md) | **Allocator chain and free-block layout (2026-12-06)** | heap setup is fine and the page pool has ~17k pages, but the boot never links blocks into the bins; the verified node layout is `[node-8]=end, [node]=self, [node+4]=sentinel, [node+8]/[node+0xC]=self+8`, and injecting one makes alloc return `0x400EB000` with the boot asking for more |
| [svc-4.en.md](svc-4.en.md) / [中文](svc-4.md) | **The two `svc #4` calls (2026-12-04)** | both come from `0x400288C4 svc #4`; `[0x407033BC]=0x4007BE48`, `table[4]=0x4002915C`; the handler picks a per-core stack from MPIDR and indexes by `(r1&0x7fffffff)>>16` - a cross-core service; afterwards the monitor loop at `0x4000239E` |
| [d850-0xc.en.md](d850-0xc.en.md) / [中文](d850-0xc.md) | **Register-level `DFAR=0xC` diagnosis (2026-12-04)** | gdb on the data-abort vector: `0x400009B8 str r3,[r0,#0xC]` with r0=`[0x400E8464]`=0; always aliasing the slot to `[0x4007C3D0]` removes `DFAR=0xC`, and stock reaches stage-2 plus two `svc #4`; the current blocker moves to [heap-alloc.en.md](heap-alloc.en.md) |
| [console-attempt.md](console-attempt.md) / [.en](console-attempt.en.md) | **Console attempt (2026-11-29, unfinished)** | the object/stub/registers are installed and self-test fine, but the guest never reads the patched literals and the stub never runs; a DRAM copy was suspected (VA→PA is not identity) |
| [readwatch-alias.md](readwatch-alias.md) | **Read-probe proof of the DRAM alias (2026-11-29)** | after forcing one putc, all 2905 reads hit `0x80001F28` and none hit `0x40001F28`: VA `0x40000000` → PA `0x80000000` |
| [console-dram.md](console-dram.md) | **DRAM console + shell (2026-11-29)** | object/stub/slots moved to `0x800Fxxxx` with five literals and a device alias as MMIO; stock b1330 prints `!ERROR! init_kernel` and `TM> Help` → `Help(H)` → `TM>` |
| [console-side-effects.md](console-side-effects.md) | **Console fixture side effects (2026-11-30)** | without `console=on` the baseline never reaches `init_kernel`; with it (even with empty input) the boot enters `0x40004D78/0x40017576` and reports an error - likely caused by the fabricated device object |
| [entry-path-matrix.md](entry-path-matrix.md) | **Cold-jump entry matrix (2026-11-30)** | init_kernel/FirstLoad cold jumps run away or land in the vectors; stage-2 returns to the monitor; no bare jump reaches T-Kernel |
| [d850-watch.md](d850-watch.md) / [.en](d850-watch.en.md) | **Control-block write watch (2026-11-29)** | the real reset writes `0x4007C000..0x4007CFFF` **zero** times in 30 s: the shell table, console object and service slot are static data; the registration at `0x400009A4` never runs (**the zero-write result is subject to the VA→PA issue, see console-attempt**) |
| [bootrom-base.md](bootrom-base.md) / [.en](bootrom-base.en.md) | **Base correction (2026-11-28)** | the payload base is `0x10020000`; `0x1035xxxx` code addresses elsewhere in this directory are `0x20000` low; literal constants do not shift |
| [m2-rerun.md](m2-rerun.md) / [.en](m2-rerun.en.md) | **Re-run on 2026-11-28** (QEMU 11.1.0 built on this host) | with the correct base the assisted init runs with 0 exceptions up to `0x10235618` (cp1 undef gone); the real reset reaches the boot monitor at `0x40002302` |
| [d850-reset.md](d850-reset.md) | Run from the reset word `0x1037CBA8` | 0 exceptions, 0 MMIO; PC pops back to 0 and slides into halt (**old base `0x10000000`, see [bootrom-base.md](bootrom-base.md)**) |
| [d850-init-no-fixture.md](d850-init-no-fixture.md) | Assisted entry `0x1035CE30` (correct: `0x1037CE30`), no page-table fixture | prefetch abort right after MMU on; the walk reads `0x40000000`/`0x40001000` with size=8 |
| [d850-init-lpae.md](d850-init-lpae.md) | Same entry + `--e5-tables` | **0 exceptions**; init completes and `bx ip` to `0x40028FF8` |
| [d850-cpu-a9.md](d850-cpu-a9.md) | `-cpu cortex-a9` control run | the `mcrr` (TTBR1) is undefined; proves the LPAE requirement |
| [lcd-testcard.md](lcd-testcard.md) | Host-written 320×240 ARGB test card + LCD dump | the pipeline works; **not a firmware image** |
| [bootrom-alt-stage2.md](bootrom-alt-stage2.md) | ALT rebuild + `--bootrom --boot-tables` | enters real code at `0x40028FF8`, but entry/r2 are wrong → data abort; **the offset was `0x20000` high, fixed by the next row** |
| [bootrom-correct-stage2.md](bootrom-correct-stage2.md) | Mapping corrected to the Fenestra live delta | `0x40028FF8` is an ARM entry; stage-2 writes `0xC0111450/...`; **the old "`0x400034B8` undef" is withdrawn: it was the `payload-base=0x10000000` shift, see [bootrom-base.md](bootrom-base.md)** |
| [real-reset-progress.md](real-reset-progress.md) | Real reset + MIDR/boot RAM/display stub | passes MIDR, runs into the display/clock block; waits on the `0x800E845C` peer handshake |
| [mmio-coverage.md](mmio-coverage.md) | Unmodelled MMIO counts | stage-2 34, real reset 42, union 76 unique addresses |
| [full-firmware-scope.md](full-firmware-scope.md) | Full-firmware TOC/module scan | no a1330/wma/tpj/b1330 module initialises `0x90001046`; more likely boot-ROM-supplied |
| [m1-mmu.md](m1-mmu.md) | M1: TTBR/`0x800E8450` alias | real reset passes `0x1037CD3C` and enters `0x40028FF8` stage-2 |
| [m2-tkernel.md](m2-tkernel.md) | M2: T-Kernel entry, first pass (revised 2026-11-28) | T-Kernel is inside the `0x40000000` window; sits in the `0x400022F8` command loop; the static shell only holds `Help`; `0x4007C5D0` is 0 |
| [working-loader.md](working-loader.md) | Short analysis of the D850 working loader | the patch lives in **wma** (not a1330); `WLM1P`/`CORE.WLM`; log hook points |
| [a1330-extract.md](a1330-extract.md) | **a1330 extraction and M-core hardware init (2026-12-01)** | module range `0xB0..0x1000B2`; reset `0xC20D`; `0xC2CE` writes `0x04200F40`; no T-Kernel strings |
| [dual-core-hypothesis.md](dual-core-hypothesis.md) / [.en](dual-core-hypothesis.en.md) | **Dual-core co-run hypothesis (2026-12-01, unverified)** | A/M may wait on each other; UART looks like logging, the handshake is more likely shared memory/doorbell; two-process co-sim first, then a single QEMU A15+M4 |
| [dual-core-cosim.md](dual-core-cosim.md) | **Two-process shared-memory mailbox (2026-12-01)** | A `0x900F0000` / M `0x30000000` map the same host file; both loaders' writes are visible; the guest protocol and single-VM heterogeneous setup are not done |
| [z9-method.md](z9-method.md) / [.en](z9-method.en.md) | **New direction: Z9-style first-failure (2026-12-02)** | original entry, stop at the first unknown MMIO, peer/breakpoints; the A-core stops at 0x1037EB18 waiting for a timer; next is TTBR/VA→PA |
| [assisted-gui.md](assisted-gui.md) | Assisted cold-call GUI route | APPMENU is a menu state handler; LCD init `0x1033A3F4` is callable; no framebuffer |

`lpae-table.bin` is the 8 KiB fixture written by `--e5-tables` (two 4-entry
LPAE level-1 tables), generated by `tools/run.py` and the machine model so the
missing boot-ROM page tables stop blocking translation. It contains no Nikon
code.
