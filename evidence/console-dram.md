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

T-Kernel 的异常处理已经通过 console 打印出来。  
下一步是查 `0x400009B8` 为什么 abort，以及它是否由 console/DRAM 初始化顺序引起。

## 复现

```sh
-M nikon-d850,payload-base=0x10020000,entry=0x1037cba8,
flash-size=0x2000000,bootrom=runs/bootrom_seg3.bin,
console=on,console-input=runs/console2/in.txt
-serial file:runs/console2/uart.log
```
