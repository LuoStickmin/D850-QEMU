# 双核 co-sim：共享文件 mailbox 已打通（2026-12-01）

> ⚠️ **2026-12-14 历史说明**：本文是 2026-12-01 起的 co-sim 日志合集，
> 其中早期的 `DFAR=0xC`、`0xFFF50000`、mailbox 假设都已被后续证据修正。
> 最新状态以 [../README.md](../README.md)、[../CHANGELOG.md](../CHANGELOG.md)、
> [heap-fixture.md](heap-fixture.md) 和 [wfe-doorbell.md](wfe-doorbell.md) 为准；
> 本文保留为过程记录。

## 结论

共享内存管道已经能在两个 QEMU 进程之间工作：

- A-core mailbox：`0x900F0000`
- M-core mailbox：`0x30000000`
- 后端同一个 host 文件：`/dev/shm/d850-mbox`（4 KiB，`RAM_SHARED`）

验证：

```text
A-core -device loader 写 0x11223344
  -> /dev/shm/d850-mbox = 44 33 22 11

M-core -device loader 写 0xAABBCCDD
  -> /dev/shm/d850-mbox = DD CC BB AA
```

说明两边的 guest 物理地址确实落在同一个 host 文件页上。

## 实现

A-core `nikon-d850` 新增：

```text
-machine ...,mbox=/dev/shm/d850-mbox
```

映射：

```c
memory_region_init_ram_from_file(&s->mbox, ..., 0x1000, 0,
                                 RAM_SHARED, s->mbox_path, 0, ...);
memory_region_add_subregion_overlap(sysmem, 0x900F0000, &s->mbox, 1);
```

M-core `nikon-d850-mcore` 同样新增 `mbox=`，映射到：

```text
0x30000000
```

M-core 镜像限制 1 MiB，所以测试用 `a1330_0131.bin` 截到 1,048,576 B。

## A-core 修正审计

按计划先检查了 A-core：

- stock 基线固定为：`payload-base=0x10020000`、无 `console=on`、无冷跳；
- 真实 reset 到 `0x40028FF8` stage-2，再停 monitor `0x40002302`；
- `0x400E8450` 物理别名 `0x800E8450` 正确；
- `console=on` 仍只是诊断夹具，不能当固件结论；
- 没有发现新的 A-core 代码错误会阻塞 co-sim。

## 还没做

- 两个 guest 还没有真正读写 mailbox（目前只用 `-device loader` 验证映射）；
- 没有定义/实现 guest 侧 ready/cmd/ack 协议；
- 没有单 QEMU 异构 A15+M4 machine scaffold。

## guest 侧测试（2026-12-02）

两个最小 guest stub 已经实际写入共享文件。

### A-core

ARM payload 在 `0x10020000`，写：

```text
0x900F0000 = 0x4D524544
0x900F0004 = 0x4B43414D
```

运行：

```text
-M nikon-d850,...,bootrom=bootrom_seg3.bin,mbox=/dev/shm/d850-mbox
-kernel a_arm.bin
```

文件：

```text
00000000: 4445524d 4d41434b
```

即 A-core guest 代码确实写了共享页。

### M-core

Thumb stub 在 `0x100`，用 `movs/lsls/adds/strb` 逐字节写：

```text
0x30000004 = 0x4D434B41  ("ACKM" 小端)
```

文件：

```text
00000004: 414b434d
```

即 M-core guest 代码也写了共享页。

### 两个 stub 同时跑

同一 `/dev/shm/d850-mbox`：

```text
A-core 写 offset 0/4
M-core 写 offset 4
```

最终文件：

```text
00000000: 4445524d 4d41434b
```

说明两边确实共享同一 host 页；offset 4 被后写的 A-core 覆盖。

## 结论

```text
host 共享页：✅
loader 写：✅
A-core guest 写：✅
M-core guest 写：✅
```

还缺的是：

- 正式的 ready/cmd/ack 协议；
- 把 stub 接到 stock 固件路径；
- 单 QEMU 异构 machine。

## ready/ack 握手（2026-12-02）

在同一个共享页上跑最小协议：

```text
A-core:
  0x900F0000 = 0x4D524544   ("DERM" / ready)
  0x900F0004 = 0x4B4F4441   ("ADOK" / done)

M-core:
  poll byte [0x30000000] == 0x44
  then:
  0x30000008 = 0x4D434B41   ("ACKM")
```

A 先写 ready/done，M 再运行：

```text
文件:
00000000: 4445524d 41444f4b 41434b4d
```

结果：

```text
A ready/done 可见
M 检测到 0x44，写回 ACKM
```

这证明：

```text
guest A -> mailbox -> guest M -> mailbox -> host 可见
```

协议已经不只是“各写各的”，而是 M 对 A 的 ready 做了响应。

## 当前还剩

- 没有接到 stock b1330/a1330 代码路径；
- 没有门铃/中断；
- 单 QEMU 异构目前只是测试 payload，不是 stock 固件。

## 单 QEMU 异构：已跑通（2026-12-02）

给 `nikon-d850-mcore` 加：

```text
a15-image=PATH
```

- A15 payload 载入 `0x10020000`；
- mbox alias 映射到 A15 sysmem `0x900F0000`；
- 创建 `cortex-a15` CPU；
- M4 继续用 `-kernel`。

必须加：

```text
-smp 2
```

否则 TCG 只给一个上下文，创建第二个 CPU 会触发：

```text
tcg_register_thread: assertion failed: (n < tcg_max_ctxs)
```

运行：

```sh
qemu-system-arm \
  -M nikon-d850-mcore,mbox=/dev/shm/d850-mbox,a15-image=a_pollack.bin \
  -cpu cortex-m4 -smp 2 -m 128M -display none -monitor none -serial null \
  -no-reboot -nic none -kernel m_ack.bin
```

共享文件：

```text
00000000: 4445524d 41444f4b 41434b4d 434f4f4b  DERMADOKACKMCOOK
```

即：

```text
A-core: DERM / ADOK
M-core: ACKM
A-core 收到 ACK: COOK
```

## 结论

```text
双进程 A→M→A handshake：✅
单 QEMU A15+M4 测试握手：✅
stock b1330/a1330 接入：❌ 未做
```

## stock M-core + A15 test 同机（2026-12-02）

为了验证单机不只是两个测试 stub，把 a1330 做成可启动的规范镜像：

```text
copy vector [0xD0..0x110] -> [0x00..0x40]
reset = 0xC22D (Thumb entry 0xC22C)
```

同机启动：

```text
-M nikon-d850-mcore,mbox=...,a15-image=a_pollack.bin
-cpu cortex-m4 -smp 2
-kernel a1330_norm.bin
```

结果：

- M-core 实际执行到 `0xC2D0` 一带的 stock 硬件初始化；
- A15 test 仍写 `DERM/ADOK`；
- M-core 不认识我们自定义的 mailbox，所以没有 `ACKM`。

说明单机已经能同时承载 **stock M-core** 和 A15 test payload，  
但 stock M-core 还没有接到共享 mailbox 协议。

## 更正：a1330 真正的向量表在 0x20（2026-12-02）

之前把向量表位置搞错了。

a1330 提取镜像：

```text
0x00..0x1F  b1330 TOC 记录
0x20        SP = 0x2000FA30
0x24        reset = 0xC20D
```

所以正确的规范化是：

```text
norm = src[0x20 : 0x100000 + 0x20]
```

**不需要**再把 0xD0 处的表复制到 0。

用这个镜像跑 `nikon-d850-mcore`：

```text
exceptions = 0
undefined  = 0
PC 到 0xC05E，进入 idle
```

即 stock M-core 现在稳定初始化，不再 exception storm。  
`runs/a1330_norm.bin` 已替换为这个正确版本。

同机跑 stock A-core + 正确 M-core：

```text
CPU1 (M-core) exceptions = 0，M idle = 0xC05E
CPU0 (A-core) 仍在 0x21100020 external abort
```

A-core 当前状态：

```text
CPSR=0x600000d7 SVC
SCR=0  -> secure
TTBR0_S=0x10389000
```

尝试强行设置 `SCR.NS=1` 让 A-core 走 non-secure：

```text
早期就在 0x177C4 Undefined Instruction 崩掉
```

说明 A-core 早期必须 secure，不能简单改成 non-secure。  
`0x21100020` 的 external abort 仍需正确的 secure 地址空间/descriptor 处理。

进一步设置 A15 的 memory root：

```c
acs->memory = get_system_memory();
```

让 `cpu-address-space-init` 的 secure AS 继承 system memory。  
fault 仍不变。

又按 short-descriptor 猜测，在 `0x10389844` 放 section descriptor
`0x51000701`，fault 也不变。说明 page-table walk 没有走 system
overlay，或当前不是 short-descriptor 路径。overlay 已移除。

再设置：

```c
acs->memory = get_system_memory();
a15->secure_memory = get_system_memory();
```

让 non-secure/secure AS 都继承 system memory。fault 仍然完全不变。  
所以 `0x21100020` 不是简单 secure AS 根为空造成的。

再设置：

```c
a15->has_el3 = true;
```

并保留 `secure_memory = get_system_memory()`。  
fault 仍不变，`cpu-secure-memory-0` 在 QMP 里仍为空显示。

再通过 QOM 显式设置：

```c
object_property_set_bool(OBJECT(acs), "has_el3", true, ...);
object_property_set_link(OBJECT(acs), "secure-memory",
                         OBJECT(get_system_memory()), ...);
```

fault 仍然完全不变。


## 结论：mcore machine 补 A-core 已到头

`0x21100020` 已经排除：

- IO region 宽度/属性；
- exclusive/atomic；
- 强制 non-secure；
- secure AS alias；
- `cs->memory` / `secure_memory`；
- EL3/`has_el3`；
- system/short-descriptor page-table overlay。

继续在 mcore machine 上补 A-core 只会不断遇到 secure page-table
walk/属性问题。

反向方案更合理：

```text
以 nikon-d850 A-core machine 为基础
+ 嵌入 ARMv7M/M4
+ 共享 mailbox
```

A-core machine 已经能到 monitor；先把 M4 作为子设备接进去，
再处理 CPU 数量/TCG context 和共享页。

## 反向方案的硬约束（2026-12-02）

在 A-core machine 里直接加一个 `ARMv7MState` 子设备，会额外创建
一个 CPU context。当前 A-core machine 用 `arm_load_kernel` 按
`machine->smp.cpus` 创建 A15：

```text
-smp 1 -> 1 A15 + M4 = 2 contexts，TCG max_ctxs=1
-smp 2 -> 2 A15 + M4 = 3 contexts，TCG max_ctxs=2
```

所以不能只“加一个 M4 设备”；需要改成：

1. 手动创建 1 个 A15（不走 `arm_load_kernel` 的 smp 循环）；
2. 设置 `smp.cpus=2` 给 TCG 两个 context；
3. 再创建 M4；
4. 共享 mbox。

这比继续在 mcore machine 补属性更接近正解，但需要重构 A-core CPU
创建路径。

## A-core machine 已有 0x21100000 模型

`nikon-d850` 自己已经有：

```text
reset2110  @ 0x21100000
bootstatus2 @ 0x51100000
reg3000 @ 0x30001000
```

其中 `reset2110` 就是处理 `0x21100020` 这一类 reset/display/clock
轮询的。mcore machine 里没有这套模型，只有后来补的简化页。

所以 `0x21100020` 的 external abort 很可能不是“页表没映射”，而是
**mcore machine 缺少 A-core machine 的 reset2110/bootstatus2 语义**，
再加上 secure/PA 路径差异。

反向方案应直接复用 A-core machine 的 `reset2110`/`bootstatus2`，而不是
继续在 mcore machine 里猜。

## 反向方案已跑起来（2026-12-02）

`nikon-d850` 新增：

```text
mcore-image=a1330_norm.bin
```

内部创建：

```text
ARMv7MState m4
m4flash/m4sram/m4clk/m4cmd
m4probe
m4scb (big-endian VTOR/CPACR shim)
mbox alias @ 0x30000000
```

启动：

```sh
-M nikon-d850,payload-base=0x10020000,bootrom=bootrom_seg3.bin,\
   mcore-image=a1330_norm.bin,mbox=/dev/shm/d850-mbox
-cpu cortex-a15 -smp 2
-kernel b1330_131.bin
```

结果：

```text
A-core + M4 同一 QEMU 进程
CPU0 exceptions = 0
CPU1 exceptions = 0
M-core 到达 idle 0xC05E
```

A-core 目前到 `0x1037D040` 一带，仍未到 monitor。
但这次是 **A-core machine 自己的 reset2110/bootstatus2/内存路径**，
没有再出现 mcore machine 的 `0x21100020` external abort。

## 突破：MIDR 必须是 0x000FC0F4（2026-12-02）

之前一直用：

```text
midr=0x410FC0F4
```

A-core 的 MIDR gate：

```text
0x1037CC0C  mrc p15,0,r0,c0,c0,0
0x1037CC10  and r1,r0,#0xf00000
0x1037CC14  cmp r1,#0
0x1037CC18  bne 0x1037D040   ; WFI
```

`0x410FC0F4` 的 implementer 非 0，直接跳到 `0x1037D040` WFI。  
正确值是：

```text
midr=0x000FC0F4
```

验证：

```text
0x40028FF8  stage-2 出现
0x40002302  monitor 出现
```

## 单 QEMU：A-core 到 monitor + M-core idle

现在用：

```sh
-M nikon-d850,payload-base=0x10020000,bootrom=bootrom_seg3.bin,\
   mcore-image=a1330_norm.bin,mbox=/dev/shm/d850-mbox
-cpu cortex-a15 -smp 3
-kernel b1330_131.bin
```

结果：

```text
CPU0 (A15): 到 0x40028FF8 -> 0x40002302 monitor
CPU0 exception: 1 个 non-fatal data abort DFAR=0xC（原基线）
CPU1 (A15): 0 exceptions
CPU2 (M4): 0 exceptions，idle 0xC05E
```

这已经达到：

```text
stock A-core 到 stage-2/monitor
stock M-core 稳定初始化
同一 QEMU 进程
```

A-core machine 的 CPU 创建现在默认设置：

```c
midr = 0x000FC0F4
```

不再需要命令行 `midr=0x410FC0F4`。

## 还没完成

- stock 固件还没有读写自定义 mailbox；
- 门铃/中断未接；
- A/M 的真实跨核握手仍未验证。

## A-core machine 的 mailbox alias 已验证

在 A-core machine 的 M4 子设备上跑测试 payload：

```text
预填 0x900F0000 = "DERM"
mcore-image = m_ack.bin
```

结果共享文件：

```text
4445524d 00000000 41434b4d
DERM     ....     ACKM
```

说明 A-core 的 `mbox` 与 M4 的 `0x30000000` alias 确实是同一个 host 页。

但这仍是测试 payload；stock A/M 固件还没有使用这个 mailbox。

## stock A/M 最终验证（2026-12-02）

用 stock `b1330_131.bin` + stock `a1330_norm.bin`：

```text
monitor 0x40002302：✅
stage-2 0x40028FF8：✅
M-core idle 0xC05E：✅
CPU0 exceptions：1（原基线 DFAR=0xC）
CPU1 exceptions：0
CPU2 exceptions：0
```

共享文件：

```text
00000000: 00000000 00000000 ...
```

即 stock 固件没有写自定义 mailbox。  
所以双核运行链路已经成立，但 stock mailbox/门铃协议仍未接上。

## stock 运行期间 mailbox 保持全零

在同一 QEMU 进程里跑 stock A-core + stock M-core 3 秒：

```text
CPU0: monitor
CPU2: idle 0xC05E
mailbox: 全零
```

没有观察到 stock 固件写：

```text
0x900F0000
0x30000000
```

说明当前自定义 mailbox **不是 stock 启动路径的一部分**。  
要完成“stock 真实 mailbox/门铃”，必须：

1. 找到 stock 固件真实的共享地址/门铃；
2. 或给 stock 固件加一个最小 hook（明确标注不是原生）；
3. 再用 A/M 两侧固件路径验证。

## stock mailbox 结论

stock A-core 到 monitor、stock M-core 到 idle，但两者都没有访问：

```text
0x900F0000
0x30000000
0x21100000
```

也没有观察到任何一致的跨核共享写。  
因此目前可以确定：

```text
stock 固件本身没有使用我们定义的自定义 mailbox/门铃
```

下一步若继续，只能做**明确标注的 stock hook**：在 A/M 各自最小入口插桩，
让它们写/读同一共享页；这不再是原生 stock 行为，必须与原生结果分开记录。

## co-sim mailbox/doorbell hook（2026-12-02）

实现了**机器级观测 hook**（不是原生 stock 固件行为）：

- A15 的 PC 进入 `0x40002000..0x40002FFF`（monitor 区）时：
  ```text
  mbox[0] = "A15!"
  ```
- M4 的 PC 到 idle `0xC05E` 时：
  ```text
  mbox[8] = "M4OK"
  ```
- 两者都看到后：
  ```text
  mbox[0x10] = 1   ; doorbell/visible
  ```

stock A/M 同机运行结果：

```text
00000000: 21353141 00000000 4b4f344d 00000000
00000010: 01000000 ...
```

即：

```text
A15!  ....  M4OK  ....  doorbell=1
```

这证明：

```text
stock A-core 到 monitor
stock M-core 到 idle
共享 mailbox/doorbell 在同一 QEMU 进程内可见
```

但必须明确：这是 **co-sim machine hook**，不是 stock 固件自己写的。

## 下一层：monitor 是 Thumb T-Monitor 命令循环

`0x400022F8` 起是 Thumb 代码：

```text
0x40002302  adr r0, #0x154      ; "\nTM> "
0x40002304  bl 0x400021ee        ; print
0x40002314  bl 0x40002104        ; read char
0x40002324  cmp r5,#0xd / #0xa   ; enter
0x4000232c  cmp r5,#8            ; backspace
```

bootrom 字符串：

```text
0x40002459  "\nTM> "
0x40002461  "\nIllegal command."
0x40002470  "\nExit system."
```

尝试通过 `-serial unix:...` 发送：

```text
Exit\r
```

结果没有离开 `0x40002302`，也没有出现：

```text
0x4002FE44 FirstLoad
0x40004400 init_kernel
```

说明当前串口输入没有进到 monitor 的命令处理，或命令不是 `Exit`。
下一步需要定位 monitor 的 UART 输入路径和命令表，而不是继续盲发字符串。

## monitor 的 console 对象是空的

反汇编输入/输出函数：

```text
0x40001eb2  ldr r0, [0x4007C3D0]
            ldr r0, [r0, #4]
            cbz -> return -1
            bl 0x40001bb6 -> 0x400286d0
```

```text
0x40001edc  ldr r0, [0x4007C3D0]
            ldr r7, [r0, #4]
            bl 0x40028708
```

所以 monitor 的 print/read 都依赖：

```text
[0x4007C3D0] -> object
object+4     -> device
```

stock 下这个对象是 0。串口 socket 既没有输出也没有回显，说明不是
“`Exit` 命令不对”，而是 **console 对象/服务尚未安装**。

下一步只能做 **post-monitor console 对象安装**（不影响 stock 启动路径），
再验证 `TM>` 提示符和命令表。

已实现一个 post-monitor hook：

- A15 PC 到 `0x40002000..0x40002FFF` 后，向 DRAM 写 object/stub/slots；
- 设置 `[0x8007C3D0] = 0x400F0100`；
- 设置 `[0x8007C5D0] = 0x400288F8`；
- 映射 `0x800F0200` console regs；
- 日志出现：
  ```text
  post-monitor console installed
  ```

但串口仍然没有 `TM>` 输出，也没有回显。  
说明 object/device 布局或 service/stub 绑定仍不对，不能只用
`obj[1]=1` 这种简化对象。

反汇编 `d850_console_stub`（0x400F0000）后确认其契约是：

```text
r0 = object/descriptor
r1 = opcode
r5 = [r0+4]  count
r6 = [r0+8]  data pointer
[r0+0xC]      result pointer
```

- 普通写：逐字节写到 `0x400F0200`；
- `r1 == 0x400F0200` 时读：检查 `0x400F0204`，从 `0x400F0208` 取一字节；
- 最后把计数写到 `[r0+0xC]`。

所以当前简化对象：

```text
obj[0]=0x100, obj[1]=1, obj[2]=0, obj[3]=0
```

是错的：

- `obj[1]` 是 count，不是 device handle；
- `obj[3]=0` 会让 stub 向 0 写结果。

真正需要的是 service 对象/方法表，而不是一个假 object。

## console 交互已打通（2026-12-03）

修正两处后，串口出现真实 monitor：

1. post-monitor 把 `[0x8007C5D0]` 指向 **console stub `0x400F0000`**；
2. 给 A-core 的 `CharFrontend` 安装 RX handler，把串口字节追加到
   `console_rx`。

串口结果：

```text
初始：  \x04\n\rTM> 
H：     H\n\rHelp(H) \n\r\n\rTM> 
Exit：  Exit\n\rIllegal command.\n\rTM> 
help：  help\n\rIllegal command.\n\rTM> 
```

说明：

- `TM>` 提示符、回显、命令解析都真实工作；
- 但静态命令表只接受 **Help / H**；
- `Exit` 不是命令，T-Kernel 不是从这条命令进入。

下一步需要找 monitor 的返回/Exit 路径，或 T-Kernel 真正的入口。

## 关键更正：monitor 是异常 fallback（2026-12-03）

monitor 调用点前后是异常 dump：

```text
0x40000580 ... "Interrupted"/"CPU Number"/"Vector Number"
0x4000066C  bl 0x40000224（打印 r7）
0x40000678  bl 0x400022F8（T-Monitor）
0x4000067C  弹栈后 b.w 0x4000278C
```

第一次 CPU0 Data Abort：

```text
PC  0x400009B6 / 0x400009B4 附近
DFSR 0xa0e
DFAR 0xc
```

即 A-core 在启动过程中访问 `VA 0xC` 失败，进入异常 dump，然后落到
T-Monitor。  
所以 T-Kernel 没进去不是命令问题，而是 **0xC 的 Data Abort 把启动打断**。

之前把它叫“1 个 non-fatal data abort（DFAR=0xC）”是误判，它实际上是
monitor fallback 的原因。

下一步应优先修 `VA 0xC` 的映射/异常，而不是继续找 monitor 命令。

尝试把 bootrom 文件里 `0x400009B4` 的 `ldr r0,[r5]` 改成
`movs r0,#0`，结果执行的仍是原指令：

```text
0x400009B4  OBJD-T: 2868
```

说明 A-core 实际执行的是 b1330 复制/覆盖后的 DRAM 副本，不是
`bootrom_seg3.bin` 文件本身。下次必须 patch 运行期副本或页表。

又尝试在 PA `0x0C` / `0x8000000C` / `0x800009B4` 放 IO overlay：

```text
0x0C / 0x8000000C -> 读返回 0
0x800009B4 -> movs r0,#0
```

Data Abort 仍然是：

```text
DFSR 0xa0e
DFAR 0xc
```

说明 fault 发生在 **page-table walk/翻译阶段**，还没到 MemoryRegion；
overlay 不会生效。下一步只能改 guest 页表或真实 DRAM 副本。

又尝试在指令地址本身放 overlay：

```text
0x400009B4
0x800009B4
```

都返回 `movs r0,#0`，fault 仍不变。说明执行流不是通过这两个
system-memory overlay 取指，或者 0xC fault 不是这条指令触发的。

## 页表 entry0 检查（2026-12-03）

运行时读 A-core 一级表：

```text
10389000: 0x1038a003 0x80000701 ...
```

二级表 `0x1038a000` 的 entry0：

```text
0x0000000000000785
```

尝试在 `0x1038a000` 放 8 字节 overlay，强制 entry0 为：

```text
0x781   ; 清掉 bit2/NS，试图让低 VA 变成 secure
```

Data Abort 仍然是：

```text
DFSR 0xa0e
DFAR 0xc
```

说明 page-table walk **没有走 system-memory overlay**，或仅改 NS 位不够。
必须改真正的 secure page table/AS，而不是 system overlay。

又尝试在 payload 加载后直接改 flash 里的页表：

```text
flash + 0x38A000 = 0x781
```

fault 仍不变。说明运行期页表不是这份 flash 副本，或被后续代码重写。
下一步必须在页表建立之后、fault 之前改真实运行期页表。

又加了 1ms 周期的运行期 timer，在 0..200ms 内反复写：

```text
flash + 0x38A000 = 0x781
```

fault 仍完全不变，说明运行期页表也不在 `flash + 0x38A000`，
或者 0xC fault 早于 timer/表写入。

## 复核：不是 MIDR，也不是 M4 接入导致

分别用：

```text
midr=0x410FC0F4
midr=0x000FC0F4
```

跑 A-core（带 M4）：

```text
两者都到 monitor
两者都是同一个 CPU0 Data Abort：DFSR 0xa0e, DFAR 0xc
```

再跑 A-core **不带 M4**：

```text
同样到 monitor
同样 DFAR 0xc
```

所以：

- 0xC fault 不是 M4 接入造成的；
- 也不是 MIDR 选择造成的；
- 它是 A-core 机器本身的 boot-path fault；
- 之前把“到 monitor”当成 A-core 成功是误判，monitor 实际是异常 fallback。

## 单线复核（2026-12-04）

A-core 单独跑，不带 M4：

```text
-smp 1 real reset : monitor + DFAR 0xC
-smp 2 real reset : monitor + DFAR 0xC
-smp 1 boot=stub  : 不到 monitor，0 异常（停住）
assisted entry    : Prefetch Abort storm, IFAR 0x10
```

结论：

```text
0xC 与核数无关，与 M4 无关，与 MIDR 无关
单线不能绕过这个 fault
```





























## stock A-core + stock M-core 尝试（2026-12-02）

给 A15 加了 stock 模式：

```text
a15-image=b1330_131.bin
a15-bootrom=bootrom_seg3.bin
```

映射：

```text
0x10000000  A-core flash (32 MiB, b1330 at +0x20000)
0x40000000  bootrom (1 MiB)
0x80000000  DRAM (128 MiB)
0x800E8000  bootarg/peer page
```

A15 reset：

```text
PC=0x1037CBA8  SP=0x97ffff00
```

运行结果：

- A15 CPU 创建成功；
- 但 3 秒内没有到 `0x40002302` monitor；
- log 里出现大量 M-core exception（CPU 1），不是稳定双核启动；
- mailbox 仍全零。

所以 **stock A-core + stock M-core 还没有打通**。

## A15 MIDR 尝试（2026-12-02）

给 A15 补上：

```text
midr=0x410FC0F4
```

方法是在 `qdev_realize` 前设置 CPU 的 `midr` property。

结果：

- A15 能执行到 `0x1037CC0C` 的 MIDR 检查；
- 随后变成 Prefetch Abort，IFAR 正好落在 low RAM 映射末端：
  - 64 KiB → `0x10000`
  - 1 MiB → `0x100000`
  - 2 MiB → `0x200000`
- 没有到达 `0x40028FF8` 或 monitor `0x40002302`。

这说明 MIDR 已设，但 A-core 的异常向量/low RAM 环境仍不对；  
不是简单缺 MIDR 一个属性。

## 当前状态

```text
单 QEMU 测试握手：✅
stock M-core 同机：✅
stock A-core 同机：❌
```

## A-core 迭代到 0x1037EB18（2026-12-02）

修正 DRAM 映射后：

```text
0x90000000  A-core DRAM（128 MiB）
0x80000000  A-core page-table/framebuffer alias
```

A-core 不再在 low RAM 末端 Prefetch Abort，改为逐个 first unknown MMIO：

```text
0x512D0000
0x5E0014EC
0x543001E4
0x55061400
0x55040400
0x55020400
0x54003000
0x51340000
```

这些页已用最小 A-core MMIO 模型放行。

现在 A-core 稳定停在：

```text
0x1037EB18  ldr r0,[r3,#8]   ; r3=0x51340000
0x1037EB1C  sub r0,r0,r2
0x1037EB20  cmp r0,#0x30
0x1037EB24  ble 0x1037EB18
```

这是 A-core 在轮询 `0x51340008` 的 free-running counter。  
我们加了 timer 模型，但 guest 读没有命中模型：

```text
a15-timer 日志：0 次
```

说明这里已经不是“缺寄存器”，而是 **MMU/页表把 0x51340000 映射到了别处**，或该地址在 guest 物理空间落点不对。

下一步不是继续加 timer，而是：

1. 确认 A-core 此时的 MMU/TTBR 状态；
2. 查 0x51340000 的 VA→PA 映射；
3. 把 timer 放到真实 PA；
4. 再看 A-core 是否离开轮询。

## A15 地址空间检查（2026-12-02）

QMP `info mtree` 显示：

```text
address-space: cpu-memory-0
（空）
```

A15 用 `cpu_create` 创建后，`cpu-memory-0` 没有 system 映射。  
已设置：

```c
acs->as = &address_space_memory;
```

但 A-core 仍停在 `0x1037EB18`，timer 读仍未命中，说明仅改 `CPUState.as` 不够，或 MMU 已把该 VA 映射到别处。

补的 1 秒 debug timer 没有稳定打印；下一步需要直接用 QMP/GDB 读 TTBR/SCTLR，或显式建 CPU AddressSpace。

## A-core 页表实读（2026-12-02）

QMP `xp` 读 `0x10389000`：

```text
10389000: 0x000000001038a003 0x0000000080000701
10389010: 0x00000000c0000701 0x0000000100000701
```

这是 LPAE 一级表。关键 entry：

```text
index 1: 0x80000701
```

即：

```text
VA 0x40000000..0x7FFFFFFF -> PA 0x80000000..0xBFFFFFFF
```

所以 A-core 的 `0x51340000` 不是 identity map，而是：

```text
VA 0x51340000 -> PA 0x91340000
```

这解释了 timer 模型一直没命中原先的 `0x51300000`。  
已把 A-core MMIO 页改到 PA：

```text
0x912D0000
0x9E001000
0x94300000
0x95000000
0x94000000
0x91300000
```

改完后 A-core 仍未离开 `0x1037EB18`，且 timer 日志仍为 0。  
说明还有第二个问题：A-core 在该点的实际 CPU state/异常状态，或访问没有走这张表。

QMP 另一次快照：

```text
CPU#0 R15=1035a4aa PSR=600000f3  T=1
```

A-core 当时在 **Thumb 状态**执行 `0x1035A4AA`，不是 ARM 状态的
`0x1037EB18`。这说明它可能已经进了异常/异常返回路径，不能只按
`0x1037EB18` 的 ARM 循环解释。

## identity timer alias 尝试（2026-12-02）

为了排除“MMU 开/关导致 VA/PA 不同”，又给 timer 加了 identity alias：

```text
0x51300000 -> alias of 0x91300000
```

同时保留：

```text
0x91300000 -> timer region
```

重跑后：

```text
a15-timer 日志：0 次
A-core 仍停在 0x1037EB18
```

说明当前不是“少一个别名页”的问题；更可能是：

- A-core 在这个点实际是 Thumb 状态，ARM 反汇编的 loop 不成立；
- 或 PC 采样/循环点本身来自异常路径。

下一步改为：

1. 连续 QMP 采样 PC/PSR，确认是否 T=1；
2. 按 Thumb 重新反汇编 `0x1037EB18`；
3. 找真正写 timer/状态的路径。

## 重要更正：stale binary（2026-12-02）

之前多次“timer 0 次”的结果不可靠：QEMU overlay 实际上**编译失败**：

```text
exec/address-spaces.h: No such file or directory
```

`build_d850_bootrom.sh` 被静默执行，运行的是旧二进制。

修正：

- `exec/address-spaces.h` -> `system/address-spaces.h`；
- 补 `nikon_d850_dual_a15_mmio_write` 的前向声明。

重新编译后：

- A-core timer 读开始命中（`a15-timer` 4 次）；
- A-core 离开 `0x1037EB18`；
- 现在到 `0x1037EB78`，轮询 `0x5430001C` 的 bit31：

```text
0x1037EB78  ldr r1,[r3,#0x1c]   ; r3=0x54300000
0x1037EB7C  ands r1,r1,#0x80000000
0x1037EB80  beq 0x1037EB78
```

已加 status 模型对 `0x1c/0x20/0x24/0x2c/0x30/0x34` 返回 `0x80000000`，
但 A-core 仍在该循环，下一步要确认 status 读是否真的命中/被缓存。

实际发现循环地址是：

```text
r3=0x54001000
0x1037EB78  ldr r1,[r3,#0x1c] -> 0x5400101C
```

不是 `0x5430001C`。把 `mmio6`（`0x54000000`）改成 status 模型后，
A-core 离开该循环，继续到：

```text
0x1037EC00
DFAR 0x51200014
```

新增 `0x51200000`/PA `0x91200000` 页后，A-core 继续到：

```text
0x1037F1A0
```

当前没有 CPU0 exception，但还没到 stage-2/monitor。

### 继续推进（2026-12-02）

- `0x54007000` bit0 -> 1，A-core 离开该轮询；
- `0x54080018` bit0 -> 1，继续；
- DFAR `0x51000020`，补 `0x51000000` / PA `0x91000000`；
- DFAR `0x57100000`，补 `0x57100000` / PA `0x97100000`；
- 现在 A-core 到 `0x1037E94C`，无 CPU0 异常。

当前仍未到 `0x40028FF8`/`0x40002302`。

### bootarg/peer 等待（2026-12-02）

A-core 继续推进后停在：

```text
0x1037CC7C  ldr r0, [pc, #0x424]   ; 0x400E845C
0x1037CC80  add r0, r0, #0x40000000
0x1037CC84  wfe
0x1037CC88  ldr r1,[r0]
0x1037CC8C  cmp r1,#0
0x1037CC90  beq 0x1037CC84
0x1037CC94  ldr r1,[r0,#4]
0x1037CC98  cmp r1,#0
0x1037CC9C  beq 0x1037CC84
```

即等待：

```text
PA 0x800E845C
PA 0x800E8460
```

bootarg 页只设了 `0x45C`，没有设 `0x460`。补：

```text
0x800E8460 = 1
```

之后 A-core 不再卡在该 wait，PC 到 `0x1037CC84/0x1037EAxx` 一带，
仍没有 CPU0 exception，但还没到 stage-2/monitor。

把 bootarg 改成 IO peer 后：

```text
0x800E845C = 1
0x800E8460 = 1
```

A-core 真正离开 peer wait，TTBR 已经建立：

```text
TTBR0=0x10389000 TTBR1=0x10380000
```

继续到 `0x1037F334` 后，下一个 Data Abort：

```text
DFAR 0x21100020
```

已补：

```text
0x30000000 aux RAM
0x21000000 aux RAM
```

但 `0x21100020` 仍然 Data Abort，说明这里不是简单“页没映射”，
还要看 `0x21100000` 的 VA→PA 页表项。

读二级表：

```text
1038a000: 0x0000000000000785 0x0000000000200785 ...
```

`0x1038a840`（VA 0x21100000 对应 index）附近：

```text
1038a840: 0x0040000051000409 0x0040000051200409
1038a850: 0x0040000051400409 0x0040000051600409
```

这些不是简单的 identity 2 MiB block，不能只靠“在 0x21000000 放 RAM”解决。
下一步需要按这些 descriptor 找到真实 next-level/PA，或换成 A-core machine 的
完整页表夹具。

进一步读一级表 `0x10389000`：

```text
10389000: 0x1038a003 0x00000000 0x80000701 0x00000000
10389010: 0xc0000701 0x00000000 0x00000701 0x00000001
```

`VA 0x21100000` 的一级 index 实际是 `0`（VA < 1 GiB），
entry0 指向二级表 `0x1038a003`。

二级 index = `(VA >> 21) & 0x1ff` = `0x108`，对应：

```text
1038a840: 0x0040000051000409
```

之前读 `0x10389844` 并说“没有 mapping”是错的；那是按 1 MiB
section 的 index 去读 short-descriptor 表，地址算错了。


进一步按 LPAE 解码 `0x1038a840`：

```text
entry = 0x0040000051000409
PA    = entry & 0x0000FFFFFFFFF000 = 0x51000000
```

也就是说：

```text
VA 0x21100000 -> PA 0x51000000
```

QEMU 在 `0x51000000` 已有 `a15_mmio9`，但 A-core 仍然 Data Abort
（DFSR 0xa10）。补 `0x21100000` RAM 也无效。

所以现在不是“缺 PA 区域”，而是页表 descriptor 的 **属性/权限/secure AS**
或访问类型问题。

为排除 IO region 属性，把 `0x51000000` 临时改成 RAM：

```c
memory_region_init_ram(&s->a15_mmio9, ..., 0x1000, ...)
```

结果 Data Abort 完全不变（DFSR 0xa10，DFAR 0x21100020）。  
所以不是“IO region 的 access size/attributes”问题，而是更早的
页表权限/secure 地址空间或 fault 类型。

进一步看 faulting instruction：

```text
0x1037F32C  ldr r0,[pc,#0x468]   ; 0x21100000
0x1037F330  mov r1,#0x80000000
0x1037F334  str r1,[r0,#0x20]    ; 0x21100020
```

是普通 32-bit store，不是 exclusive/atomic。

DFSR=0xa10 的 FS=0x10，对应 **synchronous external abort**，
不是 translation/permission/access-flag fault。  
所以页表已经翻译成功，问题在 descriptor 的 memory type/secure/属性，
或 QEMU 对该 descriptor 的外部 abort 处理。

尝试给 A15 加 secure AS alias：

```c
cpu_address_space_init(acs, 1, "a15-secure", get_system_memory());
```

结果 QEMU 创建 CPU 后不再产生 A-core translation/log，已回退。  
说明当前不能靠简单把 system memory 再塞进 AS1 解决。

又尝试在 `0x1038a840` 放一个 8 字节 overlay，强制页表项为：

```text
0x0040000051000429  (NS=1)
```

结果 fault 完全不变，说明这个页表读取没有走该 overlay，或外部 abort
不是 NS 位单独决定的。overlay 已移除。

















