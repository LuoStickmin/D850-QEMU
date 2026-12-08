# D850 WFE / rendezvous / doorbell 纠正（2026-12-07）

> 依据 D7500 补充文（WFE 编码、rendezvous 与 doorbell 分开），
> 在 D850 `b1330_131.bin` 上重新核对。补充文的 `0x800E7A8C` 是 D7500
> 地址，不能直接当成 D850 地址。

## 1. WFE 编码

```text
0xE320F000  NOP
0xE320F001  YIELD
0xE320F002  WFE
0xE320F003  WFI
0xE320F004  SEV
```

D850 payload 里 `02 f0 20 e3` 共 11 处，reset/init 区的前三处：

```text
VA 0x1037CC84
VA 0x1037D088
VA 0x1037D70C
```

全部按 **WFE** 解释，不能再当 NOP。

## 2. D850 的第一处 WFE：轮询 bootpeer 两字

```asm
1037cc7c  ldr r0, [pc, #0x424]   ; [0x1037D0A8] = 0x400E845C
1037cc80  add r0, r0, #0x40000000
1037cc84  wfe
1037cc88  ldr r1, [r0]
1037cc8c  cmp r1, #0
1037cc90  beq 0x1037CC84
1037cc94  ldr r1, [r0, #4]
1037cc98  cmp r1, #0
1037cc9c  beq 0x1037CC84
```

所以 D850 这里轮询的是：

```text
0x800E845C
0x800E8460
```

即已有的 bootpeer 双字，不是 D7500 的 `0x800E7A8C`。

## 3. 后两处 WFE：`0x513404EC` 服务位

```asm
1037d088  wfe
1037d08c  ldr r2, [r1, #0x4ec]
1037d090  and r3, r2, #0x800000
1037d094  cmp r3, #0x800000
1037d098  bne 0x1037D088
```

另一处：

```asm
1037d70c  wfe
1037d710  ldr r2, [r1, #0x4ec]
1037d714  and r2, r2, #0x80000000
1037d718  cmp r2, #0x80000000
1037d71c  bne 0x1037D70C
```

这是 `0x513404EC` 的两组服务位等待，和 bootpeer rendezvous 不是同一处。

## 4. `0x512D0000` doorbell 实写

给 A-core 增加 doorbell 模型（VA `0x512D0000` / PA `0x912D0000`），
stock 运行第一次写：

```text
d850-doorbell: pc=0x1037cc40 wr value=0x00000000
```

即 doorbell 在 bootpeer WFE 之前被写 0（清/释放），不是 D7500 那种
“rendezvous 之后才写 doorbell”的唯一顺序。

## 5. 纠正后的三层

```text
0x512D0000 / PA 0x912D0000   doorbell（已建模，记录写）
0x800E845C / 0x800E8460      D850 bootpeer rendezvous（WFE 轮询）
0x513404EC                   另一组服务位（WFE 轮询）
```

三个地址不能再混成一条“timer/doorbell”链。

## 6. 模型改动

- 新增 `D850_DOORBELL=1`：在 VA `0x512D0000` 和 PA `0x912D0000`
  安装共享 doorbell 寄存器；写会记录 PC/值，读返回最后值。
- 顺带修复最新主线 `poolend` property 的 visitor 签名，否则 QEMU 11.1.0
  构建会失败。

## 7. 未做

- 没有把 doorbell 升级成中断/门铃唤醒；
- 没有改变 boot 决策；
- 0x513404EC 的位语义仍未建模。
