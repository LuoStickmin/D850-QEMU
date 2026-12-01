# Hypothesis: A-core and M-core may need to run together (2026-12-01)

## Status

**Unverified hypothesis, not a conclusion.**

## Hypothesis

The D850 A-core (b1330) and M-core (a1330) may wait for each other during a
real boot:

```text
A-core waits for M-core hardware init/ready
M-core waits for an A-core command/doorbell
```

Running either core alone leaves it at:

```text
A-core: boot monitor 0x40002302
M-core: idle 0xC05E
```

This may be "the other core is missing", not "this image is broken".

## Why it is plausible

Current single-core evidence:

- the A-core real reset reaches stage-2 and stops at the monitor;
- the M-core reset completes pin/clock/GPIO writes at `0x400F2000/3000` and
  `0x440CE000`, then idles;
- neither reaches T-Kernel/tasks;
- b1330 has no caller for `0x117AEBDC`;
- a1330 has no direct cross-module pointer.

That is consistent with both sides waiting.

## UART is probably not the handshake

Current evidence:

- the M-core boot path has no UART TX;
- no A-core UART output has been observed;
- `0x440CE000` is a pin/clock/GPIO block, not a UART;
- the UART candidates at `0x440C4000..0x440C4900` are not touched by the
  observed boot path.

The more likely channel is:

```text
shared-RAM mailbox / flags
+ doorbell interrupt
```

UART is better for logging than for boot handshaking.

## Experiment plan

### Option B (first)

Two QEMU processes:

- A-core: `nikon-d850`, stock b1330, **no `console=on` fixture**;
- M-core: `nikon-d850-mcore` + a1330;
- a shared file/memory mailbox;
- a socket UART for logs only.

Start with a polled mailbox, no interrupts:

```c
struct d850_mbox {
    uint32_t magic;
    uint32_t version;
    uint32_t seq;
    uint32_t flags;
    uint32_t cmd;
    uint32_t ack;
    uint32_t a_state;
    uint32_t m_state;
    uint8_t  data[0x1000];
};
```

Goals:

- record both wait PCs;
- find common shared addresses;
- see whether M-core writes ready and A-core reads it;
- see whether the mailbox moves either side off monitor/idle.

### Option A (after B, mandatory)

A single heterogeneous QEMU machine:

- Cortex-A15 cluster;
- Cortex-M4 cluster;
- shared `MemoryRegion`;
- doorbell/interrupt.

One host RAM block mapped into both guest physical spaces:

```text
A-core GPA 0x900F0000 -> shared
M-core GPA 0x20010000 -> shared
```

The GPA may differ; the host backend must be the same.

## How to judge the hypothesis

Support:

- M-core writes ready and A-core leaves the monitor;
- or A-core writes a command and M-core leaves idle;
- or new shared-address accesses appear on both sides.

Refute:

- both sides wait on unrelated peripherals;
- no progress after the mailbox is added;
- no overlap in shared addresses.

## Boundaries

- two QEMU processes are not lock-stepped and may miss timing;
- QEMU TCG does not model CPU caches, but guest protocols still need barriers;
- shared memory only answers "do they wait for each other", not full hardware;
- real peripherals/timing still require the single-machine heterogeneous model.

## Related evidence

- [a1330-extract.md](a1330-extract.md): a1330 reset/hardware init
- [console-side-effects.md](console-side-effects.md): the console fixture changes the A-core path
- [entry-path-matrix.md](entry-path-matrix.md): all A-core cold jumps failed
- [console-dram.md](console-dram.md): real service slot/dispatcher values

