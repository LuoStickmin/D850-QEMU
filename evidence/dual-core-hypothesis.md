# 猜想：A-core 与 M-core 需要同时运行（2026-12-01）

## 状态

**未验证的猜想，不是结论。**

## 猜想

D850 的 A-core（b1330）与 M-core（a1330）可能在真实启动时互相等待：

```text
A-core 等 M-core 的硬件初始化/ready
M-core 等 A-core 的命令/门铃
```

如果只单独跑其中一个核，就会停在：

```text
A-core: boot monitor 0x40002302
M-core: idle 0xC05E
```

这不是“某一核代码缺失”，而是**缺少另一核的协同**。

## 为什么值得试

现有单核证据：

- A-core 真实 reset 到 stage-2，然后停在 monitor；
- M-core 复位后完成 `0x400F2000/3000`、`0x440CE000` 等 pin/clock/GPIO
  初始化，然后 idle；
- 两边都没有继续到 T-Kernel/任务；
- b1330 里没有调用 `0x117AEBDC` 的入口；
- a1330 里也没有直接跨模块指针。

这符合“双方在等”的解释。

## UART 可能不是握手通道

当前证据：

- M-core 启动路径没有 UART TX；
- A-core 也没有观测到 UART 输出；
- M-core 的 `0x440CE000` 是 pin/clock/GPIO，不是 UART；
- 真正的串口候选在 `0x440C4000..0x440C4900`，启动路径没有访问。

所以更可能的握手是：

```text
共享 RAM 中的 mailbox / flag
+ 门铃/中断
```

UART 更适合做**日志观测**，不是启动握手。

## 实验设计

### 方案二（先做）

两个 QEMU 进程：

- A-core：`nikon-d850`，stock b1330，**不使用 `console=on` 假夹具**；
- M-core：`nikon-d850-mcore` + a1330；
- 共享文件/共享内存做 mailbox；
- socket UART 只做日志。

先做轮询 mailbox，不加中断：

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

目标：

- 记录两边等待 PC；
- 找共同共享地址；
- 看 M-core 是否写 ready、A-core 是否读；
- 看 mailbox 能否让任一方离开 monitor/idle。

### 方案一（方案二之后必做）

单个 QEMU 异构 machine：

- Cortex-A15 cluster；
- Cortex-M4 cluster；
- 共享 `MemoryRegion`；
- 门铃/中断。

共享内存用同一块 host RAM 映射到两个 guest 物理地址空间：

```text
A-core GPA 0x900F0000 -> shared
M-core GPA 0x20010000 -> shared
```

地址可以不同，host 后端相同。

## 如何判定猜想

支持：

- M-core 写 ready 后 A-core 离开 monitor；
- 或 A-core 写命令后 M-core 离开 idle；
- 或两边出现新的共享地址读写。

反驳：

- 两边都在等一个与对方无关的外设；
- mailbox 改变后仍无进展；
- 共享地址没有交集。

## 边界

- 两个 QEMU 进程不是锁步，可能错过时序；
- QEMU TCG 不建模 CPU cache，但 guest 协议仍要 barrier；
- 共享内存只能验证“是否互相等”，不等于完整硬件；
- 需要真实外设/时序时仍要单 QEMU 异构 machine。

## 相关证据

- [a1330-extract.md](a1330-extract.md)：a1330 复位/硬件初始化
- [console-side-effects.md](console-side-effects.md)：console 假夹具会改变 A-core 路径
- [entry-path-matrix.md](entry-path-matrix.md)：A-core 冷跳全部失败
- [console-dram.md](console-dram.md)：服务槽/分派器真实值
