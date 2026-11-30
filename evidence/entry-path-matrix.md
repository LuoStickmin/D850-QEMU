# 冷跳候选入口试跑（2026-11-30）

## 方法

在 b1330 boot 窗 `0x22F8` 放：

```text
ldr.w pc, [pc, #0]
.word <target>
```

不加 `console=on`，避免假设备对象影响；跑 5 s，记录 TB、最后 PC、异常。

## 结果

| 目标 | TB | 最后 PC | 结果 |
|---|---:|---|---|
| `0x40004400` init_kernel | ~2080 | `0x4094xxxx` 一带 | 跑飞，data abort |
| `0x4000445E` init2 | 1639 | vector `0x1002000C`/`0x4002E0E8` | 直接进异常向量 |
| `0x40004492` init3 | 1344–1642 | 有时回 `0x1037F398`，有时 vector | 不稳定，未进 T-Kernel |
| `0x400044D6` jumpback | 1642 | vector | 失败 |
| `0x4002FE44` FirstLoad | 1652 | `0x4002E02C/0x4002E110/0x40000382` | 异常路径 |
| `0x4002FF00` FirstLoad2 | 1650 | 同上 | 异常路径 |
| `0x40028FF8` stage-2 | 1639 | `0x400290DC` → monitor | 回到 monitor |
| `0x40002302` monitor 基线 | 1643 | monitor/vector | 基线 |

## 结论

- 单独冷跳 `init_kernel`/FirstLoad **不能**进 T-Kernel；
- `0x40004400` 会跑到 `0x4094xxxx`（不在已建内存/代码范围），说明缺少上下文；
- 其他入口直接落异常向量；
- stage-2 冷跳最终仍回 monitor；
- 目前没有一条“裸跳”路径能绕过上下文直接到 `start_system`。

需要的是：

1. 真实 monitor 命令/启动标志；
2. 或完整的设备对象/服务表上下文；
3. 继续冷跳只是在撞不同的异常向量。
