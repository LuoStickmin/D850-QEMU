# 基址更正：b1330 的 payload 基址是 `0x10020000`（不是 `0x10000000`）

> 2026-11-28。本文是**更正页**：仓库里 0.1.x～0.3.1 的 payload 地址
> （`0x103xxxxx`、`0x1023xxxx`）全部按 `base=0x10000000` 标注，
> **都低 `0x20000`**。`0x400xxxxx` 的 boot ROM 窗地址不受影响。
>
> 复核对象：`b1330_131.bin`（25,671,414 B，
> sha256 `97e1da12a91c9b08e7857c38a01090e770b7309407de9a8e9bed2d5a81204003`）。
> 不需要 QEMU：下面每条都是文件里的字节 + `runs/` 里已有日志。

## 1. 结论

```text
VA = file + 0x10020000      file = VA − 0x10020000
```

`file 0 = VA 0x10020000`，文件开头就是 ARM 向量表。用 `0x10000000` 装镜像，
整个 payload 相对 boot ROM 的绝对引用会低 `0x20000`。

## 2. 五条独立证据

### 2.1 file 0x0 是向量表，reset 指向真 handler

```text
file 0x00  e59ff018  ldr pc,[pc,#0x18]   -> [0x20] = 0x1037CBA8   reset
file 0x04  e59ff018                      -> [0x24] = 0x4002DFC0   undef
file 0x08  e59ff018                      -> [0x28] = 0x4002E070   svc
file 0x0C  e59ff018                      -> [0x2C] = 0x4002E0E8   pabt
file 0x10  e59ff018                      -> [0x30] = 0x4002E0F8   dabt
file 0x14  e320f000  nop
file 0x18  ea00000d  b
file 0x1C  e59ff018                      -> [0x3C] = 0x4002E12C   fiq
file 0x44  "Ver.1.31"
```

`0x1037CBA8` 在正确基址下是 file `0x35CBA8`：

```text
0x1037CBA8  ldr pc,[pc,#0x4f0]     ; [0x1037D0A0] = 0x1037CBB0
0x1037CBB0  msr cpsr_fsxc,#0xd3
0x1037CBB4  mov r0,#1
0x1037CBB8  mcr p15,0,r0,c9,c12,5   ; 关 cache/预测
...
```

这是自洽的 cold reset 序列。0.1.0 的"reset 字是 boot-service sled，不是入口"
读的是 file `0x37CBA8`（错位 `0x20000` 后的另一段桩），**该结论作废**。

### 2.2 VBAR 字面量指回 file 0

init 里 `VBAR = 0x10020000` 的字面量在 file `0x35D134`。只有
`base=0x10020000` 时它才指向 file 0x0 的向量表；按 `0x10000000` 会指向
file `0x20000` 的 Thumb 代码——0.2.9 里"异常向量又落在数据上、递归 undef"
就是这么来的。

### 2.3 段表记录是 `{src, dst, len}`

file `0x35F7A0` 起，12 字节一条：

```text
0x35F7A0  src=0x117AE290 dst=0x40000000 len=0x002F0D8
0x35F7AC  src=0x117DD380 dst=0x4002F100 len=0x0012BA8
0x35F7C4  src=0x1182A0C8 dst=0x4007C2C8 len=0x006C1AC
0x35F7DC  src=0x1182A0C0 dst=0x4007BE40 len=0x0000008
```

`0x117AE290 − 0x10020000 = 0x178E290`，与 Fenestra live delta 一致。
0.1.4 的 ALT 用 `0x17AE290`（= 0x117AE290 − 0x10000000）偏高 `0x20000`，
0.1.5 已改对——但只改了 boot ROM 窗，没改 payload 基址。

### 2.4 shell 命令表的 name 指针

`0x4007C3B8` 第一项（段3 装进来之后）：

```text
name=0x117A01F0 -> file 0x17801F0 = "Help"
alias=0x117A01EC -> file 0x17801EC = "H"
handler=0x40001FD3
```

按 `0x10000000` 会解出空串 / `"_H"` / 指令字节。

### 2.5 ARM→Thumb 跳板的目标

boot ROM veneer `0x400179A8`（`ldr pc,[pc,#-4]`，字面量 `0x10235619`）。
正确基址下目标 `0x10235618` = file `0x215618`，前面正好是
`bx lr`（`0x21560C`）+ `add ip,pc,#1; bx ip`（`0x215610/14`）——
标准 ARM→Thumb 入口。错基址下落在 file `0x235618` 的 cp1 指令中间。

即：0.1.7/0.1.8 的 "EXPEED 自定义 cp1 让 GUI undef" 很可能是错位产物，
**在新的正确基址实跑之前不要再引用该结论**。

## 3. 对照表（payload VA 一律 +0x20000）

| 旧标注 | 正确 VA | 内容 |
| --- | --- | --- |
| `0x10000000` | `0x10020000` | 向量表 / 镜像基址 |
| `0x1035CE30` | `0x1037CE30` | 镜像内 init 安装器 |
| `0x1035D134` | `0x1037D134` | `VBAR=0x10020000` 字面量 |
| `0x1035D144` | `0x1037D144` | 交班字面量 `0x40028FF8` |
| `0x1035D17C/180/184` | `0x1037D17C/180/184` | boot-service 槽（`bx lr`） |
| `0x1035D424` | `0x1037D424` | TTBCR/`mcrr` 序列 |
| `0x1035D45C` | `0x1037D45C` | `mcrr p15,#1,r0,r1,c2`（A9 undef） |
| `0x1035D5D4` | `0x1037D5D4` | MMU 后首次取指 IFAR |
| `0x1037CC0C` | `0x1037CC0C` | MIDR gate（**本来就对**：它是按 reset 字推的） |
| `0x1035F7A0`（段表） | `0x1037F7A0` | 段表首条 |
| `0x10383400`（第二张表） | `0x103A3400` | file 0x383400 |
| `0x10235618` | `0x10235618`（file `0x215618`） | cp1 指令；本行旧版写成 `0x10435618`，与 §2.5/`m2-rerun` 的 `0x10235618` 矛盾，**待核对** |

**注意区分两类地址**：上表只适用于"代码/数据的标注位置"。镜像里存的**字面量常量**
不随基址变：`TTBR0=0x10389000`、`TTBR1=0x10380000`、页表 `0x10381C80`/`0x10384FF8`、
`VBAR=0x10020000`、`TTBCR=0xB1003104`、交班 `0x40028FF8` 都是字节里的值，照抄即可；
变的是"这些字节在哪个 VA / 哪个 file 偏移"。

`run.py` 默认值已改为 `payload-base=0x10020000`、`--init` 入口 `0x1037CE30`。

## 4. 已实跑的一致证据

`runs/real-reset-bootram.log`（2026-11-28 08:36，`tools/` 外的一次性脚本）：

```text
-M nikon-d850,payload-base=0x10020000,entry=0x1037cba8,... -cpu cortex-a15,midr=0x410FC0F4
0x1037CBA8 -> 0x1037CD3C（bootarg 写 0x40708000）-> init -> lr=0x40028888
```

同一日志证明 MIDR gate（`0x1037CC0C`）可用 `midr=0x410FC0F4` 过掉，
并可走到 `0x40028868` 的服务调用点。

## 5. 复跑结果（2026-11-28）

- `0x10235618` 在正确基址下**不再 undef**（assisted init，全程 0 异常）；
- `--init` 在 `0x1037CE30` 下跑到 `0x40028FF8`；
- 段3 装进 boot ROM 后 `0x4007C3B8 = Help/H/0x40001FD3`，`[0x4007C5D0]`
  仍是 0（运行时槽）。

详见 [m2-rerun.md](m2-rerun.md)。
