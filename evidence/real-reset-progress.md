# 真实 reset + MIDR/display stub 的推进记录（2026-11-22）

> 目标：用固件自己的 `0x1037CBA8` reset 走到 `0x40028FF8`。当前已过 MIDR gate
> 并执行到显示/时钟块，但停在 boot ROM/CPU1 的握手等待，尚未进入 stage-2，
> 也还没有固件画面。

## 1. 已加入的固件路径夹具

- `payload-base=0x10020000`：Fenestra 的 b1330 基址。
- `bootrom=runs/bootrom_correct.bin`：修正后的 512 KiB 窗。
- `0x40708000` 映射 64 KiB boot RAM：让 `0x1037CCC0` 自己建 LPAE 表。
- `0x400E8000` 映射 boot-arg 页。
- `0x51340008` 自由计数器：让 reset 的 `>0x30` / `>0x18` 延时循环结束。
- `0x54000000..0x571FFFFF` 读返回 `0xffffffff`：GDU/display 状态/ready 轮询。
- `-cpu cortex-a15,midr=0x410FC0F4`：通过 `0x1037CC0C` 的 MIDR gate。
- assisted entry 打开 VFP/CPACR。

## 2. 命令

```sh
qemu-system-arm \
  -M nikon-d850,payload-base=0x10020000,entry=0x1037cba8,\
flash-size=0x2000000,bootrom=runs/bootrom_correct.bin \
  -cpu cortex-a15,midr=0x410FC0F4 -m 128M -display none -monitor none \
  -serial null -kernel b1330_131.bin -no-reboot -nic none
```

## 3. 结果

```text
exceptions: 0
PC: 0x1037CBA8 -> 0x1037CBB0 -> ... -> 0x1037E9xx / 0x1037CC88
```

- 已通过 MIDR gate，不再在 `0x1037D040` WFI；
- 观测到显示/时钟块的写：
  - `0x512D0000`、`0x5E0014EC`
  - `0x543001E4/.../5430039C`
  - `0x55061400/55040400/55041400/55020400/55021400`
- 当前停点：`0x1037CC88` 读 `[0x800E845C]` / `[0x800E8460]`，等非零；
  或 `0x1037E948` 等 `0x57100220` 的 bit3（已由 stub 覆盖后继续到前一个）。

## 4. 现有显示线索

已有 D850 显示研究脚本（`patch_qemu_gfx.py`、`apply_gdu_display_fix.py`）给出：

- GDU/display 状态块：`(addr & 0x0f000000) == 0x04000000`（含 `0x54xxxxxx`）
  全部返回 `0xffffffff`；
- 候选 framebuffer：`0x83dfe000`，640×480，ARGB8888，stride 2560；
  另一个候选 `0x86da0400`（1024×768 等）；
- GDU 写地址包括 `0x04007000` / `0x05027000` / `0x54000000..0x55000000`。

这些说明 **显示/GPU 路径在固件里**，但当前 reset 还没走到 framebuffer 写像素。

## 5. 下一步

1. 映射 `0x80000000..0x90000000`（DRAM/alias + surface），让 `0x800E845C`
   的握手页可写；或明确它由 boot ROM/CPU1 写。
2. 解决 `0x1037CC88` 的 peer 标志（boot ROM 或第二核），再继续到 `bx ip`。
3. 过 `0x40028FF8` 后处理 `0x400034B8` 的 Thumb 指针。
4. 用 `0x83dfe000` + 640×480 ARGB 把 surface dump 成 PNG；这一步才是“看见
   固件画面/GUI”。

## 6. 边界

- 当前是大量 host stub（timer/status/MIDR），不是自然上电。
- 0x54xxxxxx 全部返回 `0xffffffff` 只满足轮询，不代表显示控制器已建模。
- 还没有任何固件 framebuffer 写入证据；现有 preview PNG 有 mock，不是固件渲染。

## 7. 2026-11-22 后续：peer stub 与 stage-2 的 VFP 阻塞

- 映射 `0x800E8000` 的 peer 页，`0x800E845C/60` 读返回 1 后，reset 过了
  `0x1037CC88` 的握手，继续写 `0x51200010/14/18`，并在 `0x1037F34C`
  结束/等待；仍未调用 `0x40028FF8`。
- host-assisted stage-2 修正后，`0x4000094C` 的 Thumb `bl 0x400034B8` 实际执行成功，
  返回 `0x4000095A`，说明前一个“Thumb 指针”问题不存在；真正的 undef 在
  `0x10235618` 的 `mcrr2 p1,#0,r2,r4,c0`（VFP 双寄存器传送）。
- QEMU Cortex-A15 不支持/未使能这条指令。把 `file 0x235618` 的两个 Thumb 字节
  改成 NOP 后，能继续到 `0x10205150 -> 0x10235622 -> 0x101fc7a8`，随后
  data abort/undef（`0x10020010`）。

## 8. 2026-11-22 后续：CPU 模型与 cp1 指令

> **2026-11-28 更正**：本节所有实验都是在 `payload-base=0x10000000`
> （低 `0x20000`）下做的。用正确基址 `0x10020000` 复跑后，
> `0x10235618` 不再 undef（该字面量在那里指向 Thumb 函数入口），
> **"EXPEED 自定义 cp1 需要建模" 的结论撤回**。见
> [m2-rerun.md](m2-rerun.md)。

- 试过 `cortex-a7` / `cortex-a9` / `cortex-a15`（含 `has_el3=off`）：
  - A9 更早在 `0xFE8` 停；
  - A7/A15 都在 `0x10235618` undefined。
- 在 QEMU `translate.c` 里把 `MCR/MRC/MCRR/MRRC` 的 cp1 直接 no-op 后，
  仍在 `0x10235618` undefined。说明 Thumb 编码的 `0xfc44 0x2100`
  没有走 `trans_MCRR`，或者它是 EXPEED 自定义 coprocessor 编码，不是标准 VFP。
- 把固件 `file 0x235618` 改成 NOP 后能到：
  ```text
  0x10235618 -> 0x10205150 -> 0x10235622 -> 0x101fc7a8
  ```
  但 `0x101fc7a8` 的 `ldr r0,[r0,#0xc]` 用 `r0=2` 读 `0xE`，DFAR=0xE；
  这是跳过 cp1 后指针未初始化的后果，不是独立 bug。
- 结论：**要真正过这里，需要模型化/反推 EXPEED 的自定义 coprocessor 1，
  或拿到真机该指令的副作用**；继续 NOP 只会把失败点后移。

## 9. r0/r4 上下文实验（2026-11-22）

在 `file 0x235618` 放 NOP 后，再把 `0x10235622` 的 `mov r0,r4` 改成
`mov r0,r5`（r5 是调用者传入的结构指针 `0x4007C3D0`），stage-2 明显前进：

```text
status=halt-unexpected  exceptions: none
blocks: 370    MMIO: 43
写 0xC0111450..0xC011146C
最后 PC 0x00000FF0（halt 窗口），SP=0x00711440, LR=0x10206197
```

它不是卡在 cp1，而是 `0x10204AF2` 的 `pop {...,pc}` 从栈上取回了 0，
随后滑到 `0x00000FF0`。说明 **cp1/r0 只是表象，真正缺的是 boot ROM 提供的
stage-2 栈/LR/参数块**。这也解释了为什么单纯 NOP 会把失败点后移。

## 10. boot-context：真正要预设的是 `0x400A761C`

`0x10204CF4` 的 `ldr r5, [pc, #0x3b0]` 实际加载 **`0x400A7614`**，随后
`ldr r1, [r5, #8]` 读的是 **`0x400A761C`**，不是 `0x90001046`。
把 `0x400A761C` 设为非零后，`0x10204D00` 的 `blx r0` 被跳过：

```text
status=halt-unexpected  mmio_events=0  exceptions: none
halt: pc=0x00000FF0  r0=0x00711438  sp=0x00711438  lr=0x4002BD18
```

- 491 个 TB，stage-2 走到 `0x4003026A` / `0x4002BCF4`；
- 没有 data abort，但最后仍从栈上取回 0/低地址，滑到 halt 窗口；
- 说明 `0x400A761C` 是一个真实上下文标志，但 stage-2 的栈/LR 仍未闭合。

已在机器上加了 `boot-context=on` / `run.py --boot-context` 预设该字。

## 12. 2026-11-24：映射 0x80000000 后

## 11. 2026-11-23：真实 reset 过了显示轮询，卡在页表循环

`0x1037F34C` 经 MMU 读物理 `0x54000D00`。把该 offset 的 bit0 单独返回 0
后，真实 reset 不再超时，进入 `0x1037CCC0` 的表页初始化，然后停在：

```text
0x1037CD3C  ldrd r6, r7, [r0]
DFAR = 0x0
```

寄存器：

```text
R00=00000000  R01=40001000  R03=00000004
R04=10380000  R14=1037CCF0  R15=1037CD3C
```

给 `0x400E8450` 加读写日志后，真实 reset 下没有任何 `d850-bootarg` 访问；
预置 `[0x400E8450]=0x40708000` 也不改变 `DFAR=0`。当前仍无 framebuffer 写入。

## 12. 2026-11-24：映射 0x80000000 后

已把 `0x80000000..0x90000000` 映射为 RAM（bootpeer 以更高优先级保留）。
真实 reset 结果：

```text
exit=0  blocks=1733  exceptions: data_abort=1
unmodelled unique: 552 -> 6
last: 0x1037F34C -> ... -> 0x1037CD3C -> 0x10
DFAR=0
```

剩余 6 个未建模地址：

```text
0x51000020
0x51200010 / 0x51200014 / 0x51200018
0x512D0000
0x5E0014EC
```

`0x1037CD3C` 仍是 `r0=0`；运行时的 `0x1037CCC0`/`0x1037CD3C` 字节与静态
b1330 完全一致，说明不是 relocate。把 `[0x400E8450]` 或物理 0x450 预置成
`0x40708000` 也不改变 `DFAR=0`。仍无 `0x83DFE000` framebuffer 写。

