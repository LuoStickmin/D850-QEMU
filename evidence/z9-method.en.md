# New direction: Z9-style first-failure + MMU/PA convergence (2026-12-02)

D850 dual-core work should stop adding generic devices. Use the Z9 QEMU method:

```text
let stock firmware run
model only the interfaces it actually touches
stop at the first unknown access
```

## Z9 pattern

- original entry, no cold jumps;
- correct CPU/exception state, GIC/NVIC, lowram/VBAR;
- unknown MMIO: log CPU/PC/LR/address/size/value, then stop;
- never turn an unknown read into zero or an unknown write into success;
- MCU/GPIO/buttons via peers + hardware breakpoints;
- firmware renders the UI; the host only scans out.

## D850 progress

- single-QEMU A15+M4 test handshake: `DERM ADOK ACKM COOK`;
- stock M-core reaches `0xC2D0`, but has an exception storm;
- stock A-core now passes the low-RAM Prefetch Abort and sits at:

```text
0x1037EB18  ldr r0,[r3,#8]   ; r3=0x51340000
0x1037EB1C  sub r0,r0,r2
0x1037EB20  cmp r0,#0x30
0x1037EB24  ble 0x1037EB18
```

This polls the free-running counter at `0x51340008`.

## Next single focus

Read A-core `TTBR0/TTBR1`, `SCTLR.M` and exception level; resolve the
`0x51340000` VA→PA mapping; put the timer at the real PA/alias; then see
whether A-core leaves the poll.

After that: stock M-core vectors/VTOR/exception path, stock A→M→A mailbox,
and A-core acceptance at `0x40028FF8`/`0x40002302`.

Test payloads are only a control; fake console and cold jumps are not results.
