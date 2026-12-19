# D850-QEMU

> [English](README.en.md)

> M-core (Firmware A / a1330) track: [English](docs/mcore.en.md) | [中文](docs/mcore.md)

Nikon D850（EXPEED 5 / E5）固件研究用的 QEMU 验证原型：一个 `nikon-d850`
板级 overlay、一个运行/取证工具，以及从 `b1330_131.bin` 真实字节得出的启动链结论。

> 本仓库**不包含完整 Nikon 固件、密钥或改后镜像**；文档只引用说明所需的短指令字/地址。固件由你本地提供，工具只读。
>
> 许可：**GPL-2.0-or-later**（代码与文档）· 非官方项目 · 与 Nikon 无关联 ·
> 使用前请阅读 [法律声明](LEGAL.md)。

## 核心目标（先读）

**目标**：把已解密的 D850 主镜像按推断基址装进 QEMU，回答四个有顺序的问题：

1. **D0** reset 字 `0x1037CBA8` 能不能起跑？它需要 boot ROM 提供什么？
2. **D1** 镜像内 init（`0x1037CE30`）做了什么，MMU 打开后缺什么？
3. **D2** 补上缺失的页表后，init 能不能跑完并交接？
4. **D3** 交接到 `0x40028FF8` 之后，还缺哪段代码？

**边界**：

- 不模拟 CMOS/ISP/存储/UI，不做整机 emulation；
- 不提供签名、重打包或升级容器处理；
- 不是自然上电启动：入口、栈、页表夹具都是主机侧辅助，结论按“辅助启动”标注。

## 当前状态（2026-12-14）

| 项目 | 状态 |
| --- | --- |
| 机器 `nikon-d850` | ✅ 已写并在 QEMU 11.1.0 上编译、实跑 |
| 镜像装入 | ✅ `b1330_131.bin`（25,671,414 B）；payload 基址 **`0x10020000`**（Fenestra 基址，file 0 = VA `0x10020000`），见 [evidence/bootrom-base.md](evidence/bootrom-base.md) |
| Fenestra loader v3 | ✅ 实际解密对比：补丁全在 **b1330**（A-core 主模块），full offset `0x545A1F`（b1330 内 `0x360040`）；20 段/221 B；a1330/wma/tpj 无差异；详见 [evidence/working-loader.md](evidence/working-loader.md) |
| reset 字 `0x1037CBA8` | ✅ 真 reset handler：file `0x35CBA8` = `ldr pc` → `msr cpsr` → 关 cache；MIDR gate 用 `midr=0x000FC0F4`（`0x410FC0F4` 同样能过） |
| M1：MMU/bootarg | ✅ 安全 `TTBR0=0x10389000`；虚拟 `0x400E8450` → 物理 `0x800E8450`，已加 bootarg 别名 |
| WFE / rendezvous / doorbell | ⚠️ `0xE320F002` 是 WFE；`0x1037CC84` 轮询 bootpeer `0x800E845C/60`，`0x1037D088/70C` 轮询 `0x513404EC`；`D850_DOORBELL=1` 在 VA `0x512D0000` / PA `0x912D0000` 记录 doorbell 写（stock 在 `0x1037CC40` 写 0）。见 [evidence/wfe-doorbell.md](evidence/wfe-doorbell.md) |
| M2：T-Kernel 入口 | ⚠️ T-Kernel 已在 `0x40000000` 窗内定位；stock 到 stage-2 + 2 次 `svc #4`。`D850_HEAP_FIXTURE=1` 已让 `init_kernel` 越过 allocator 并推进到 `start_system`，独立 head 状态机又让第二次 `0x400141AA` 成功；当前停在 start_system `0xFFD70000`，仍未进入 T-Kernel |
| **`VA 0xC` 数据异常** | ✅ 已修：`[0x400E8464]` 是空对象指针，代码执行 `str r3,[r0,#0xC]`；把 PA `0x800E8464` 始终 alias 到 `[0x8007C3D0]` 后 `DFAR=0xC` 消失。寄存器级证据见 [evidence/d850-0xc.md](evidence/d850-0xc.md) |
| **当前主阻塞：service 0x28（entry/基址已验证，dispatcher 仍失败）** | ⚠️ 运行时探针确认表基址 `[0x4007C6F0]=0x400F6CB0`，且 `0x40012D46` 把 entry 0x28 的 `[entry+4]`（`0x400F7674`）写成 `0x103A49F0`；但 service 0x28 仍返回 `0xFFD70000`。下一步在调用 `0x40012FCE` 时抓 `r4/[r4+4]`；带 probe 的 8s 运行未到失败点，不能据此说失败消失。见 [evidence/heap-fixture.md](evidence/heap-fixture.md) |
| heap fixture 结果 | ⚠️ 8 个安全节点让第一次 `alloc(0x2FF0)` 返回 `0x400EF000`；独立 head 状态机又让第二次 `0x400141AA` 返回 `0x400F28B8`。但 runtime 仍到 monitor，当前停在 start_system `0xFFD70000`；还需要查真实块切分/页池和 0xFFD70000 来源。见 [evidence/heap-fixture.md](evidence/heap-fixture.md) |
| 单核/双核 | ✅ `-smp 2` 是 stock 主线：到 stage-2 + 2 次 SVC；`-smp 1` 是对照，停在 payload 的 timer 初始化段（等 peer） |
| boot monitor / shell | ⚠️ 当前是 start_system 失败后打印错误并进 monitor；命令表 `0x4007C3B8` 只有 `Help/H/0x40001FD3`，没有 `boot`/`load`/`init` 命令 |
| console=on 夹具 | ⚠️ 能打印 `TM> Help`，但它伪造设备对象，会把 boot 带进另一条 init 路径；`!ERROR! init_kernel` 很可能是夹具副作用（[evidence/console-side-effects.md](evidence/console-side-effects.md)） |
| 冷跳矩阵 | ❌ `init_kernel`/`init2/3`/FirstLoad 裸跳全部失败或落异常向量（[evidence/entry-path-matrix.md](evidence/entry-path-matrix.md)） |
| 未建模 MMIO | ✅ 当前 stock 路径只剩 6 个：`0x51000020`、`0x51200010/14/18`、`0x512D0000`、`0x5E0014EC` |
| CPU 假设 | ✅ LPAE（`mcrr` 写 TTBR）；真实 reset 的 MIDR gate 用 `0x410FC0F4` 或 `0x000FC0F4` 都能过 |
| M-core `nikon-d850-mcore`（a1330） | ✅ 跑过 reset/时钟/命令块，停在 idle `0xC05E`；无异常，未找到 console TX |
| 显示代码（静态） | ✅ `b1330` 内有 `PLL_LCD`/`TFT`/`EGL`/`DMP`/`HDMI`/菜单字符串 |
| GUI / LCD | ❌ 固件仍未写 framebuffer；QEMU 只有 host-side PPM dump（测试卡见 [docs/display.md](docs/display.md)） |
| assisted GUI 冷调用 | ⚠️ APPMENU 是菜单状态 handler；LCD init `0x1033A3F4` 可调用；仍无 framebuffer |
| 真机验证 | ❌ 本原型不产生可刷写镜像，也没有实机记录 |

一句话：**M1 已完成；`VA 0xC` 已由 `0x800E8464` alias 修掉，stock 已到 stage-2 +
2 次 `svc #4`。heap fixture 已把 `init_kernel` 推进到 `start_system`；独立
small/large head 状态机已让第二次 `0x400141AA` 成功。当前 service 0x28 的
entry 0x28 在运行时已被 `0x40012D46` 初始化为 `0x103A49F0`，但 dispatcher
仍返回 `0xFFD70000`；下一步抓调用时现场。**

> ⚠️ **基址更正（2026-11-28）**：payload 基址是 `0x10020000`，不是 `0x10000000`。
> 本文里带 `0x1035xxxx`/`0x1038xxxx` 的**代码地址**是旧标注，一律 +`0x20000`；
> 镜像里的**字面量常量**（TTBR/页表/VBAR/TTBCR）不变。详见
> [evidence/bootrom-base.md](evidence/bootrom-base.md)。

细节：[docs/status.md](docs/status.md)、[docs/boot-chain.md](docs/boot-chain.md)、
[docs/bootrom.md](docs/bootrom.md)；运行证据在 [evidence/](evidence/README.md)，
M1/M2 见 [evidence/m1-mmu.md](evidence/m1-mmu.md)、[evidence/m2-tkernel.md](evidence/m2-tkernel.md)，
console 夹具副作用见 [evidence/console-side-effects.md](evidence/console-side-effects.md)，
冷跳矩阵见 [evidence/entry-path-matrix.md](evidence/entry-path-matrix.md)。

## 快速开始

### 构建

需要 QEMU 11.1.0 源码树和 C 工具链（Linux / WSL）：

```sh
cd /path/to/qemu-11.1.0
python3 /path/to/D850-QEMU/qemu/prepare_source.py .
ninja -C build qemu-system-arm
```

overlay 只增加 `hw/arm/nikon-d850-lab.c` 和注册行，不改上游 QEMU 代码；
重复执行 `prepare_source.py` 是幂等的。QEMU 10.2.4 有 `CharBackend` 文本适配，
但本仓库只在 11.1.0 上编译、实跑过。详见 [docs/build.md](docs/build.md)。

### 运行

```sh
python3 tools/run.py \
  --qemu /path/to/qemu-11.1.0/build/qemu-system-arm \
  --payload /path/to/b1330_131.bin \
  --smp 2 \
  --out runs/d850-reset --timeout 3
```

stock 主线用 `--smp 2`；`--smp 1` 只作对照（会停在 payload 的 timer/peer
初始化段）。默认 profile：`payload-base=0x10020000`、`entry=0x1037CBA8`、
`flash-size=0x2000000`、CPU `cortex-a15`（真实 reset 另加
`midr=0x410FC0F4`）。

三个复现实验：

```sh
# 1. reset 字：0 异常、0 MMIO，PC 弹回 0 并滑到 halt
python3 tools/run.py --payload "$FW/b1330_131.bin" --out runs/reset

# 2. 镜像内 init：无页表夹具 -> prefetch abort 循环
python3 tools/run.py --payload "$FW/b1330_131.bin" --init --out runs/init

# 3. init + LPAE 页表夹具：0 异常，交接到 0x40028FF8
python3 tools/run.py --payload "$FW/b1330_131.bin" --init --e5-tables \
  --out runs/init-lpae
```

每次运行生成 `runs/<名字>/`：`command.json`、`qemu.log`、`uart.log`、
`session.json`（异常计数、MMIO 汇总、halt 记录）。`status=halt-unexpected`
现在表示"走进了未建模的运行时依赖"（例如 `0x4007C5D0` 服务槽为 0、或停在
`0x400022F8` 的命令循环），而不是以前那套 sled 解释。

## 关键发现（都来自真实字节）

### 1. reset 字 `0x1037CBA8` 是真 entry，不是 sled

`b1330` 的向量表在 **`0x10020000`**（file 0x0 = VA `0x10020000`），
reset 指针是 `0x1037CBA8`。按正确基址解出来是 file `0x35CBA8`：

```text
1037cba8  ldr pc,[pc,#0x4f0]      ; [0x1037D0A0] = 0x1037CBB0
1037cbb0  msr cpsr_fsxc,#0xd3
1037cbb4  mov r0,#1
1037cbb8  mcr p15,0,r0,c9,c12,5   ; 关 cache/预测
...
```

以前"`0x1037CBA8` 是 boot-service sled（`b` / `str r0,[r4]` / `pop`）"的结论，
是按 `payload-base=0x10000000` 读 file `0x37CBA8` 得到的——整体偏了 `0x20000`。
`runs/real-reset-bootram.log`（`payload-base=0x10020000`、`midr=0x410FC0F4`）
实测走通 `0x1037CBA8 → 0x1037CD3C → 0x40028FF8 stage-2 → boot monitor 0x40002302`，
不再弹回 0。注意：boot monitor 之后没有自动进入 T-Kernel；`console=on` 触发的
`init_kernel` 路径是伪造设备对象带出来的（见
[evidence/console-side-effects.md](evidence/console-side-effects.md)）。
基址证据见 [evidence/bootrom-base.md](evidence/bootrom-base.md)。

### 2. 镜像内 init 会自己建表、开 MMU、设 VBAR

`0x1037CE30..0x1037D040` 是一段完整的 init 安装器（旧文档标的 `0x1035CE30`
是 `payload-base=0x10000000` 的标注，低 `0x20000`）：

- 读 `0x400E8450`，写 `0x400E8454 = 0x9000`、`0x400E8458 = 0x42400000`；
- 调用 `0x1037D17C`/`0x1037D184`——镜像里这两个函数都是 `bx lr`，是
  **boot-ROM 服务占位**；
- 在 `0x1037D424` 一带写 `TTBCR = 0xB1003104`（EAE=1）、
  `TTBR1 = 0x40000000`、`TTBR0 = 0x40001000`；
- 写 `SCTLR = 0x1005`（M=1），然后写 `VBAR = 0x10020000`（指回 file 0 的向量表）；
- 写 `0x4007C2E0 = 0x10`、`0x4007C2E4 = 1`、`0x2E0014EC = 0x80000000`；
- 最后 `ldr ip,[pc,#0x108]` 取到 `0x40028FF8`，`bx ip` 交班。

### 3. 缺的是 LPAE 页表，不是 init

`0x40000000`/`0x40001000` 没有页表时，MMU 打开后的第一次取指就
translation fault：QEMU 的 LPAE 表遍历以 **size=8** 读这两个地址，随后
`IFSR=0x205/0x206`、`IFAR=0x1037D5D4`；`VBAR` 还是 0，异常向量又落在 `0x0C`，
于是递归 abort。2 秒内可看到上千次 prefetch abort。

`--e5-tables` 在 `0x40000000` 映射 256 KiB handler RAM，并写入两张 4 项
LPAE level-1 表（1 GiB block、identity）——分别对应 TTBR1 和 TTBR0。
结果 **0 异常**，init 完整跑完并交接到 `0x40028FF8`。这是**夹具**，不是真机
boot ROM 的页表；它只证明“init 自身没有缺页表逻辑”，并把缺口精确推到
`0x40000000` 区。

### 4. CPU 必须是 LPAE 核

同一入口用 `-cpu cortex-a9`：`0x1037D45C` 的 `mcrr p15,#1,r0,r1,c2`
（64 位 TTBR1 写）直接 undefined，LR=`0x1037D460`。这排除了 A9 假设，
与 init 的 `TTBCR.EAE=1` 一致；默认 CPU 因此是 `cortex-a15`（A7 同类）。
真实 reset 还要过 `0x1037CC0C` 的 MIDR gate（variant=0、revision=4），
`-cpu cortex-a15,midr=0x410FC0F4` 实测可过。

## 机器模型（一句话版）

| 项目 | 取值 | 依据 |
| --- | --- | --- |
| CPU | stock 主线 2× Cortex-A15（`--smp 2`）；`--smp 1` 只作对照 | init 使用 LPAE `mcrr`；A9 实测 undefined；单核停在 timer/peer 初始化 |
| 主镜像 | `b1330_131.bin` @ `0x10020000`，flash 32 MiB | 向量表在 file 0x0 = VA `0x10020000`；见 [evidence/bootrom-base.md](evidence/bootrom-base.md) |
| 初始 PC | `0x1037CBA8`（`--init` 改 `0x1037CE30`） | 向量表 reset 字 / init 首地址 |
| handler RAM | `0x40000000`，可映射 256 KiB；`--e5-tables` 额外铺 LPAE 表 | 异常向量 `0x4002xxxx`、init 的 TTBR1 基址 |
| RAM（辅助栈） | `0x90000000`，128 MiB | **继承 E4 假设**，没有 D850 证据；只用于栈/halt |
| 低内存 | `0x0..0xFFFF`，`0xFF0` halt 窗口 | 辅助启动返回地址 |
| 诊断 | 4 GiB catch-all；`strict=on` 第一条未建模访问后停止 | — |
| 已观测 MMIO | `0x400E8450/54/58`、`0x4007C2E0/4`、`0x2E0014EC` | 本仓库运行记录 |

机器**诊断优先**：未建模访问记 `d850-probe:`（PC/地址/宽度/方向），
`strict=on` 时记 `d850-strict:` 后停止。不会先填一堆零把 boot 骗过去。

## M-core（Firmware A / a1330）旁路

`-M nikon-d850-mcore` 是独立的 M-core 实验机器：输入 a1330（Firmware A），
能跑过 reset、时钟/命令块和 UART 初始化，最后停在 idle/loop。它不改变
上面 A-core 的 D0–D3 结论；BE8 向量表/NVIC 的夹具与实测见
[docs/mcore.md](docs/mcore.md)（英文：[docs/mcore.en.md](docs/mcore.en.md)）。

## 目录

```text
.
├── qemu/
│   ├── nikon-d850-lab.c/.h     板级模型（payload/异常向量/handler RAM/LPAE 夹具/诊断）
│   └── prepare_source.py       把 overlay 装进 QEMU 源码树（幂等）
├── tools/
│   └── run.py                  启动、取证、异常/MMIO 汇总
├── tests/                      主机侧测试（不需要 QEMU 构建）
├── docs/
│   ├── status.md               当前状态、三次实验的完整命令与结果
│   ├── boot-chain.md           字节级启动链分析（向量表/reset/init/交接）
│   ├── bootrom.md              boot ROM 尺寸估计、抓取范围与“只拿到 ROM”能走多远
│   ├── mcore.md                M-core（Firmware A/a1330）最小机器与实测
│   ├── mcore.en.md             M-core prototype (English)
│   ├── display.md              GUI/LCD 现状：执行天花板、静态显示代码、测试卡
│   └── build.md                构建与运行说明
├── evidence/                   运行证据（Markdown + LPAE 夹具二进制）
├── README.md / README.en.md
├── CHANGELOG.md
├── LEGAL.md                    法律与合规声明（中英双语）
├── NOTICE.md                   版权/许可/上游/第三方
├── CONTRIBUTING.md / .en.md    贡献规则与 DCO
├── SECURITY.md                 漏洞报告与安全边界
├── CODE_OF_CONDUCT.md          行为准则
└── LICENSE                     GPL-2.0（or later）
```

## 与 D750-QEMU 的关系

本仓库是从 [D750-QEMU](https://github.com/LuoStickmin/D750-QEMU) 的验证机方法中
拆出的 D850 专用工作区。沿用了它的三条原则：

- overlay 形态（一个板级 C 文件 + 幂等注册脚本）；
- 用户自带固件、仓库不发布固件/密钥；
- 未建模访问必须留 PC/地址证据，而不是静默返回零。

D850 专属部分：E5 的 `0x10000000`/`0x40000000` 版图、LPAE init 分析、
`--e5-tables` 夹具和 `0x40028FF8` 交接结论。D780/E6 的 `e6-prep` 等选项仍保留在
共享代码里，但不在 D850 验收范围内。

## 还需要什么（输入需求）

按优先级：

1. **D850 整片 SPI flash dump**（CH341A/测试夹）——最可能包含 `0x40000000`
   区的一级 boot 或 handler 代码；
2. **`0x40000000..0x40040000` 的 RAM dump**（从真机或服务模式读取）——
   直接补上 `0x40028FF8` 和三个服务函数；
3. **Nikon 服务/维修固件里的 recovery/boot 镜像**（如 Tornado NKN）；
4. **硬件 UART 启动日志**——确认 boot ROM 把哪些段拷到 `0x4002xxxx`；
5. 其他 E5 机型（D5）的同类 dump——用于判断 `0x400E8450/54/58` 的语义。

尺寸与抓取范围估计见 [docs/bootrom.md](docs/bootrom.md)：`0x40000000` 窗至少
~184 KiB（覆盖向量），按段表边界至少 ~263 KiB，建议按 **512 KiB**
（`0x40000000..0x4007FFFF`）抓取；物理 mask ROM 可能更小，且不一定是同一个东西。

已经具备、无需再提供：解密后的 `b1330_131.bin`、E5 的向量/异常表、
init 反汇编与 QEMU 夹具、`0x40028FF8` 交接点。

> 上述固件/dump 输入只用于你本地的分析。**不要把固件、密钥、boot ROM、flash/RAM
> dump 或改后镜像附到仓库、issue 或 PR**；如需讨论，请只提供不含代码/数据的事实性
> 摘要（地址、偏移、哈希、异常记录）。

没有新输入时仍可做：把 `0x400E8450/54/58` 建成寄存器模型，观察 init 在
不同返回值下的分支；或对 `0x40028FF8` 放最小 `bx lr`/`b .` 桩，记录返回契约。
这些都属于夹具，不会冒充 boot ROM。

## 许可、法律与贡献

- **代码与文档**：GPL-2.0-or-later（GNU GPL v2 或任何更晚版本）。完整 GPLv2
  文本见 [LICENSE](LICENSE)；SPDX 头与 [NOTICE.md](NOTICE.md) 给出“或更晚版本”
  的选择权。
- **版权**：Copyright (C) 2026 LuoStickmin and D850-QEMU contributors；
  部分方法与板级代码源自作者的 [D750-QEMU](https://github.com/LuoStickmin/D750-QEMU)
  （GPL-2.0-or-later）。
- **不含固件/密钥**：仓库不包含完整 Nikon 固件、解密模块、K8/T1/T2/T3、boot ROM、
  flash/RAM dump、可刷写改后镜像或 Nikon 字体/图标/UI 素材。
- **非官方**：与 Nikon Corporation 无关联，未获授权、赞助或背书；“Nikon”
  “D850”“EXPEED”是各自权利人的商标，仅用于指名性说明。
- **不是法律意见**：逆向工程、反规避（如 DMCA §1201、EU 2009/24/EC）、EULA、
  出口管制与保修问题因司法辖区而异；使用前请咨询律师。
- **无担保**：按 GPL 的“AS IS”条款提供；不对相机损坏、变砖、数据丢失、保修
  失效或法律后果负责。QEMU 不是安全边界，请在隔离环境运行。

| 文件 | 内容 |
| --- | --- |
| [LICENSE](LICENSE) | GPLv2 全文 |
| [NOTICE.md](NOTICE.md) | 版权、许可范围、上游与第三方 |
| [LEGAL.md](LEGAL.md) | 法律与合规说明（中英双语，非法律意见） |
| [CONTRIBUTING.md](CONTRIBUTING.md) / [CONTRIBUTING.en.md](CONTRIBUTING.en.md) | 贡献规则、DCO、禁止内容 |
| [SECURITY.md](SECURITY.md) | 漏洞报告与安全边界 |
| [CODE_OF_CONDUCT.md](CODE_OF_CONDUCT.md) | 行为准则 |
