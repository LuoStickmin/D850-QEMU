# 新方向：Z9 式 first-failure + MMU/PA 收敛（2026-12-02）

## 结论

D850 双核不应继续“补更多 generic 设备”，而应改成 Z9 QEMU 的方法：

```text
让 stock 固件自己跑
宿主只补它真正碰到的接口
首个未知访问立即停
```

## Z9 方法对照

- 原始 entry，不冷跳；
- 正确 CPU/异常状态、GIC/NVIC、lowram/VBAR；
- 未知 MMIO 记录 CPU/PC/LR/地址/宽度/值后停止；
- 不把未知读变成 0，不把未知写变成成功；
- MCU/GPIO/按键用 peer + 硬件断点；
- 显示由固件渲染，宿主只 scanout。

## D850 当前进展

- 单 QEMU A15+M4 测试握手：`DERM ADOK ACKM COOK`；
- stock M-core 可到 `0xC2D0`，但异常风暴；
- stock A-core 已过 low RAM Prefetch Abort；
- 现在停在：

```text
0x1037EB18  ldr r0,[r3,#8]   ; r3=0x51340000
0x1037EB1C  sub r0,r0,r2
0x1037EB20  cmp r0,#0x30
0x1037EB24  ble 0x1037EB18
```

这是轮询 `0x51340008` 的 free-running counter。

## 下一步唯一重点

不是继续加 timer，而是查清：

1. A-core 此时 `TTBR0/TTBR1`、`SCTLR.M`、异常级别；
2. `0x51340000` 的 VA→PA；
3. timer 应落在真实 PA 还是别名页；
4. 映射正确后再看 A-core 是否离开轮询。

之后再处理：

- stock M-core 的向量/VTOR/异常；
- A→M→A 的 stock mailbox/门铃；
- A-core 到 `0x40028FF8`/`0x40002302` 的验收。

## 边界

测试 payload 的握手只作对照，不算 stock 成功；console=on 假夹具和冷跳仍然不能作为结论。
