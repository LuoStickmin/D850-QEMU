# a1330 提取与 M-core 硬件初始化（2026-12-01）

## 提取

从 `D850_0131.dec` 提取：

```text
file[0xB0 : 0x1000B2] -> runs/a1330_0131.bin
size 1,048,578 B
SHA-256 a2c6722fb9b83289aed92a62dc7ec937d2702e63602a81817e81f9915ccd176c
```

模块范围：

```text
a1330 [0xB0,0x1000B2)
wma   [0x1000B2,0x1D79DD)
tpj   [0x1D79DD,0x1E59DF)
b1330 [0x1E59DF,EOF)
```

## 向量/复位

提取镜像开头 0x20 字节是容器的 b1330 TOC 记录，随后：

```text
0xD0  20 00 fa 30   ; SP = 0x2000FA30
0xD4  00 00 c2 0d   ; reset = 0xC20D (Thumb)
```

按模块基址 +0x20 解释时，reset `0xC20D` 落到文件 `0xC22C`，代码是合理的
M-core 复位序列：

```text
0xC22C  bl 0xC2CE
0xC230  bl 0x177E4
0xC234  b  0xC236
...
```

## 已看到的硬件初始化

`0xC2CE`：

```text
ldr r0, =0x04200F40
ldr r1, [r0]
bic r1, r1, #0x80
str r1, [r0]
ldr r0, =0x04200F40
mov r1, #0xB1
str r1, [r0]
bx lr
```

`0x177E4` 是寄存器轮询/位设置序列，带 `ubfx/orr/str/ldr` 和等待循环，
很像时钟/复位/PHY 初始化。

这说明 a1330 确实是 **M-core 硬件启动路径**，不是 T-Kernel/图形模块。

## 尚未找到

- a1330 的 main/任务入口；
- a1330 写共享内存/门铃去触发 b1330 的位置；
- a1330 → b1330 设备初始化 `0x117AEBDC` 的跨核握手；
- a1330 内是否有 T-Kernel/RTOS（目前没有 `T-Kernel`/`Fenestra` 字符串）。

## 方向

用户的判断成立：M-core 负责硬件，应该继续从 a1330 挖：

1. 完整反汇编 `0xC22C` 复位链和 `0xC2CE`/`0x177E4` 外设初始化；
2. 找 a1330 的 main/消息循环；
3. 找它写 `0x40000000/0x80000000` 共享窗或门铃的位置；
4. 再看它是否触发 b1330 的 `0x117AEBDC` 设备初始化。

当前只完成了“提取 + 复位/硬件入口确认”，还没有跨核握手结论。
