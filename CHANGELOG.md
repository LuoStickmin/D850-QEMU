# Changelog

## 1.1.48 — 2026-12-26

Service 0x28: the entry marker was zeroed by an allocation; sticky marker
makes the check pass and exposes the next failure 0xFFD60000.

- At 0x40012FCE the 0x28 entry (0x400F7670) had [entry+4]=0 while three
  other entries carried 0x103A49F0.  The table init writes the marker
  (0x40012D20 loop i=0..0x77, 0x40012D46), then the payload zero-fill
  0x10235618 (called at 0x40018EFC after alloc 0x400189F4) zeroes 0xD0 bytes
  at 0x400F7660 -> wipes 0x400F7674.
- Cause: heap fixture nodes 0x400EB000 + i*0x4000 overlap the service table
  0x400F6CB0..0x400F8AB0 (i=2, i=3).  Moving the nodes (skip to 0x400F9000)
  was not enough: the guest small-bin head still walks 0x400F6440..0x400F7748.
- D850_SVC_STICKY=1: 4-byte MMIO at 0x800F7674, reads from DRAM, zero writes
  ignored.  All four 0x40012FCE checks now see 0x103A49F0; handler is called
  and the dispatcher returns r5=0.
- Next failure: 0x4000444A r0=0xFFD60000 (was 0xFFD70000) via the second
  dispatcher 0x40011AEE (class 1, index 0x28): 0x40021670 is a bitmap test on
  [0x4007C6D0] bit 0 -> returns 0 -> ldreq r7,0xFFD60000.
- D850_SVC_RELOC (table base literal 0x40013064 -> 0x40140000) attempted and
  abandoned: guest reads the bootrom RAM; patching both returns to DFAR=0x8.
- Evidence: evidence/svc28-marker.md, evidence/svc28-sticky.md.

## 1.1.47 — 2026-12-19

Correct the D850 Fenestra loader attribution and record the actual v3 diff.

- Decrypt `D850_0131_FLASHED_WORKING_LOADER.bin` with `key_all.json`;
  plaintext SHA-256 matches `07dcfcfa...237b7e06`.
- Compare with stock `D850_0131.dec`: 20 ranges / 221 B.
- All content changes are in **b1330** (A-core main): `0x2689BB`, injected
  loader at `0x545A1F` (b1330-relative `0x360040`), table bytes
  `0x546E07/0x546E0F`, and `0x1A610F3`.
- a1330 (M-core), wma and tpj have no content differences. The old
  "patch is in wma / b1330 unchanged" statement was wrong.
- `CORE.WLM` supplied with the working loader is 2780 B, SHA-256
  `dd359a52...8994de`, header `WLM1`, strings `Fenestra Core Menu` /
  `Fenestra Core v2` / `B:\FENESTRA\BOOT.LOG`.
- Evidence: [evidence/working-loader.md](evidence/working-loader.md).

## 1.1.46 — 2026-12-17

Add a runtime probe for the service-table base pointer.

- A second env-gated probe over PA 0x8007C6E8 logs reads of `[+8]`.
- During table initialization `[0x4007C6F0]=0x400F6CB0` with r0=0x28;
  0x40012D46 then writes 0x103A49F0 to 0x400F7674.
- With probes, 8s reaches only two 0x40012F60 hits and no 0x4000444A;
  the run is likely slowed, so this does not show the failure is gone.
- Next: use a breakpoint or longer run at 0x40012FCE for service 0x28.
- Evidence: [evidence/heap-fixture.md](evidence/heap-fixture.md) §16.

## 1.1.45 — 2026-12-16

Runtime service table probe contradicts the post-boot zero snapshot.

- Added an env-gated transparent probe over PA 0x800F6CB0.
- `0x40012D46` writes 0x103A49F0 to 0x400F7674, so entry 0x28's expected
  field is initialized at runtime.
- The all-zero post-boot QMP read was not the call-time state.
- Service 0x28 still returns 0xFFD70000; next capture r4/[r4+4] and the table
  pointer at call time, not after boot.
- Evidence: [evidence/heap-fixture.md](evidence/heap-fixture.md) §15.

## 1.1.44 — 2026-12-15

Do not over-interpret the post-boot service-table snapshot.

- QMP after boot reads all entries 0x8/9/0x11/0x28 as zero.
- Services 0x8/0x9/0x11 previously passed the dispatcher, so a post-boot
  snapshot does not prove the runtime entry was zero.
- Payload data at VA 0x117C12F4 contains 0x400F6CB0 and 0x103A49F0, suggesting
  a service-table template; runtime r4/[entry] capture is required.
- Next: trace 0x40012F60..0x40012FDC for service 0x28 and compare with 0x8.
- Evidence: [evidence/heap-fixture.md](evidence/heap-fixture.md) §14.

## 1.1.43 — 2026-12-15

Service 0x28's table entry is empty.

- QMP: max=0x78, table base=0x400F6CB0; entry 0x28 is at 0x400F7670 and is
  all zero.
- The dispatcher expects `[entry+4] == 0x103A49F0`; zero causes 0xFFD70000.
- Next: find who initializes 0x400F6CB0 / entry 0x28 and the source of the
  0x103A49F0 object.
- Evidence: [evidence/heap-fixture.md](evidence/heap-fixture.md) §13.

## 1.1.42 — 2026-12-15

Locate 0xFFD70000 in the service dispatcher.

- 0x101E1648 is a veneer to 0x40012F05.
- The caller passes r0=0x28 and a request structure at sp+0x38.
- 0x40012F04 loads r7=0xFFD70000 and returns it when the service-table
  check against 0x103A49F0 fails.
- Next: inspect [0x4007C6E8+8], entry 0x28 and the 0x103A49F0 contract.
- Evidence: [evidence/heap-fixture.md](evidence/heap-fixture.md) §12.

## 1.1.41 — 2026-12-15

Trace 0xFFD70000 into the payload start_system init.

- `0x40004446` -> `0x40018988` -> veneer `0x4001781C` -> `0x100219F3`.
- `0x10021A20` allocates 0x2C successfully; the next call
  `0x10021A86 -> 0x10021B98 -> 0x101E1648` returns 0xFFD70000.
- Next target is `0x101E1648`.
- Evidence: [evidence/heap-fixture.md](evidence/heap-fixture.md) §11.

## 1.1.40 — 2026-12-14

The stateful head fixture gets past the second allocation.

- Second 0x400141AA returns 0x400F28B8 (first 0x400EF000); service
  allocation and 0x400043F8 pass.
- New failure: 0x4000444A/4E returns 0xFFD70000, printed as
  !ERROR! start_system from 0x4002C9AC.
- Current blocker moves from CPU0 bin exhaustion to start_system's
  0xFFD70000 path.
- Evidence: [evidence/heap-fixture.md](evidence/heap-fixture.md) §10.

## 1.1.39 — 2026-12-14

Implement a stateful small/large heap-head fixture.

- Separate 4-byte MemoryRegions for 0x800EA060 and 0x800EA064, each with
  current head/live state.
- Reads reuse the current block; guest writes update/remove the head;
  observed small-head writes to internal nodes such as 0x400F1FF8.
- Run still ends at monitor with only one 0x400141AA hit; no new successful
  allocation. The state machine alone does not replace the real bin/splitter.
- Evidence: [evidence/heap-fixture.md](evidence/heap-fixture.md) §9.

## 1.1.38 — 2026-12-14

Verify two independent heap-head regions.

- Map 0x800EA060 and 0x800EA064 as separate 4-byte MemoryRegions with
  independent small/large callbacks.
- Observed small write, large write and large read with addr=0, size=4,
  cpu=0; both regions are hit and distinguishable.
- This was a diagnostic mapping returning the sentinel; it is not the final
  fixture. Next: per-head current block and guest-write state.
- Evidence: [evidence/heap-fixture.md](evidence/heap-fixture.md) §8.

## 1.1.37 — 2026-12-14

Second documentation audit pass (52 Markdown files read).

- README CPU rows: both MIDR values pass; date to 2026-12-14.
- `evidence/d850-reset.md`: whole page marked obsolete (old-base sled).
- `evidence/heap-fixture.md`: §7.6/§7.8 marked superseded by §7.11.
- `evidence/bootrom-base.md`/`.en.md`: mark the conflicting
  `0x10435618/file 0x235618` row as pending verification.
- `docs/status.md`: mark the 2026-11-30 banner as historical; update
  CHANGELOG range to 1.1.37.
- `docs/display.md`: mark §3.1/§6 base as old and +0x20000.
- Evidence indexes: date and heap-fixture wording.
- No behavior change.

## 1.1.36 — 2026-12-14

Audit historical docs/evidence for superseded claims.

- `docs/boot-chain.md` §2: mark the old "reset is a service sled" conclusion
  as withdrawn; the correct-base reset handler is real.
- `docs/bootrom.md` / `evidence/bootrom-correct-stage2.md`: withdraw the
  "Cortex-A15 MIDR fails the gate" claim; both MIDR values pass.
- `docs/display.md`: add a 2026-12-14 banner; the boot has advanced but display
  is still unreached.
- `docs/status.md` and evidence indexes: replace the unverified
  `alloc(0x1FF0)` wording with the CPU0 bin-exhaustion/context-unconfirmed
  description.
- Add historical banners to `dual-core-cosim.md` and `heap-alloc.md` where
  later evidence supersedes their conclusions.
- No behavior change.

## 1.1.35 — 2026-12-14

Withdraw the 0x1FF0 allocation-size claim.

- At the allocator head read, CPU0 has `r7=0xD3`, not `0x1FF0`.
- `0x1FF0` only appeared at the context-unconfirmed second `0x400141AA` hit.
- Current blocker is CPU0 exhausting the bin traversal, not a verified
  `alloc(0x1FF0)`.
- Update README/evidence wording; no behavior change.

## 1.1.34 — 2026-12-13

Confirm the heap fixture's actual head read.

- The read callback sees `addr=0x0 size=4 cpu=0` every time.
- Small/large heads currently share the same 4-byte alias, so the fixture
  cannot distinguish them.
- The next implementation must use two independent 4-byte MemoryRegions at
  0x800EA060 and 0x800EA064, not one 8-byte region.
- Evidence: [evidence/heap-fixture.md](evidence/heap-fixture.md).

## 1.1.33 — 2026-12-12

Documentation sync for the current allocator blocker.

- README/README.en: heap fixture reaches start_system; the second
  `0x400141A6 alloc(0x1FF0)` fails on CPU0.
- Record that fresh-node-per-read and same-node replay are both invalid; the
  next step is a real bin/page-pool/splitting model.
- docs/status and evidence indexes point at 1.1.15-1.1.32.
- No behavior change.

## 1.1.32 — 2026-12-12

Rule out both simple fixture replay strategies.

- A fresh node on every head read exhausts after 8-16 reads even though the
  allocator is still traversing.
- Returning the same node on every read instead causes 6536 exceptions and
  execution at 0x00000FD4..0x1000.
- The fixture must track guest writes to the head and model block removal/
  splitting; read counting alone is invalid.
- Evidence: [evidence/heap-fixture.md](evidence/heap-fixture.md).

## 1.1.31 — 2026-12-12

Confirm the 0x1FF0 allocation path runs on CPU0.

- Exhaustion logging reports `cpu=0` at `0x40018A2A` and later
  `0x4001908E/0x400190FE/0x4001910A` bin traversal.
- Extending the fixture to 16 arbitrary nodes still exhausts in the same
  allocator paths and never produces a second successful 0x400141AA.
- This is not a node-count problem; the real bin/page-pool structure is next.
- Evidence: [evidence/heap-fixture.md](evidence/heap-fixture.md).

## 1.1.30 — 2026-12-11

Withdraw the "second 0x1FF0 malloc" interpretation.

- `LR=0x4001B398` follows `bl 0x4002DD1C`, which is an atomic decrement,
  not an allocator.
- The second 0x400141AA hit therefore needs CPU/context confirmation first.
- `-smp 1` never reaches stage-2 and has zero 0x400141AA hits, so this is a
  dual-core path.
- Next: CPU-aware breakpoint/log before deciding on any allocator change.
- Evidence: [evidence/heap-fixture.md](evidence/heap-fixture.md).

## 1.1.29 — 2026-12-10

The service allocation can pass, exposing the next 0x1FF0 allocation.

- Add two safe 0x1000 nodes at 0x4010B000/0x4010C000.
- `0x40018EB2(0x3C,0x14)` then returns nonzero and `0x4001F440` is 0.
- The second `0x400141A6` alloc now fails: `r0=0`, `r7=0x1FF0`.
- A further 0x4010E000 node causes an abnormal path, so arbitrary nodes are
  not the answer; the next step is the real bin/page-pool path for 0x1FF0.
- Evidence: [evidence/heap-fixture.md](evidence/heap-fixture.md).

## 1.1.28 — 2026-12-09

Trace the next failure, 0xFFDF0000, to another allocation.

- `0x40012F04` reaches `0x40012FB2 bl 0x40018EB2`.
- When that allocator returns 0, `0x40012FBC` loads `0xFFDF0000`.
- This is a second allocation path, not the flags check.
- Next: record `[input+0x1c]`, `[0x4007C6CC]`, and the allocator parameters.
- Evidence: [evidence/heap-fixture.md](evidence/heap-fixture.md).

## 1.1.27 — 2026-12-08

Fix the heap fixture's stack overlap; start_system flags now pass.

- 16 nodes at 0x20000 spacing reached 0x4010D000 and overwrote the stack at
  0x4010DE30; r7's saved slot became 0x4010DDE4 and the 0xC1 flags check failed.
- Use 8 nodes at 0x4000 spacing (last end 0x4010B000), below the stack.
- After the fix: alloc(0x2FF0) returns 0x400EF000, 0x4000E6A6 passes, and
  the FFF50000 start_system error disappears.
- The next failure is 0xFFDF0000 from `0x40012F04` at `0x4001F440`.
- Evidence: [evidence/heap-fixture.md](evidence/heap-fixture.md).

## 1.1.26 — 2026-12-08

Locate the 0xFFF50000 origin in start_system.

- `0x4001F406` calls `0x4000E6A6`, which returns the error.
- At `0x4000E6AC` the flags check `bics r0,#0xC1` fails because
  `[input+4] = 0x4010DDE4`, so it returns the constant `0xFFF50000`.
- The input struct is at `0x4010DE38`; the next question is why its +4 flags
  word holds a pointer-like value.
- Evidence: [evidence/heap-fixture.md](evidence/heap-fixture.md).

## 1.1.25 — 2026-12-08

Refine the start_system failure trace.

- `0x40019166` calls `0x40021416` (returns 0), then `0x4001F336`.
- `0x4001F336` passes `0x4001F378` with r0=5 but its later path returns
  `0xFFF50000`; that is the value seen at start_system's `0x400043F8`.
- The next target is the `0x4001F336` tail, not heap or init_kernel.
- Evidence: [evidence/heap-fixture.md](evidence/heap-fixture.md).

## 1.1.24 — 2026-12-07

Heap fixture reaches init_kernel and exposes the start_system failure.

- Serving both `0x400EA060` and `0x400EA064` lets alloc(0x2FF0) at
  `0x400141A6` return `0x4010B000`; serving only the large head left `r0=0`.
- The error string is now `!ERROR! start_system` at `0x4000451C`, not
  `init_kernel`.
- start_system's first check fails at `0x400043F8`: `0x40019166` returns
  `0xFFF50000` (via `0x40021416`).
- Evidence: [evidence/heap-fixture.md](evidence/heap-fixture.md).

## 1.1.23 — 2026-12-07

Add a read-triggered heap fixture at the large-bin head.

- Replace the too-early machine-init node poke with a `0x800EA064` read overlay.
- The first read builds/serves node `0x400EB000`, the second serves
  `0x400FC000`, then returns the sentinel.
- Logs confirm `heap fixture serve 0x400eb000` and allocator path
  `0x40018a64`; the run still ends in the init_kernel error path and monitor.
- Evidence: [evidence/heap-fixture.md](evidence/heap-fixture.md).

## 1.1.22 — 2026-12-07

Apply the WFE / rendezvous / doorbell corrections on D850.

- Decode `0xE320F002` as WFE; D850 has 11 occurrences.
- `0x1037CC84` WFE polls the bootpeer words `0x800E845C/60`, not D7500's
  `0x800E7A8C`.
- `0x1037D088`/`0x1037D70C` WFE poll service bits at `0x513404EC`.
- Add `D850_DOORBELL=1`, a doorbell register at VA `0x512D0000` / PA
  `0x912D0000`; stock writes 0 at `0x1037CC40`.
- Fix the `poolend` property accessor signatures so the latest tree builds on
  QEMU 11.1.0.
- Evidence: [evidence/wfe-doorbell.md](evidence/wfe-doorbell.md).

## 1.1.21 — 2026-12-07

Documentation sync only; no behavior change.

- README/README.en now state that `DFAR=0xC` is fixed by the `0x800E8464`
  alias and that stock reaches stage-2 plus two `svc #4`.
- The current blocker is the empty large-object allocator bin, not an
  exception fallback or a monitor command.
- `docs/status.md` points to the 1.1.15–1.1.20 evidence; the evidence indexes
  no longer say the `0xC` fix is pending.
- Next remains the heap node injection fixture or the real page-pool -> bin
  initializer ([evidence/heap-alloc.md](evidence/heap-alloc.md)).

## 1.1.20 — 2026-12-06

Allocator chain and the free-block layout.

- The open path fails because `0x400189F4` finds the large-bin list empty
  (`[0x400EA064] == 0x400EA060`), not because of space: the pool check passes
  and the 2 KiB page pool at `0x400E9FF4` has ~17000 pages.
- Verified node layout: `[node-8]=end`, `[node]=self`, `[node+4]=sentinel
  (0x400EA060)`, `[node+8]/[node+0xC]=self+8`.
- Injecting one such node (0x400EB000) makes alloc return it and the boot
  immediately asks for the next block (0x1FF0).
- Evidence: [evidence/heap-alloc.md](evidence/heap-alloc.md).

## 1.1.16 — 2026-12-04

Trace of the two SVCs the stock path issues once `DFAR=0xC` is gone.

- Both are `svc #4` from the ARM stub at `0x400288C0`.
- The SVC vector handler (`0x4002E070`) dispatches through
  `[0x407033BC] = 0x4007BE48`, whose entry 4 is `0x4002915C`.
- `0x4002915C` selects a per-core stack from MPIDR and indexes a table with
  `(r1 & 0x7fffffff) >> 16`: a cross-core service call, not a print.
- The stock run then returns to a monitor loop at `0x4000239E` (uart empty,
  `0x40004400` never hit); `-smp 1` never reaches stage-2, so the main line is
  `-smp 2` with `-smp 1` as a control.
- Evidence: [evidence/svc-4.md](evidence/svc-4.md).

## 1.1.15 — 2026-12-04

Register-level diagnosis of the `DFAR=0xC` fault, plus the 0x400E8464 alias.

- gdb on the data-abort vector (`0x10020010`): `0x400009B8 str r3,[r0,#0xC]`
  with `r0 = [0x400E8464] = 0`; `TTBR0_S=0x80709000`, `TTBR1_S=0x80708000`
  (Secure, DRAM tables), `DFSR 0xa0e`, `DFAR 0xc`.
- `qemu/nikon-d850-lab.c`: the `0x800E8464 -> [0x8007C3D0]` alias is now
  installed unconditionally (it used to exist only under `console=on`).
- One stock run after the change shows `DFAR=0x8` instead of `0xC`; a later
  gdb run disagreed (suspected stale QEMU/port), so this is pending
  re-verification.
- Evidence: [evidence/d850-0xc.md](evidence/d850-0xc.md).
- README encoding repaired (the earlier cp936 round-trip had mangled
  README.md, README.en.md and evidence/README.en.md).

## 1.1.14 — 2026-12-04

Single-line A-core check: the 0xC fault is independent of core count/M4.

- `-smp 1` and `-smp 2` real reset both reach the monitor with DFAR 0xC.
- `boot=stub` with one CPU reaches neither stage-2 nor the monitor and takes
  no exception.
- Assisted entry produces a Prefetch Abort storm at IFAR 0x10.
- Single-line does not bypass the fault.
- Evidence: [evidence/dual-core-cosim.md](evidence/dual-core-cosim.md).

## 1.1.13 — 2026-12-03 (local, not pushed)

Review: the 0xC fault is baseline A-core behavior, not MIDR/M4.

- Both `midr=0x410FC0F4` and `0x000FC0F4` reach the monitor with the same
  CPU0 Data Abort (DFSR 0xa0e, DFAR 0xc).
- A-core alone (no M4) shows the same fault.
- Therefore the monitor was an exception fallback all along; earlier
  "reached monitor" was not a successful boot.
- Evidence: [evidence/dual-core-cosim.md](evidence/dual-core-cosim.md).

## 1.1.12 — 2026-12-03 (local, not pushed)

Runtime timer rewriting flash +0x38A000 does not change 0xC.

- Rewrote the entry every 1 ms for 0..200 ms; DFAR 0xC remains.
- The runtime page table is not this flash location, or the fault precedes
  the table write.
- Evidence: [evidence/dual-core-cosim.md](evidence/dual-core-cosim.md).

## 1.1.11 — 2026-12-03 (local, not pushed)

Patching the flash page-table copy at `0x38A000` does not change 0xC.

- Wrote `0x781` to `flash + 0x38A000` after payload load; DFAR `0xC`
  remains.
- The runtime page table is not this flash copy, or it is rewritten later.
- Next: patch after the table is built, before the fault, in the real AS.
- Evidence: [evidence/dual-core-cosim.md](evidence/dual-core-cosim.md).

## 1.1.10 — 2026-12-03 (local, not pushed)

System-memory overlay of page-table entry 0x1038A000 does not change 0xC.

- Runtime entry0 is 0x785; overlay forced 0x781 (clearing bit2/NS).
- The same DFSR 0xa0e / DFAR 0xc remains.
- The walk does not use the system-memory overlay, or NS alone is insufficient.
- Next: patch the real secure page table/AS.
- Evidence: [evidence/dual-core-cosim.md](evidence/dual-core-cosim.md).

## 1.1.9 — 2026-12-03 (local, not pushed)

Instruction-address overlays at 0x400009B4/0x800009B4 do not change the fault.

- Both were made to return `movs r0,#0`; the same DFSR 0xa0e/DFAR 0xc remains.
- The fetch path bypasses the system-memory overlays, or 0xC is not caused by
  that instruction.
- Evidence: [evidence/dual-core-cosim.md](evidence/dual-core-cosim.md).

## 1.1.8 — 2026-12-03 (local, not pushed)

PA overlays at 0xC/0x8000000C do not affect the 0xC data abort.

- Overlaid `0x0C` and `0x8000000C` with zeros, and `0x800009B4` with
  `movs r0,#0`; the same DFSR `0xa0e`/DFAR `0xc` remains.
- The fault is in the page-table walk/translation, before a MemoryRegion.
- Next: change the guest page table or patch the real DRAM copy.
- Evidence: [evidence/dual-core-cosim.md](evidence/dual-core-cosim.md).

## 1.1.7 — 2026-12-03 (local, not pushed)

Patching the bootrom file at `0x9B4` does not affect the running copy.

- A-core still executes `ldr r0,[r5]` at `0x400009B4`; b1330 copies/overrides
  the bootrom into DRAM.
- Next: patch the runtime DRAM copy or the page table, not `bootrom_seg3.bin`.
- Evidence: [evidence/dual-core-cosim.md](evidence/dual-core-cosim.md).

## 1.1.6 — 2026-12-03 (local, not pushed)

The T-Monitor is an exception fallback: the boot aborts at VA 0xC.

- The monitor is called after the exception dump strings and `0x40000224`.
- First CPU0 Data Abort: PC around `0x400009B4`, DFSR `0xa0e`, DFAR `0xc`.
- The old "one non-fatal data abort" is actually what prevents T-Kernel entry.
- Next: fix the `VA 0xC` fault/mapping instead of hunting monitor commands.
- Evidence: [evidence/dual-core-cosim.md](evidence/dual-core-cosim.md).

## 1.1.5 — 2026-12-03 (local, not pushed)

T-Monitor is now interactive over serial.

- Point the monitor service pointer at the console stub and add a chardev RX
  handler feeding console_rx.
- TM> prompt, echo, Help(H) and illegal-command handling are verified.
- Only Help/H is accepted; Exit/help/exit are illegal, so T-Kernel is
  not entered by those commands.
- Next: find the monitor return/Exit path or the real T-Kernel entry.
- Evidence: [evidence/dual-core-cosim.md](evidence/dual-core-cosim.md).

## 1.1.4 — 2026-12-03 (local, not pushed)

Reverse the console stub ABI; the simplified object is invalid.

- Stub expects [r0+4] count, [r0+8] data pointer, [r0+0xC] result
  pointer, not a device handle.
- Current obj[1]=1, obj[3]=0 would write the result to address 0.
- A real service object/method table is required, not a fake object.
- Evidence: [evidence/dual-core-cosim.md](evidence/dual-core-cosim.md).

## 1.1.3 — 2026-12-03 (local, not pushed)

Post-monitor console object hook installs, but serial is still silent.

- At the monitor PC range the machine writes object/stub/slots into DRAM and
  maps console registers at `0x800F0200`; the log confirms installation.
- No `TM>` prompt or echo appears, so the simplified object/device/service
  binding is still wrong.
- Next: reverse the real object/device layout and service/stub contract.
- Evidence: [evidence/dual-core-cosim.md](evidence/dual-core-cosim.md).

## 1.1.2 — 2026-12-03 (local, not pushed)

The T-Monitor's console object is empty, so serial input/output is dead.

- `0x40001EB2` reads `[0x4007C3D0]` -> object+4 -> `0x400286D0`.
- `0x40001EDC` writes via `[0x4007C3D0]` -> object+4 -> `0x40028708`.
- Stock leaves the object pointer zero; serial has no prompt/echo, so `Exit`
  was never the issue.
- Next: install a post-monitor console object without changing the stock boot
  path.
- Evidence: [evidence/dual-core-cosim.md](evidence/dual-core-cosim.md).

## 1.1.1 — 2026-12-03

Map the boot monitor's T-Monitor command loop; serial `Exit` does not leave it.

- `0x400022F8` is Thumb code; the prompt is `"\nTM> "` at `0x40002459`,
  with `"\nIllegal command."` and `"\nExit system."`.
- Sending `Exit\r` over a unix serial socket does not leave `0x40002302`;
  no `FirstLoad`/`init_kernel` appears.
- Next: locate the UART input path and real command table.
- Evidence: [evidence/dual-core-cosim.md](evidence/dual-core-cosim.md).

## 1.1.0 — 2026-12-02

Stock A/M co-sim gets an explicit mailbox/doorbell observation hook.

- A15 PC in the monitor window writes `"A15!"` at mbox offset 0.
- M4 PC at idle `0xC05E` writes `"M4OK"` at offset 8.
- When both are seen, offset `0x10` is set as a doorbell/visible flag.
- Stock A/M run yields `A15!....M4OK....` with doorbell=1.
- This is a machine-level co-sim hook, not native stock firmware behavior.
- Evidence: [evidence/dual-core-cosim.md](evidence/dual-core-cosim.md).

## 1.0.4 — 2026-12-02

Conclude that stock firmware has no native custom-mailbox access.

- A-core monitor and M-core idle are reached, but neither accesses
  `0x900F0000`, `0x30000000`, or `0x21100000`.
- No consistent cross-core shared write is observed.
- Any further mailbox work must be an explicitly marked stock hook, separated
  from native results.
- Evidence: [evidence/dual-core-cosim.md](evidence/dual-core-cosim.md).

## 1.0.3 — 2026-12-02

Stock A/M run leaves the custom mailbox zero.

- A-core monitor and M-core idle are reached in one process, but neither stock
  firmware writes `0x900F0000` or `0x30000000`.
- The custom mailbox is not part of the observed stock boot path.
- Next: find the real shared address/doorbell or add an explicitly marked
  minimal stock hook.
- Evidence: [evidence/dual-core-cosim.md](evidence/dual-core-cosim.md).

## 1.0.2 — 2026-12-02

Final stock A/M verification in one QEMU process.

- A-core: `0x40028FF8` then monitor `0x40002302`.
- CPU0: the known one non-fatal data abort (`DFAR=0xC`); CPU1: 0; CPU2
  (M4): 0 and idle `0xC05E`.
- Shared mailbox stays zero: stock firmware does not use the custom mailbox.
- Evidence: [evidence/dual-core-cosim.md](evidence/dual-core-cosim.md).

## 1.0.1 — 2026-12-02

Verify the A-core-machine mailbox alias from the embedded M4.

- Prefill `0x900F0000` with `DERM`; boot `mcore-image=m_ack.bin`.
- M4 sees byte 0 and writes `ACKM` at `0x30000008`; the shared file shows
  `DERM....ACKM`.
- This proves the A-core mbox and M4 alias are one host page, but stock
  firmware still does not use it.
- Evidence: [evidence/dual-core-cosim.md](evidence/dual-core-cosim.md).

## 1.0.0 — 2026-12-02

Stock A-core reaches stage-2/monitor with stock M-core idle in one QEMU
process.

- Critical MIDR correction: the A-core gate needs `midr=0x000FC0F4`, not
  `0x410FC0F4`; the latter branches to the `0x1037D040` WFI loop.
- A-core CPU creation now sets this MIDR by default.
- Run `nikon-d850` with `mcore-image=a1330_norm.bin -smp 3` (2 A15 + M4):
  - CPU0 A15 reaches `0x40028FF8` then monitor `0x40002302`;
  - CPU1 A15 has 0 exceptions;
  - CPU2 M4 has 0 exceptions and idles at `0xC05E`.
- CPU0 still has the known single non-fatal data abort (`DFAR=0xC`).
- Stock firmware does not yet use the custom mailbox/doorbell.
- Evidence: [evidence/dual-core-cosim.md](evidence/dual-core-cosim.md).

## 0.9.0 — 2026-12-02

Reverse path runs: `nikon-d850` with an embedded Cortex-M4 in one process.

- Add `mcore-image=PATH` to the A-core machine; one A15 + one M4 with
  `-smp 2`.
- The M4 child has flash/SRAM/clock/command/probe and a big-endian
  VTOR/CPACR shim; it reaches idle `0xC05E` with zero exceptions.
- A-core runs in the same process with zero exceptions, currently around
  `0x1037D040`; it has not reached the monitor yet.
- No `0x21100020` external abort on this path.
- Evidence: [evidence/dual-core-cosim.md](evidence/dual-core-cosim.md).

## 0.8.8 — 2026-12-02

A-core machine already has the `0x21100000` model (`reset2110`).

- `nikon-d850` maps `reset2110` at `0x21100000`, `bootstatus2` at
  `0x51100000`, and `reg3000` at `0x30001000`.
- The mcore machine lacks these semantics; the `0x21100020` abort is likely
  not just a page-table/PA issue.
- The reverse path should reuse the A-core machine's reset2110/bootstatus2.
- Evidence: [evidence/dual-core-cosim.md](evidence/dual-core-cosim.md).

## 0.8.7 — 2026-12-02

Record the A-core-machine + M4 CPU-count constraint.

- `arm_load_kernel` creates A15s from `machine->smp.cpus`; adding an
  `ARMv7MState` creates one more context.
- `-smp 1` -> 1 A15 + M4 but TCG max_ctxs=1; `-smp 2` -> 2 A15 + M4 but
  max_ctxs=2.
- The reverse path needs manual A15 creation + `smp.cpus=2` for TCG, then M4.
- Evidence: [evidence/dual-core-cosim.md](evidence/dual-core-cosim.md).

## 0.8.6 — 2026-12-02

QOM `has_el3`/`secure-memory` settings do not change the A-core abort.

- Set both fields and QOM properties before realize.
- Same `DFSR 0xa10`, `DFAR 0x21100020`; A-core secure AS path is still not
  what the guest expects.
- Evidence: [evidence/dual-core-cosim.md](evidence/dual-core-cosim.md).

## 0.8.5 — 2026-12-02

A-core-on-mcore-machine property fixes are exhausted.

- Tried EL3, secure_memory, system/short page-table overlays, non-secure,
  IO vs RAM; all yield the same `0x21100020` external abort.
- Switch direction: use the working `nikon-d850` A-core machine and add an
  ARMv7M/M4 child + shared mailbox.
- Evidence: [evidence/dual-core-cosim.md](evidence/dual-core-cosim.md).

## 0.8.4 — 2026-12-02

Enabling EL3/secure_memory does not change the `0x21100020` abort.

- Set `a15->has_el3 = true` plus `secure_memory = get_system_memory()`.
- Same external abort; `cpu-secure-memory-0` still displays empty in QMP.
- A simple secure-AS/EL3 property fix is exhausted for this path.
- Evidence: [evidence/dual-core-cosim.md](evidence/dual-core-cosim.md).

## 0.8.3 — 2026-12-02

Populate both A15 `memory` and `secure_memory` roots; the abort is unchanged.

- `acs->memory = get_system_memory()` and
  `a15->secure_memory = get_system_memory()`.
- Still `DFSR 0xa10`, `DFAR 0x21100020`.
- The remaining issue is not an empty secure AS root; next is the actual
  descriptor/memory-type path.
- Evidence: [evidence/dual-core-cosim.md](evidence/dual-core-cosim.md).

## 0.8.2 — 2026-12-02

A-core secure AS / page-table walk still does not see the system overlays.

- Set `acs->memory = get_system_memory()` before realize so the secure AS
  inherits system memory; the `0x21100020` external abort is unchanged.
- Tested a short-descriptor section overlay at `0x10389844` (`0x51000701`);
  also no change, then removed.
- The walk is not using the system-memory overlay, or the descriptor path is
  different.
- Evidence: [evidence/dual-core-cosim.md](evidence/dual-core-cosim.md).

## 0.8.1 — 2026-12-02

A-core must stay secure; forcing SCR.NS=1 breaks early boot.

- A-core state: CPSR `0x600000d7`, SCR=0, TTBR0_S `0x10389000`.
- Setting `SCR.NS=1` causes an early Undefined Instruction at `0x177C4`.
- Therefore `0x21100020` still needs correct secure address-space/descriptor
  handling, not a simple non-secure switch.
- Evidence: [evidence/dual-core-cosim.md](evidence/dual-core-cosim.md).

## 0.8.0 — 2026-12-02

Stock M-core now initializes cleanly to idle; correct a1330 base is `0x20`.

- The a1330 vector table is at file offset `0x20` (SP `0x2000FA30`, reset
  `0xC20D`), not `0xD0`.
- Correct image: `src[0x20:0x100000+0x20]`; no vector copy is needed.
- `runs/a1330_norm.bin` replaced with this image.
- M-core alone: 0 exceptions, reaches idle `0xC05E`.
- Single machine: CPU1 (M-core) 0 exceptions and idle; CPU0 (A-core) still
  hits the `0x21100020` external abort.
- Evidence: [evidence/dual-core-cosim.md](evidence/dual-core-cosim.md).

## 0.7.11 — 2026-12-02

Forcing the `0x1038a840` page-table entry to NS=1 has no effect.

- A temporary 8-byte overlay returned `0x0040000051000429`.
- The same external abort (`DFSR 0xa10`, `DFAR 0x21100020`) remains; the
  overlay was removed.
- The page-table read is not using that system-memory overlay, or the abort
  is not decided by NS alone.
- Evidence: [evidence/dual-core-cosim.md](evidence/dual-core-cosim.md).

## 0.7.10 — 2026-12-02

Secure-AS alias attempt does not work.

- Tried `cpu_address_space_init(acs, 1, "a15-secure", get_system_memory())`.
- QEMU creates the CPU but produces no A-core translation/log; reverted.
- Next: descriptor NS/attribute bits or the A-core machine path.
- Evidence: [evidence/dual-core-cosim.md](evidence/dual-core-cosim.md).

## 0.7.9 — 2026-12-02

The fault is a synchronous external abort on a normal 32-bit store.

- Faulting instruction: `str r1,[r0,#0x20]` at `0x1037F334`, `r0=0x21100000`.
- DFSR `0xa10` has FS `0x10` (synchronous external abort), not a
  translation/permission/access-flag fault.
- Translation succeeds; the remaining issue is descriptor memory
  type/secure/attribute handling.
- Evidence: [evidence/dual-core-cosim.md](evidence/dual-core-cosim.md).

## 0.7.8 — 2026-12-02

Replacing `0x51000000` with RAM does not change the `0x21100020` data abort.

- Same DFSR 0xa10 / DFAR 0x21100020.
- Therefore this is not an IO-region access-size/attribute issue; look at the
  page-table permissions / secure address space / fault type.
- Evidence: [evidence/dual-core-cosim.md](evidence/dual-core-cosim.md).

## 0.7.7 — 2026-12-02

Decode the A-core LPAE entry at `0x1038a840`: `VA 0x21100000` maps to
PA `0x51000000`.

- Earlier "index 0x211 / no mapping" was a 1 MiB-section misread; the first
  level index is 0, second level is 0x108.
- `entry & 0x0000FFFFFFFFF000 = 0x51000000`; QEMU has `a15_mmio9` there,
  yet the access still data-aborts (DFSR 0xa10).
- So this is a descriptor attribute/permission/secure-AS issue, not a
  missing PA region.
- Evidence: [evidence/dual-core-cosim.md](evidence/dual-core-cosim.md).

## 0.7.6 — 2026-12-02

A-core `0x21100000` has no level-1 mapping; aux RAM alone cannot help.

- Read `0x10389840` (index `0x211` for VA `0x21100000`): zero.
- The fault is therefore a missing guest page-table entry, not a QEMU
  MemoryRegion gap.
- Next: add/patch the page-table entry or switch to the A-core machine's full
  page-table fixture.
- Evidence: [evidence/dual-core-cosim.md](evidence/dual-core-cosim.md).

## 0.7.5 — 2026-12-02

`0x21100020` still aborts; the level-2 table is not a simple identity map.

- Read level-2 entries at `0x1038a840` (`0x0040000051000409`, ...), which do
  not match a plain 2 MiB identity block.
- Adding RAM at `0x21000000` alone is insufficient.
- Next: follow the descriptor to the real next level/PA, or use the full
  A-core page-table fixture.
- Evidence: [evidence/dual-core-cosim.md](evidence/dual-core-cosim.md).

## 0.7.4 — 2026-12-02

A-core passes the bootarg peer wait; next fault is `0x21100020`.

- Bootarg is now an IO peer returning 1 at `0x45C`/`0x460`; A-core leaves the
  wait and establishes TTBR0/TTBR1.
- Added aux RAM at `0x30000000` and `0x21000000`.
- A-core reaches `0x1037F334`, then data-aborts at `0x21100020`; the aux RAM
  alone does not fix it, so the `0x21100000` VA→PA entry is next.
- Evidence: [evidence/dual-core-cosim.md](evidence/dual-core-cosim.md).

## 0.7.3 — 2026-12-02

A-core passes the `0x800E845C`/`0x800E8460` bootarg wait.

- Added the `0x220` bit3 ready value and the `0x51000000`/`0x57100000`
  pages.
- A-core reaches `0x1037CC7C` and waits for both `0x800E845C` and
  `0x800E8460`; only `0x45C` was set.
- Setting `0x800E8460 = 1` clears the wait; A-core now runs around
  `0x1037CC84`/`0x1037EAxx` without a CPU0 exception, still short of
  stage-2/monitor.
- Evidence: [evidence/dual-core-cosim.md](evidence/dual-core-cosim.md).

## 0.7.2 — 2026-12-02

A-core continues through more status/MMIO pages to `0x1037E94C`.

- `0x54007000` and `0x54080018` bit0 return ready.
- Added `0x51000000`/PA `0x91000000` and `0x57100000`/PA `0x97100000`.
- A-core now reaches `0x1037E94C` with no CPU0 exception; still short of
  stage-2/monitor.
- Evidence: [evidence/dual-core-cosim.md](evidence/dual-core-cosim.md).

## 0.7.1 — 2026-12-02

A-core advances from `0x1037EB78` to `0x1037F1A0`.

- The loop actually polls `0x5400101C` (`mmio6`), not `0x5430001C`; giving
  `mmio6` the status model lets A-core leave it.
- Next first failure was DFAR `0x51200014`; adding the `0x51200000` /
  `0x91200000` page lets A-core continue to `0x1037F1A0`.
- No CPU0 exception at the current point; still short of stage-2/monitor.
- Evidence: [evidence/dual-core-cosim.md](evidence/dual-core-cosim.md).

## 0.7.0 — 2026-12-02

Fix the stale QEMU build; A-core now leaves the timer loop and reaches the
`0x5430001C` status poll.

- The overlay had failed to compile (`exec/address-spaces.h` missing); runs
  were using an old binary.
- Use `system/address-spaces.h`, add the MMIO write forward declaration.
- With the real binary, `a15-timer` reads are hit and A-core advances to
  `0x1037EB78` polling `0x5430001C` bit 31.
- Added a status model returning `0x80000000` for the observed offsets; the
  loop is still observed, so the next check is whether those reads hit.
- Evidence: [evidence/dual-core-cosim.md](evidence/dual-core-cosim.md).

## 0.6.9 — 2026-12-02

Add an identity alias for the A-core timer; it still does not hit.

- `0x51300000` aliases the timer region at `0x91300000`.
- The timer read count remains zero and A-core still appears at
  `0x1037EB18`.
- QMP shows A-core in Thumb state at `0x1035A4AA`, so the ARM loop
  disassembly may not describe the actual execution; next is repeated
  PC/PSR sampling and Thumb re-disassembly.
- Evidence: [evidence/dual-core-cosim.md](evidence/dual-core-cosim.md).

## 0.6.8 — 2026-12-02

QMP snapshot shows A-core at `0x1035A4AA` in Thumb state (`PSR=0x600000f3`,
T=1), not only at the ARM timer loop.

- This suggests an exception/exception-return path, so the next step is the
  actual CPU state/vector at that PC, not another timer register.
- Evidence: [evidence/dual-core-cosim.md](evidence/dual-core-cosim.md).

## 0.6.7 — 2026-12-02

Read A-core LPAE table: VA `0x40000000..0x7fffffff` maps to PA
`0x80000000..0xbfffffff`.

- QMP `xp 0x10389000` entry 1 = `0x80000701`; `0x51340000` therefore maps to
  PA `0x91340000`, not identity.
- Moved A-core MMIO pages to the PA window (`0x912d0000`, `0x9e001000`,
  `0x94300000`, `0x95000000`, `0x94000000`, `0x91300000`).
- A-core is still at `0x1037EB18` and the timer model is still not hit;
  the next issue is the actual CPU/exception state at that point.
- Evidence: [evidence/dual-core-cosim.md](evidence/dual-core-cosim.md).

## 0.6.6 — 2026-12-02

Link the A15 CPU to system memory; timer still not hit.

- QMP `info mtree` showed `cpu-memory-0` empty for the manually created A15.
- Set `CPUState.as = &address_space_memory` after realize; A-core still polls
  `0x51340008`, and the timer model is not reached.
- Next: read TTBR/SCTLR or create an explicit CPU AddressSpace.
- Evidence: [evidence/dual-core-cosim.md](evidence/dual-core-cosim.md).

## 0.6.5 — 2026-12-02

Record the Z9-style direction and the current A-core timer blocker.

- D850 moves to original-entry + first-unknown-MMIO-stop + peer/breakpoint
  methodology.
- Stock A-core passes the low-RAM Prefetch Abort and sits at `0x1037EB18`
  polling `0x51340008`.
- Next focus: TTBR0/TTBR1, SCTLR.M, exception level, and the `0x51340000`
  VA→PA mapping.
- Pages: [evidence/z9-method.md](evidence/z9-method.md),
  [evidence/z9-method.en.md](evidence/z9-method.en.md).

## 0.6.4 — 2026-12-02 (local, not pushed)

A-core advances through the first MMIO pages, then stops at the timer poll.

- Correct DRAM mapping: `0x90000000` DRAM, `0x80000000` page-table alias.
- First-unknown pages modeled at `0x512D0000`, `0x5E0014EC`,
  `0x543001E4`, `0x550x0000`, `0x54003000`, `0x51340000`.
- A-core now sits at `0x1037EB18`, polling `0x51340008`; no CPU0 exception.
- The timer model is not hit (`a15-timer` count 0), so MMU/PA translation is
  the next blocker, not another register.
- Evidence: [evidence/dual-core-cosim.md](evidence/dual-core-cosim.md).

## 0.6.3 — 2026-12-02 (local, not pushed)

A15 MIDR is now set, but stock A-core still aborts.

- Create A15 with `midr=0x410FC0F4` before realize.
- A-core reaches the MIDR check at `0x1037CC0C`; then takes a Prefetch
  Abort with IFAR at the end of the mapped low RAM (`0x10000`, `0x100000`,
  `0x200000` as the region grows).
- No `0x40028FF8`/monitor; stock A-core still needs the correct exception
  vectors/low-RAM environment.
- Evidence: [evidence/dual-core-cosim.md](evidence/dual-core-cosim.md).

## 0.6.2 — 2026-12-02 (local, not pushed)

Stock A-core + stock M-core single-machine attempt; not working yet.

- Added A15 stock mode: b1330 flash at `0x10000000`, bootrom at
  `0x40000000`, 128 MiB DRAM at `0x80000000`, bootarg/peer page at
  `0x800E8000`, reset `0x1037CBA8`.
- A15 CPU creation succeeds, but the run does not reach monitor
  `0x40002302`; M-core CPU1 produces an exception storm; mailbox stays zero.
- The A15+M4 test handshake remains the working single-machine result.
- Evidence: [evidence/dual-core-cosim.md](evidence/dual-core-cosim.md).

## 0.6.1 — 2026-12-02 (local, not pushed)

Stock M-core runs alongside an A15 test payload in the same QEMU process.

- Normalized a1330 for the M-core machine: vector copied to 0, reset entry
  `0xC22D` (Thumb `0xC22C`).
- `-M nikon-d850-mcore,...,a15-image=a_pollack.bin -smp 2 -kernel
  a1330_norm.bin` runs stock M-core hardware init (`0xC2D0`) while the A15
  test writes `DERM/ADOK`.
- Stock M-core does not know the custom mailbox, so no `ACKM`.
- Evidence: [evidence/dual-core-cosim.md](evidence/dual-core-cosim.md).

## 0.6.0 — 2026-12-02

Single QEMU heterogeneous A15+M4 test handshake works.

- `nikon-d850-mcore` gains `a15-image=PATH`: an A-core payload at
  `0x10020000`, an mbox alias at `0x900F0000`, and a `cortex-a15` CPU.
- Requires `-smp 2`; otherwise TCG hits the `tcg_max_ctxs` assertion.
- A→M→A result in one QEMU process:
  `DERM ADOK ACKM COOK`.
- This is still a test-payload handshake, not stock b1330/a1330 integration.
- Evidence: [evidence/dual-core-cosim.md](evidence/dual-core-cosim.md).

## 0.5.3 — 2026-12-02 (local, not pushed)

Single-QEMU heterogeneous attempt blocked at A15 CPU creation.

- Added `a15-image=PATH` to `nikon-d850-mcore`, mapping an A15 payload at
  `0x10020000` and an mbox alias at `0x900F0000`.
- The build succeeds, but creating the `cortex-a15` CPU fails with
  `DEVICE: Object ... is not an instance of type device` (qdev.h:78).
- The two-process A→M→A handshake remains working; the single machine does
  not start yet.
- Evidence: [evidence/dual-core-cosim.md](evidence/dual-core-cosim.md).

## 0.5.2 — 2026-12-02 (local, not pushed)

Minimal A→M ready/ack handshake over the shared mailbox.

- A-core writes `0x4D524544` ("ready") at offset 0 and `0x4B4F4441`
  ("done") at offset 4.
- M-core polls byte 0 at `0x30000000` for `0x44`, then writes `0x4D434B41`
  ("ACKM") at offset 8.
- Resulting file: `4445524d 41444f4b 41434b4d`.
- This is guest-to-guest, not yet stock firmware; A does not yet poll the ACK.
- Evidence: [evidence/dual-core-cosim.md](evidence/dual-core-cosim.md).

## 0.5.1 — 2026-12-02 (local, not pushed)

Guest code writes the shared mailbox on both sides.

- A-core ARM stub writes `0x900F0000/4`.
- M-core Thumb stub writes `0x30000004` byte-by-byte.
- Both write the same host file `/dev/shm/d850-mbox`; the values are visible.
- A-core `mbox=` currently maps only in the bootrom path, so the test supplies
  `bootrom_seg3.bin`.
- Still missing: a real ready/cmd/ack protocol, stock-firmware hooks, and the
  single-machine A15+M4 scaffold.
- Evidence: [evidence/dual-core-cosim.md](evidence/dual-core-cosim.md).

## 0.5.0 — 2026-12-02 (local, not pushed)

a1330 is BE8; no existing cross-core fixed addresses.

- Thumb instructions are little-endian, but a1330 literals/data are big-endian.
- Correct peripheral literals: `0x400F2000/2004/3000`.
- a1330 has no `0x400E8450`; b1330 has no `0x400F2000/3000`, so the two sides
  do not reference each other's bootarg blocks.
- Cross-core co-sim therefore needs an explicit mailbox/shared page.
- Evidence updated in [evidence/a1330-extract.md](evidence/a1330-extract.md).

## 0.4.9 — 2026-12-01 (local, not pushed)

Dual-process shared-file mailbox plumbing works.

- Added `mbox=PATH` to both `nikon-d850` and `nikon-d850-mcore`.
- A-core maps it at `0x900F0000`; M-core at `0x30000000`; both use
  `RAM_SHARED` on the same host file.
- `-device loader` writes from either side are visible to the other
  (`0x11223344` / `0xAABBCCDD`).
- This only validates the host shared page; guest-side ready/cmd/ack and the
  single-machine A15+M4 scaffold are still pending.
- Evidence: [evidence/dual-core-cosim.md](evidence/dual-core-cosim.md).

## 0.4.8 — 2026-12-01

Document the unverified dual-core co-simulation hypothesis (Chinese/English).

- A-core and M-core may wait for each other; single-core runs stop at the
  monitor and idle respectively.
- UART is probably logging, not the handshake; shared RAM +
  doorbell/interrupt is more likely.
- Plan: two-process co-sim with a polled mailbox first, then a single
  heterogeneous A15+M4 QEMU machine.
- Pages: [evidence/dual-core-hypothesis.md](evidence/dual-core-hypothesis.md),
  [evidence/dual-core-hypothesis.en.md](evidence/dual-core-hypothesis.en.md).

## 0.4.7 — 2026-12-01 (local, not pushed)

Extract a1330 and confirm the M-core hardware-boot path.

- `runs/a1330_0131.bin` = file `[0xB0,0x1000B2)`, 1,048,578 B,
  SHA-256 `a2c6722f...5ccd176c`.
- Vector at file `0xD0`: SP `0x2000FA30`, reset `0xC20D`; reset code at
  file `0xC22C` calls `0xC2CE` (register `0x04200F40`) and `0x177E4`
  (polling/bit setup).
- a1330 contains no `T-Kernel`/`Fenestra`/`wma` strings; it is the M-core
  hardware path, not the Fenestra loader.
- Evidence: [evidence/a1330-extract.md](evidence/a1330-extract.md).

## 0.4.6 — 2026-12-01 (local, not pushed)

Correct the working-loader module attribution: it is **wma**, not a1330.

- Full container ranges: a1330 `[0xB0,0x1000B2)`, wma
  `[0x1000B2,0x1D79DD)`, tpj `[0x1D79DD,0x1E59DF)`, b1330
  `[0x1E59DF,EOF)`.
- `full 0x545A1F` is inside **wma**; a1330 ends at `0x1000B2`.
- Extracted `runs/a1330_0131.bin` (1,048,578 B): it begins with the b1330
  TOC record, then a1330 vectors at `0xD0`; reset value `0xD4` is
  big-endian `0xC20D`.
- No T-Kernel/Fenestra strings in a1330; it is not the Fenestra loader.

## 0.4.5 — 2026-11-30 (local, not pushed)

Firmware-first: the real service slot value is `0x400288F8`.

- b1330 `0x117B30A0` writes `[0x4007C5D0] = 0x400288F8`;
  `0x117B30A8` clears it to 0.
- `0x400288F8` dispatches through the table at `0x103A4FA0`.
- Opcode `0x80200100` indexes entry `0x20` → `0x40002807`.
- Returning the real dispatcher pointer still leaves `!ERROR! init_kernel`;
  `0x40002807` is not reached, so the fake device object/table path is still
  incomplete.
- Evidence updated in [evidence/console-dram.md](evidence/console-dram.md).

## 0.4.4 — 2026-11-30

Cold-jump matrix: no bare entry reaches T-Kernel.

- Tried `0x40004400`, `0x4000445E`, `0x40004492`, `0x400044D6`,
  `0x4002FE44`, `0x4002FF00`, `0x40028FF8`, `0x40002302` from the boot
  monitor without `console=on`.
- `init_kernel` runs into `0x4094xxxx`; FirstLoad/other entries land in
  exception vectors; stage-2 returns to the monitor.
- Conclusion: cold entry alone cannot bypass the missing context; need the
  real monitor command or real device/service tables.
- Evidence: [evidence/entry-path-matrix.md](evidence/entry-path-matrix.md).

## 0.4.3 — 2026-11-30

The console fixture changes the boot path; `init_kernel` failure is suspect.

- Baseline without `console=on`: stock b1330 + bootrom_seg3 never reaches
  `0x40004400`, `0x40004D78`, or `0x40017576`; it stays in the monitor at
  `0x40002302`.
- With `console=on` and **empty input**, the same run reaches
  `0x40004D78`/`0x40017576` and prints `!ERROR! init_kernel`.
- The fabricated device object `[0x4007C3D0]`/`[0x400E8464]` is what pulls
  boot into that init path.
- Therefore the error is likely a fixture artifact; roll back the console
  fixture before judging `init_kernel`.
- Evidence: [evidence/console-side-effects.md](evidence/console-side-effects.md).

## 0.4.2 — 2026-11-30

Negative result: patching the `0x4000444E` error return does not bypass
`init_kernel`.

- Patched both the b1330 boot-window copy and the bootrom at `0x444E` to
  `movs r0,#0; pop {r4,pc}`; the UART still prints `!ERROR! init_kernel`.
- CPU trace shows the message goes through the T-Kernel SVC path:
  `console stub <- 0x4002872C <- 0x40001F00 <- 0x4000222A <- 0x400291A4`.
- A real bypass must target the SVC/init error path, not that plain return
  branch.
- Evidence: [evidence/console-dram.md](evidence/console-dram.md).

## 0.4.1 — 2026-11-30

Negative result: a generic service stub does not satisfy `init_kernel`.

- Mapped `[0x8007C5D0]` to a `mov r0,#0; bx lr` stub; the `!ERROR!
  init_kernel` text disappeared but a new data abort appeared
  (`R1=0xBB731E58`, `R4=0x000EFC5C`).
- The `0x4007C5D0` service needs real semantics, not a return-zero stub.
- A second stub that zeroes 0x24 bytes at `r0` also halts the guest before the
  shell; this is not a structure-initialisation problem.
- Stubs reverted; evidence updated in [evidence/console-dram.md](evidence/console-dram.md).

## 0.4.0 — 2026-11-29

Remove the non-fatal data abort; expose the real `init_kernel` failure.

- Aliased PA `0x800E8464` to the DRAM word `[0x8007C3D0]` so the boot code's
  second device-object global resolves to the console object.
- No more exception dump; UART now shows:
  ```text
  !ERROR! init_kernel

  TM> Help
  Help(H)
  TM>
  ```
- The shell is stable; the current failure is T-Kernel `init_kernel`.
- Evidence: [evidence/console-dram.md](evidence/console-dram.md).

## 0.3.9 — 2026-11-29

Boot monitor shell works end-to-end on stock b1330.

- The `0x400009B8` abort was `r5 = 0x400E8464` being zero: the boot code
  expects a device-object pointer there.
- Added a 4-byte overlay at PA `0x80000A60` returning the console-object slot
  `0x4007C3D0`, so `r5` resolves to the fabricated console object.
- Normal boot now prints:
  ```text
  TM> Help
  Help(H)
  TM>
  ```
- One non-fatal data abort remains at PC `0x40017576`/LR `0x40028888`;
  the shell still executes commands.
- Evidence: [evidence/console-dram.md](evidence/console-dram.md).

## 0.3.8 — 2026-11-29

DRAM console works: the boot monitor's serial path produces output.

- Moved console object/stub/slots to the DRAM alias (`PA 0x800F0000`,
  `0x800F0100`, `0x800F0300`, TX/RX `0x800F0200`).
- Added 4-byte MMIO overlays for the console literals at PA `0x80001F28`,
  `0x80028704`, `0x8002873C`; a plain DRAM write was overwritten by the guest's
  boot-window copy.
- Normal boot now emits 492 bytes of T-Kernel exception text over the serial
  chardev, proving putc/getc → stub → TX works.
- Remaining: the boot faults at PC `0x400009B8` (`DFAR=0xC`) before the shell
  prompt; inspect that path next.
- Evidence: [evidence/console-dram.md](evidence/console-dram.md).

## 0.3.7 — 2026-11-29

Read-watch confirms the real reset executes the DRAM alias.

- Added `-M nikon-d850,readwatch=on`: 4-byte read probes at PA
  `0x40001F28` and `0x80001F28`, logging PC/address/value.
- Forced one `putc` via a test-only bootrom patch at `0x400022F8`
  (`ldr.w pc,[pc,#0]; .word 0x40001EDC`).
- 2905 reads, **all** hit `0x80001F28`, none hit `0x40001F28`; value
  `0x4007C3D0`, PC `0x40001EDE`/`0x40001EB6`.
- Conclusion: VA `0x40000000` is backed by PA `0x80000000`; console objects,
  shell table and service slot must be placed in DRAM (`0x800Fxxxx` /
  `0x8007Cxxx`), not at `0x400Fxxxx`.
- Evidence: [evidence/readwatch-alias.md](evidence/readwatch-alias.md).

## 0.3.6 — 2026-11-29

Console attempt: `console=on` scaffolding, and why it does not work yet.
Evidence: [evidence/console-attempt.md](evidence/console-attempt.md).

### Added

- `-M nikon-d850,console=on[,console-input=FILE]`: a fabricated console object
  at `0x400F0100` (handle 1), a pointer slot at `0x400F0300`, an ARM stub at
  `0x400F0000` (assembled with `arm-none-eabi-as`) implementing the
  `{handle,len,buf,consumed}` + `0x80840400/0x80830400` device ABI against
  TX/RX registers at `0x400F0200`, and scripted input. Output goes to the
  serial chardev.
- `d850_load_bootrom` now copies the image into RAM at machine init instead of
  registering a rom blob, so init-time literal patches survive reset.

### Measured

- the machine-side self-test reads `0x4007C3D0` back as `0x400f0100`, and the
  guest does translate and execute the `putc`/`getc` blocks;
- but the guest never reads the patched literal (`0x40001F28 = 0xDEADBEE0` is
  never touched) and the stub at `0x400F0000` is never executed, so `uart.log`
  stays at its previous single byte.

### Hypothesis (next)

The guest probably runs a copy of the window in DRAM: M1's TTBR1 maps
`0x40000000..` to physical `0x80000000`, so patches at `PA 0x4000xxxx` would be
invisible. The `d850-watch` "zero writes" result is subject to the same issue.
The next build writes the same poison to `PA 0x80001F28` and sees which one is
read.

## 0.3.5 — 2026-11-29

Boot-monitor control-block write watch: who (never) initialises the shell table,
the console object and the service slot. Evidence:
[evidence/d850-watch.md](evidence/d850-watch.md).

### Added

- `-M nikon-d850,watch=on`: the `0x4007C000..0x4007CFFF` page is served by an
  MMIO overlay that forwards to the bootrom RAM and logs every guest write with
  its PC (`d850-watch: pc=... wr addr=... value=...`), marking the three slots
  (`0x4007C3B8`, `0x4007C3D0`, `0x4007C5D0`) as `hot`.

### Measured

- assisted init validates the probe: it catches the documented
  `0x4007C2E0=0x10` / `0x4007C2E4=1` writes and the stage-2 writes at
  `0x4007C348/34C`, plus a zero-fill of `0x4007C000..0x4007C0B4`.
- a 30 s real reset writes **nothing** in that page, although it reaches
  `0x40028FF8` and the shell loop at `0x40002302`. The console object, the
  shell table and the service dispatch slot are static image data; the code we
  execute never fills them. The registration `ldr r0,=0x4007C3D0; str r4,[r0]`
  exists at `0x400009A2/A4` but is not reached by either path.

### Noted

- `0x40028708` / `0x400286D0` take the device routine from `[0x4007C5D0]`
  (`r0={handle,len,buf,consumed}`, `r1=0x80840400`), so the whole console
  stack is dead while that slot is 0; 72 references to it exist in the window.

## 0.3.4 — 2026-11-29

Add the English counterparts of the 2026-11-28 correction/re-run evidence.

### Added

- `evidence/bootrom-base.en.md`, `evidence/m2-rerun.en.md`: English versions
  of the base correction and the re-run page.
- `evidence/README.en.md`: English evidence index; the Chinese index links the
  English twins and labels them.

### Changed

- `docs/build.md`: test count corrected to 12.

## 0.3.3 — 2026-11-28

Built the overlay from source on this host and re-ran the M2 experiments with
the corrected payload base. Evidence: [evidence/m2-rerun.md](evidence/m2-rerun.md).

### Built

- WSL2 (Ubuntu 22.04 base rootfs imported with `wsl --import`; no admin, no
  Store) + QEMU 11.1.0 `arm-softmmu` + `nikon-d850` overlay → 98 MB
  `qemu-system-arm`, 2131 ninja targets. The recipe and its three gotchas
  (`http` apt mirror, `python3-tomli`, gitlab TLS → pre-seeded `subprojects/`)
  are in [docs/build.md](docs/build.md).

### Measured

- assisted init at `0x1037CE30` (`payload-base=0x10020000`, seg1+2+3 bootrom):
  **0 exceptions**, reaches `0x40028FF8` and `0x10235618`.
- real reset `0x1037CBA8` with `midr=0x410FC0F4`: passes the MIDR gate,
  reaches `0x40028FF8` and the boot-monitor loop at `0x40002302`, 1 data abort
  (`DFAR=0xC`, non-fatal) and **0 undef**.

### Retracted

- 0.1.7/0.1.8 "GUI needs the EXPEED custom cp1 modelled": the `0x10235618`
  `mcrr2 p1` undef does not happen with the correct base — the same literal
  points at a Thumb function entry there.
- `tools/run.py --cpu-extra` added so `midr=...` can be passed through.

### Fixed

- `tools/rebuild_bootrom.py`: a relative `--out` now resolves against the
  current directory (it used to land next to the firmware).

## 0.3.2 — 2026-11-28

Correct the b1330 payload base (`0x10020000`) and the conclusions that
depended on the old `0x10000000` load address.

### Fixed

- `payload-base`: the image is based at `0x10020000`, not `0x10000000`
  (file `0` = VA `0x10020000`). Five independent checks in
  [evidence/bootrom-base.md](evidence/bootrom-base.md): the vector table at
  file 0, the `VBAR=0x10020000` literal, the `{src,dst,len}` segment table,
  the `Help`/`H` string pointers, and the ARM→Thumb veneer target
  `0x10235619` → file `0x215618`.
- `tools/run.py`: `DEFAULT_PAYLOAD_BASE = 0x10020000`,
  `DEFAULT_INIT_ENTRY = 0x1037CE30` (`--init`). Payload VAs in the docs are
  the old labels and are all `0x20000` low.
- `tools/rebuild_bootrom.py` (from `rebuild_40000000.py` v4): segment table
  layout is `sdl` (`{src,dst,len}`); the v3 `dl` default pulled the *next*
  record's `src` into each segment. Segment 3 is `0x1182A0C8` (not
  `0x1180A0C8`). ASCII-safe output (the ✅/⚠ markers crashed GBK consoles),
  truncation warnings, and built-in checks for `0x40028FF8`,
  `[0x400291B8]` and the shell table.

### Retracted (they were `0x20000` artifacts)

- "The reset word `0x1037CBA8` is a boot-service sled, not an entry": with the
  correct base it is file `0x35CBA8` (`ldr pc` → `msr cpsr` → cache/MMU
  setup), and `runs/real-reset-bootram.log` runs through it.
- "`0x400034B8` is a Thumb pointer executed in ARM state": `[0x400291B8]` is
  `0x4000094D` (Thumb), the call is a Thumb `bl`, and the veneer returns to
  `0x4000095A`. The first real undef is `0x10235618`, which only happens with
  the wrong base.
- "The `0x4007C3B8` shell table is all zero / missing": `bootrom_correct.bin`
  simply never included segment 3. With it, the table is
  `{0x117A01F0 "Help", 0x117A01EC "H", 0x40001FD3}` and terminates at the
  next entry — the static shell only has `Help`.

### Noted

- `[0x4007C5D0]` (the service slot used by `0x40028868`) is zero in the image;
  it is filled at run time, so the cold jump to `0x40004400` still dies at
  `blx r3`/`PC=0`.
- `evidence/m2-tkernel.md` rewritten; `evidence/bootrom-base.md` added.

## 0.3.1 — 2026-11-28

M2 cold-jump into T-Kernel init.

- Patched the boot-window source at b1330 `0x22F8` (`movs r0,#0; b.w
  0x40004400`) to skip the shell monitor.
- Real reset executes the T-Kernel init path through `0x40004400`,
  `0x400189A8`, `0x400174A4`, `0x400097C8`, `0x40009750`, `0x40028868`.
- Fails at `0x40028868` (`PC=0`) because a service pointer from the missing
  `0x4007Cxxx` boot-ROM data table is zero.
- Same missing region contains the shell command table (`0x4007C3B8`).

## 0.3.0 — 2026-11-28

M2 command-table boundary.

- The boot shell parser is `0x40001F38`; its command table pointer is
  `0x4007C3B8`, 12-byte entries `{name, alias, handler}`.
- `bootrom_correct.bin` and `bootrom_win.bin` are all-zero at `0x4007C3B8`;
  the command names/handlers are not reconstructed.
- T-Kernel init/start code is present at `0x40004400`/`start_system`, but the
  shell command that reaches it is unknown.
- No framebuffer yet.

## 0.2.9 — 2026-11-28

M2 initial: T-Kernel located in the reconstructed 0x40000000 window.

- Real reset after M1 enters `0x40028FF8` stage-2 and then boot ROM code.
- T-Kernel strings/code are in the 0x40000000 window: `init_kernel`,
  `start_system`, `FirstLoad1/2`, `T-Kernel/OS SVC`.
- Current stop: `0x400022F8` input/command loop (checks 0xD/0xA/8), likely a
  boot monitor rather than the T-Kernel entry.
- One data abort remains at `0x10020010` (`DFAR=0xC`); 6 clock/display
  addresses remain unmodelled; no framebuffer.
- Next: find the monitor command/flag that enters `0x400044xx`/`start_system`,
  or cold-jump the T-Kernel init path.

## 0.2.8 — 2026-11-28

M1 passed: real reset clears `0x1037CD3C` and enters stage-2.

- Secure TTBR0/1: `0x10389000`/`0x10380000`, TTBCR `0xB1003100`.
- `TTBR0_S` level-1 entry[1] maps `0x40000000..0x7FFFFFFF` to physical
  `0x80000000`, so virtual `0x400E8450` is physical `0x800E8450`.
- Added bootarg alias IO at `0x800E8000` (0x458 bytes, priority 2).
- `[0x400E8450]` now reads `0x40708000`; real reset reaches `0x40028FF8`.
- One data abort remains at `0x10020010` (`DFAR=0xC`), not the M1 blocker.
- No framebuffer yet.

## 0.2.7 — 2026-11-26

Assisted GUI cold-call boundary.

- Map `0x80000000..0x90000000` RAM; real-reset unmodelled addresses drop
  from 552 to 6.
- Map `0x54300000` LCD/clock register page.
- `APPMENU 0x1025368C` cold-called in Thumb: 287 TB, 0 exception, 0 MMIO,
  no framebuffer; it is a menu-item state handler.
- `0x1033A3F4` is a callable LCD/clock init (`0x543001E4..0x5430039C`).
- No `0x83DFE000`/`0x86DA0400` writes; no firmware GUI. Cold-call assisted
  route needs a T-Kernel task/menu checkpoint to go further.

## 0.2.6 — 2026-11-24

Map the `0x80000000` DRAM/page-table region.

- Added 128 MiB RAM at `0x80000000..0x90000000`; bootpeer kept at higher
  priority.
- Real reset unmodelled addresses: **552 -> 6**.
- Remaining: `0x51000020`, `0x51200010/14/18`, `0x512D0000`, `0x5E0014EC`.
- Still aborts at `0x1037CD3C` with `r0=0`, `DFAR=0`; runtime bytes match the
  static b1330 code, so this is not relocation.
- No `0x83DFE000` framebuffer writes yet.

## 0.2.5 — 2026-11-24

README/status refresh for the current real-reset blocker.

- Real reset: 552 unique unmodelled addresses; 546 are in
  `0x80000000..0x8070E7xx` (page tables/DRAM), six are clock/display.
- Stage-2 path: zero unmodelled MMIO.
- Current blocker: `0x1037CD3C` `ldrd r6,r7,[r0]` with `r0=0`, `DFAR=0`.
- GUI still requires the `0x80000000` mapping, display init, and a first
  framebuffer write.

## 0.2.4 — 2026-11-23

Real reset reaches the page-table loop; MMU context still missing.

- `0x21100D00` virtual → physical `0x54000D00`; return 0 for offset `0xD00`.
- Real reset now passes `0x1037F34C` and enters `0x1037CCC0`.
- It aborts at `0x1037CD3C` `ldrd r6,r7,[r0]` with `DFAR=0`.
- CPU regs: `R00=0`, `R01=0x40001000`, `R04=0x10380000`.
- Bootarg IO logging shows no access to `0x400E8450` in this path; presetting
  it to `0x40708000` does not help.

## 0.2.3 — 2026-11-23

Boot-context fixture `0x400A761C`.

- The actual stage-2 context literal at `0x10204CF4` is `0x400A7614`;
  `[0x400A761C]` is the flag read before the `blx r0` callback.
- Added `boot-context=on` / `--boot-context`, presetting `[0x400A761C]=1`.
- Result: no data abort, 491 TB, 0 MMIO, halt at `0xFF0` with
  `LR=0x4002BD18`; the stack/LR context is still incomplete.

## 0.2.2 — 2026-11-23

Corrected a1330 extraction and re-scan.

- a1330 payload starts at `0xD0` (after the 32-byte module header), not `0xB0`.
- Re-scan confirms no direct `0x90001046` in a1330; its nine `0x90001040` raw
  hits are instruction bytes (e.g. inside `add.w`), not reliable pointers.
- The missing stage-2 context remains most likely boot-ROM-supplied.

## 0.2.1 — 2026-11-23

Full-firmware scope scan.

- Parsed the full `D850_0131_stock.dec` TOC: a1330 at `0xB0`, wma at
  `0x1000B2`, tpj at `0x1D79DD`, b1330 at `0x1E59DF`.
- No module other than b1330 contains a direct `0x90001046` literal; a1330's
  `0x90001040` hits are mostly instruction bytes, not reliable pointers.
- The missing stage-2 context is therefore more likely boot-ROM-supplied than
  a ready-made module we can load.

## 0.2.0 — 2026-11-23

Worklist MMIO modeling: stage-2 path reaches zero unmodelled accesses.

### Added

- RAM-backed `0x30001000` and `0xC0110000` register/tables blocks.
- Boot RAM moved to `0x40700000..0x4070FFFF`; LPAE tables still at
  `0x40708000`.
- Bootrom window expanded to 7 MiB (`0x40000000..0x406FFFFF`) so code/data
  references at `0x400A7xxx` and `0x404Axxxx` are mapped.
- Low scratch `0x00700000` and clock/PMU `0x2E001000`-style page.

### Result

- `runs/worklist5`: **`mmio_events=0`** on the stage-2 path.
- A single data abort remains: `0x10204D00` `blx r0` jumps to `0x10224918`
  (data), DFAR=`0x1022494D`. This is a function-pointer/context problem, not
  an unmodelled MMIO.

## 0.1.9 — 2026-11-23

Unmodelled MMIO coverage snapshot.

- stage-2 path: 34 unique addresses / 43 accesses.
- real-reset path: 42 unique addresses / 47 accesses.
- union: 76 unique addresses, concentrated in `0x30001000..0x3000108C` (36)
  and `0xC0111400..0xC01118FF` (24); about 7 device blocks remain.
- No `0x83DFE000` framebuffer write yet.

## 0.1.8 — 2026-11-22

CPU-model and cp1 probes.

- Cortex-A7/A9/A15 all fail at `0x10235618`; A9 stops earlier at `0xFE8`.
- Ignoring cp1 in `MCR/MRC/MCRR/MRRC` does not help: the Thumb `0xfc44 0x2100`
  encoding is an EXPEED custom coprocessor, not standard VFP.
- Patching `file 0x235618` to NOP reaches `0x101fc7a8`, then data abort
  (`DFAR=0xE`) because the skipped cp1 did not initialize the pointer.
- Conclusion: GUI requires modeling/deriving the custom cp1, not another
  address patch.

## 0.1.7 — 2026-11-22

Peer handshake and stage-2 VFP boundary.

### Added

- `0x800E8000` peer page: reads at `0x45C/0x460` return 1, so the reset
  handshake at `0x1037CC88` completes.
- `0x51100000` status page (GDU/display ack).

### Result

- Real reset now passes `0x1037CC88` and writes `0x51200010/14/18`; it still
  does not call `0x40028FF8`.
- Host-assisted stage-2 passes the Thumb `bl 0x400034B8` and reaches
  `0x10235618`, where QEMU undefines the VFP `mcrr2 p1,#0,r2,r4,c0`.
  Patching it to NOP reaches `0x10205150 -> 0x101fc7a8`, then a data abort.

## 0.1.6 — 2026-11-22

Real-reset fixtures and display-block probe.

### Added

- Boot RAM at `0x40708000` (64 KiB) and boot-arg page at `0x400E8000` for the
  real `0x1037CCC0` table-page setup.
- Diagnostic free-running counter at `0x51340008` and all-ones GDU/display
  status at `0x54000000..0x571FFFFF`.
- Assisted entry enables VFP/CPACR; `-cpu ...,midr=0x410FC0F4` passes the
  `0x1037CC0C` gate.
- `evidence/real-reset-progress.md`.

### Result

- Real reset now runs past MIDR and writes display/clock registers
  (`0x5502xxxx`/`0x5504xxxx`/`0x5506xxxx`).
- It stops at `0x1037CC88` waiting for `[0x800E845C]/[0x800E8460]`, i.e. the
  boot-ROM/peer handshake; no framebuffer pixels yet.

## 0.1.5 — 2026-11-22

Corrected boot ROM mapping and entry inference (Fenestra live delta).

### Fixed

- The reconstructed window was shifted by `0x20000`. Fenestra live reads give
  `0x40000000 <- file 0x178E290` and `0x4002F100 <- file 0x17BD380`; the hand-off
  entry `0x40028FF8` is file `0x17B7288` and is **ARM**, not the Thumb loop used
  by the earlier ALT build.
- `bootrom-thumb` now defaults off (only for genuinely Thumb windows).

### Added

- VFP/CPACR enable in the assisted entry (the real boot ROM does this).
- `evidence/bootrom-correct-stage2.md`: corrected stage-2 writes
  `0xC0111450/54/58/5C` and `0xC0111880/84`, then undefines on a Thumb pointer
  at `0x400034B8`.
- Real reset trace: `0x1037CBA8` -> `0x1037CBB0`; `0x1037CC0C` is a MIDR gate
  that sends Cortex-A15 to WFI at `0x1037D040`.

## 0.1.4 — 2026-11-22

Reconstructed boot ROM loader and first stage-2 run.

### Added

- Machine options `bootrom=FILE`, `bootrom-tables=on`,
  `bootrom-tables-base=`, `bootrom-arg=`, and `bootrom-thumb=on`.
- `--bootrom` / `--boot-tables` / `--boot-tables-base` / `--boot-arg` in
  `tools/run.py`.
- `evidence/bootrom-alt-stage2.md`: ALT window (from `b1330` offsets
  `0x17AE290` + `0x17DD380`) executes real Thumb code at `0x40028FF8`.

### Result

- init runs with 0 exceptions using `[0x400E8450]=0x00708000` and LPAE tables at
  `0x40708000`;
- stage-2 enters `0x40028FF8 -> 0x40028FCC -> 0x10020010`, then data abort
  (`DFAR=0x2`): the window content is plausible, but the boot-ROM hand-off
  entry/relocation (and `r2`) is still missing.

## 0.1.3 — 2026-11-20

Display/GUI boundary and M-core status.

### Added

- `docs/display.md`: current execution ceiling (`0x40028FF8`), static display
  code evidence (`PLL_LCD`/`TFT`/`EGL`/`DMP`/`HDMI`/menu strings), the fact that
  D780's display blocks have zero hits in `b1330`, and what the host-side LCD
  dump can and cannot prove.
- `evidence/lcd-testcard.md` + `evidence/lcd-testcard.png`: a 320×240 ARGB test
  card proves the RAM→PPM path; it is host-written, not firmware UI.
- README/status now list the M-core track and the GUI/LCD boundary.

### Noted

- The M-core track (`nikon-d850-mcore`, `docs/mcore.md`/`.en.md`, 2026-11-18)
  was added after 0.1.2 without a changelog entry; it boots a1330 to idle
  `0xC05E` but has no found console TX or display path.

## 0.1.2 — 2026-11-16

Boot ROM size estimate and acquisition plan.

### Added

- `docs/bootrom.md`: distinguishes the `0x40000000` runtime window from the
  physical mask ROM; estimates ≥184 KiB from the vectors, ≥263 KiB from the
  in-image region table (`0x40000000+0x2F0D8`, `0x4002F100+0x12BA8 =
  0x40041CA8`), recommends a 512 KiB dump, and lists what each artifact alone
  can and cannot reach.
- README/docs now link the estimate and the recommended dump ranges.

## 0.1.1 — 2026-11-16

Open-source and legal documentation completion.

### Added

- `LEGAL.md`: bilingual legal/compliance notice (non-affiliation, firmware
  copyright/EULA, reverse engineering and anti-circumvention, no warranty,
  export control, privacy, third parties, notifications).
- `CONTRIBUTING.md` and `CONTRIBUTING.en.md`: prohibited-content list, DCO 1.1
  sign-off, testing and privacy rules.
- `SECURITY.md`: scope, private reporting, response expectations, good-faith
  research and the QEMU security-boundary warning.
- `CODE_OF_CONDUCT.md`, `.github/PULL_REQUEST_TEMPLATE.md` and issue templates
  with firmware/key warnings.
- Explicit copyright and GPL-2.0-or-later statements in `NOTICE.md` and the
  READMEs.

### Changed

- Expanded `NOTICE.md` with license scope, upstream attribution, third-party
  components and trademark/firmware boundaries.
- README license sections now link the legal, contribution and security docs.

## 0.1.0 — 2026-11-16

Initial D850 split from the D750-QEMU method.

### Added

- `nikon-d850` QEMU machine (QEMU 11.1.0 overlay), compiled and run.
- D850 profile defaults: `payload-base=0x10000000`,
  `entry=0x1037CBA8`, 32 MiB flash window, `cortex-a15`.
- Diagnostic handler RAM at `0x40000000` and the `e5-tables` LPAE identity
  fixture (two 4-entry level-1 tables at `0x40000000`/`0x40001000`).
- `tools/run.py` runner with exception/MMIO/halt summaries and
  `--init` / `--e5-tables` experiment switches.
- Host-side tests for the overlay installer and the runner parsers.
- `docs/status.md`, `docs/boot-chain.md`, `docs/build.md`, and four
  reproducible evidence pages in `evidence/`.

### Findings

- The D850 reset word `0x1037CBA8` is a boot-service sled, not a reset
  handler; with the assisted stack it pops to PC=0.
- The in-image init at `0x1035CE30` programs `TTBCR=0xB1003104` (EAE=1),
  `TTBR1=0x40000000`, `TTBR0=0x40001000`, enables the MMU
  (`SCTLR=0x1005`) and sets `VBAR=0x10020000`.
- Without boot-ROM LPAE tables the next fetch faults at `0x1035D5D4`;
  QEMU's table walk reads `0x40000000`/`0x40001000` with size 8.
- A correct LPAE identity fixture yields **0 exceptions**; the init runs to
  `bx ip` at `0x40028FF8`. The hand-off target is empty handler RAM, so the
  missing piece is the boot ROM code/services in the `0x40000000` bank.
- Cortex-A9 faults with an undefined instruction on the 64-bit TTBR `mcrr`
  at `0x1035D45C`, confirming the LPAE requirement.
