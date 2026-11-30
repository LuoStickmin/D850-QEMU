# DRAM console 打通（2026-11-29）

## 结论

`console=on` 已能把 guest 的 `putc/getc` 接到 QEMU serial：

- 对象/stub/slots 放在 DRAM 别名 `0x800Fxxxx`；
- guest 读的 `0x40001F28` 实际是 PA `0x80001F28`；
- 用 4 字节 MMIO overlay 覆盖三个字面量，防止 guest 启动时把 DRAM 写回原值。

正常启动已产生 UART 输出：

```text
Unexpected exception/interrupt occurred
CPU Number : 0x00000000
Vector Number : 0x00000003 (Data Abort )
R0 ... R15(PC) = 0x400009B8
CPSR = 0x600000F3
```

UART 共 492 B；说明 console 链路（putc → stub → TX → serial）已经真正工作。

## 实现

```text
stub   VA 0x400F0000 -> PA 0x800F0000
object VA 0x400F0100 -> PA 0x800F0100
slots  VA 0x400F0300 -> PA 0x800F0300
TX/RX  VA 0x400F0200 -> PA 0x800F0200
```

字面量 overlay：

```text
PA 0x80001F28 -> 0x400F0300
PA 0x80028704 -> 0x400F0304
PA 0x8002873C -> 0x400F0304
```

必须用 MMIO overlay，因为 guest 启动时会把 `0x40000000` 窗复制到
`0x80000000`，普通 DRAM 写入会被覆盖。

## 当前异常

正常启动在 shell 前触发 data abort：

```text
R15(PC) = 0x400009B8
R14(LR) = 0x400E95C8
R13(SP) = 0x40711450
DFAR = 0xC
```

根因：`0x400009B4` 的 `ldr r0,[r5]` 中 `r5 = 0x400E8464`，该槽为 0，
随后 `str r3,[r0,#0xC]` 写地址 `0xC`。

boot 代码在 `0x40000A60` 的字面量原本是 `0x400E8464`；它期望那里有一个
设备对象指针。console 夹具只建立了 `0x4007C3D0` 的 console 对象指针。

## shell 已打通

在 PA `0x80000A60` 再加一个 4 字节 overlay，返回 `0x4007C3D0`，让
`r5` 指向已建立的 console 对象槽：

```text
PA 0x80000A60 -> 0x4007C3D0
```

用 **stock b1330 + bootrom_seg3 + console=on** 正常启动，UART 输出：

```text
Unexpected exception/interrupt occurred
...
TM> Help

Help(H)

TM>
```

已看到：

- `TM>` 提示符；
- 输入 `Help`；
- shell 执行并回显 `Help(H)`；
- 再次回到 `TM>`。

仍有一个 **非致命** data abort：

```text
R15(PC) = 0x40017576
R14(LR) = 0x40028888
R13(SP) = 0x407113F8
R5 = 0
R6 = 0x400E8464
```

它在 shell 打印前后出现，但不阻止 `Help` 执行；下一步再查这个设备对象路径。

## 设备对象别名修复（2026-11-29）

`0x40017576` 的 abort 来自：

```text
0x40017574  ldr r1, [r6]      ; r6 = 0x400E8464 -> 0
0x40017576  str r0, [r1,#0x44]
```

`0x400E8464` 应该持有与 `0x4007C3D0` 相同的设备对象指针。
直接写 DRAM 会被启动拷贝覆盖，因此用 **4-byte alias**：

```text
PA 0x800E8464 = alias of DRAM word [0x8007C3D0]
```

这样 guest 读 `[0x400E8464]` 得到的就是 console 对象 `r4`。

修复后正常启动不再打印异常 dump，UART 变成：

```text
!ERROR! init_kernel

TM> Help

Help(H)

TM>
```

也就是说：

- shell 仍然可用；
- 非致命 data abort 消失；
- 现在暴露的是 T-Kernel `init_kernel` 失败。

## 尝试：通用 service stub（失败，已回退）

`0x40028868` 从 `[0x4007C5D0]` 取服务函数。尝试在 PA `0x8007C5D0`
放 4-byte overlay，指向一个 `mov r0,#0; bx lr` 的 stub：

```text
[0x8007C5D0] -> 0x400F0400
0x400F0400: mov r0,#0 ; bx lr
```

结果：`!ERROR! init_kernel` 消失，但立刻变成另一个 data abort：

```text
R0 = 0x00000008
R1 = 0xBB731E58
R4 = 0x000EFC5C
```

说明 `init_kernel` 依赖的服务不是“返回 0”这么简单，必须实现真实语义；
该 stub 已回退，未入库。

第二次尝试把 `r0` 起 `0x24` 字节全部清零再返回 0；结果 guest 直接停住
（`exit=0`，UART 只有初始 1 字节），连 shell 都没起来。
因此该服务不是“清结构体”能替代的，需要按 opcode 实现真实设备语义。

## 尝试：绕过 init_kernel 错误返回（失败）

试图把 `0x4000444E` 的错误返回改成 `movs r0,#0; pop {r4,pc}`：

```text
b1330 window 0x444E -> 00 20 10 bd
bootrom 0x444E      -> 00 20 10 bd
```

结果：UART 仍然打印 `!ERROR! init_kernel`，没有变化。

CPU trace 显示错误文本的实际调用链是：

```text
console stub
<- 0x4002872C   service wrapper
<- 0x40001F00   putc caller
<- 0x4000222A   string printer
<- 0x400291A4   T-Kernel SVC return
```

也就是说，错误是经 **T-Kernel SVC 处理路径**打印的，不是
`0x4000444E` 这个普通错误返回分支。
绕过必须改 SVC/init 错误处理路径，而不是只改 `0x4000444E`。

## 复现

```sh
-M nikon-d850,payload-base=0x10020000,entry=0x1037cba8,
flash-size=0x2000000,bootrom=runs/bootrom_seg3.bin,
console=on,console-input=runs/console2/in.txt
-serial file:runs/console2/uart.log
```


