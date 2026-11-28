# M2：T-Kernel 入口与 boot shell（2026-11-28 修订）

> 本版按 [bootrom-base.md](bootrom-base.md) 的基址更正（payload 基址
> `0x10020000`）重写了 0.2.9～0.3.1 的三条结论：
> `0x400034B8` 不是阻塞、命令表不是"缺映射"、undef 的真身是
> `0x10235618` 且属于基址错位的次生现象。

## 1. 现状

真实 reset（`payload-base=0x10020000`、`entry=0x1037CBA8`、
`midr=0x410FC0F4`）已经越过 MIDR gate、跑完 init，进入 `0x40000000` 窗，
最后停在 boot monitor 的输入/命令循环：

```text
0x400022F8 ... 0x4000232C   ; 读串口/键盘，比较 0xD/0xA/8
```

`runs/real-reset-bootram.log` 末尾：

```text
d850-halt: pc=0x00000ff0 r0=0x40711b9c sp=0x40711b9c lr=0x40028888 return_ok=false
```

`lr=0x40028888` = `0x40028868` 处 `blx r3` 的下一条；`r3` 取自
`[0x4007C5D0]`，该槽在静态镜像里是 **0**，所以 `blx` 跳到 0，
PC 沿零页滑到 `0xFF0` halt。这不是 MMU/入口问题。

## 2. T-Kernel 在 `0x40000000` 窗内（窗内地址，与基址无关）

```text
0x40004153  module initialize error
0x400044E3  @!ERROR! init_kernel
0x400044FC  !ERROR! init_system_slave
0x4000451B  @!ERROR! start_system
0x40006033  @!ERROR! SMP Initialize
0x4001A0EC  T-Kernel/OS SVC in execution
0x4002FF43  @FirstLoad1 Start
0x4002FF58  FirstLoad1 End
0x4002FF68  FirstLoad2 Start
0x4002FF7C  FirstLoad2 End
```

代码：`0x4002FE44` 起是 FirstLoad 相关函数，`0x40004400` 起是
init/start_system 序列，`0x400022F8` 是 boot monitor 循环。

## 3. boot shell 命令表：静态只有 `Help`

解析器 `0x40001F38`（Thumb）：

```text
0x40001F70  ldr r5,=0x4007C3B8
0x40001F78  ldr r0,[r5]            ; 表项[0].name，0 = 表结束
0x40001F82  ldr.w r1,[r5,r7,lsl #2] ; r7 = r4*3 -> +12 字节/项
0x40001F86  blx 0x40017950         ; strcmp(input, name)
0x40001F90  ldr r1,[r0,#4]         ; alias
0x40001FC6  ldr r1,[r0,#8]         ; handler
0x40001FD0  bx  r1
```

段3（`dst=0x4007C2C8, srcVA=0x1182A0C8, len=0x6C1AC`）装进来之后：

```text
0x4007C3B8  name=0x117A01F0 "Help"  alias=0x117A01EC "H"  handler=0x40001FD3
0x4007C3C4  name=0 -> 表在此结束
```

`handler 0x40001FD3`（Thumb）就是解析器后面的 `0x40001FD2`
（`push.w {r4-r8,lr}`，打印帮助）。也就是说**静态表里只有 `Help`**，
其余命令是运行时注册的；"哪个命令启动 T-Kernel"不能从静态镜像里读出来。

> 0.3.0 的"`0x4007C3B8` 全 0、这段没被重建"只说明
> `build_bootrom_correct.py` 只装了段1+段2；不是基址问题，也不是数据不存在。

## 4. `0x40028868` 的服务槽

```text
0x40028868  push {r3,lr}
0x4002886C  ldr  r3,=0x4007C5D0
0x40028870  ldr  r1,=0x80200100
0x40028880  ldr  r3,[r3]
0x40028884  blx  r3
0x4002888C  pop  {r3,pc}
```

`[0x4007C5D0] = 0` 在段3 镜像里也是 0——这是**运行时注册槽**，不是缺代码。
init 只写了 `[0x4007C2E0]=0x10`、`[0x4007C2E4]=1`，没写 `0x4007C5D0`。
所以冷跳进 `0x40004400` 必然在第一次服务调用时掉到 PC=0（0.3.1 记录的现象）。

## 5. 撤回的结论

| 0.2.9～0.3.1 的说法 | 实测/静态复核 |
| --- | --- |
| `0x400034B8` 的 Thumb 指针在 ARM 态执行 → undef | `[0x400291B8]=0x4000094D`（bit0=1），`0x4000094C` 本就是 Thumb；`qemu.log` 显示 `0x400034B8` 正常执行并返回 `0x4000095A` |
| 4167 次 undef 发生在 `0x400034B8` | 首次 undef 在 `0x10235618`（`44 fc 00 21`），递归是因为 `VBAR=0x10020000` 在错基址下落进代码；**正确基址复跑后 0 异常**（[m2-rerun.md](m2-rerun.md)） |
| 命令表因基址偏移而"全 0" | 是段3 没装；装上后有 `Help` |
| T-Kernel 服务表"缺失" | 槽 `0x4007C5D0` 运行时填；静态为 0 是正常的 |

## 6. 下一步

1. 用正确基址重跑 assisted init（`--init` 现默认 `0x1037CE30`），确认
   `0x10235618` 不再 undef（这条同时能检验 0.1.8 的 cp1 结论）。
2. 用段3 重建 bootrom（`tools/rebuild_bootrom.py`，默认 `--layout sdl`），
   重跑冷跳，观察 `0x4007C3B8`/`0x4007C5D0`。
3. 找 `[0x4007C5D0]` 的注册者（init 之后的 `str`），比继续猜 shell 命令更直接。
4. 仍属夹具：`0x40708000` 页表、`[0x400E8450]`、自然上电的 mask ROM/时钟/PMIC。
