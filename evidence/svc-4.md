# stock 路径的两次 SVC：`svc #4` 与分派表（2026-12-04）

> 0x400E8464 别名修好后，stock 路径不再 `DFAR=0xC`；它走到 stage-2 并发出
> **两次 `svc #4`**。本文记录它们从哪来、走到哪。

## 1. 来源

```asm
; 0x400288C0（ARM，窗内）
400288C0  push {r4, lr}
400288C4  svc  #4
400288C8  pop  {r4, pc}
```

gdb 在 SVC 向量 `0x10020008` 两次命中，`LR` 都是 `0x400288C8`，说明两次都来自
这一条 `svc #4`。

参数：

| 次序 | r0 | r1 | r2 | r3 |
|---|---|---|---|---|
| 1 | `0x40711438` | `0x80050100` | `0x400043A1` | `0` |
| 2 | `0` | `0x80010000` | `0x40001B31` | `0x400044E4` |

`r2` 是 Thumb 指针（`…A1/…31`），`r3` 第二次落在 `0x400044E4`——`init_kernel`
错误串附近。

## 2. 分派表

SVC 向量处理在 `0x4002E070`，`4 <= imm <= 0x1b` 时：

```asm
4002E114  ldr lr, =0x407033BC
4002E118  ldr lr, [lr]          ; 表基址
4002E11C  ldr lr, [lr, ip, lsl #2]
4002E124  bxne lr               ; 0 → 默认路径 0x4002E160
```

运行期读到的值：

```text
[0x407033BC] = 0x4007BE48
0x4007BE48: 0x400290E8 0 0 0
0x4007BE58: 0x4002915C 0 0 0      ; ← table[4] = SVC #4 handler
```

所以 `svc #4` 有真实 handler：`0x4002915C`。

## 3. handler `0x4002915C`

```asm
4002915C  msr  cpsr_c, #0x93        ; 切 SVC
40029160  mrc  p15,0,ip,c0,c0,5     ; MPIDR
40029164  and  ip, ip, #3
40029168  ldr  lr, =<per-core base>
4002916C  ldr  lr, [lr, #0x30]
40029170  sub  ip, ip, lr
40029178  ldr  lr, [lr]
4002917C  ldr  lr, [lr, ip, lsl #2] ; 每核栈/表
40029180  stmdb lr!, {sp}
40029184  mov  sp, lr
4002918C  mov  r2, #0x80000000
40029190  bic  r1, r1, r2
40029194  lsr  r1, r1, #0x10        ; 用 (r1 & 0x7fffffff) >> 16 做索引
40029198  ldr  ip, [lr, r1, lsl #2]!
```

即：按 MPIDR 选每核栈，再按 `(r1 & 0x7fffffff) >> 16` 查表跳转——
这是**跨核/服务分派**，不是普通打印。r1 的 `0x8005…` / `0x8001…` 正好是
带 bit31 标记的服务号。

## 4. 之后到哪

```text
exceptions: 2 × SVC（无 data abort）
0x40028FF8 命中 1 次（stage-2）
0x40002302 0 次，但 0x4000239E/23B6/23B8 命中
最后 PC：0x40001BE4/1ECC/1ED6 → 0x4000239E → 0x400023B6/23B8
uart：空；0x40004400（init_kernel）未命中
```

`0x4000239E` 是**另一个 monitor 输入循环**（`adr r0,#0xb8; bl puts; bl getc;
cmp -1; b 0x4000239E`），所以 stock 仍然以“回 monitor”收尾，但路径已经不含
异常回退。

## 4.1 表里到底是什么（`0x103A3430`）

`0x40029188` 的字面量是 `0x103A3430`（payload VA），按 `(r1 & 0x7fffffff) >> 16`
索引：

```text
0x103A3430: [0] 0x40000A4D  [1] 0x4000238F  [2] 0x40002109  [3] 0x40002153
            [4] 0x4000218F  [5] 0x4000222B  [6] 0x4000202F  ...
```

对应两次调用的索引：

| SVC | r1 | 索引 | 目标 | 是什么 |
|---|---|---|---|---|
| 1 | `0x80050100` | 5 | `0x4000222A` | **按 `[r0]` 打印字符串**（`ldr r5,[r4]` 后逐字节 `bl 0x40001EDC`） |
| 2 | `0x80010000` | 1 | `0x4000238E` | **monitor 主循环入口**（`push.w` 后就是 `0x4000239E` 的提示符/getc 循环） |

所以 stock 路径并不是“异常掉进 monitor”，而是**主动调用 monitor**：

```text
init_kernel 失败（r3=0x400044E4 指向 "init_kernel" 错误串）
  → SVC #4 index 5：打印错误（stock 无 console 对象，所以 uart 为空）
  → SVC #4 index 1：进入 monitor 主循环 0x4000238E
```

## 5. 判断

- `svc #4` 是**合法的跨核服务调用**，不是缺表（table[4] 有效）；
- 服务号 `0x8005xxxx`/`0x8001xxxx` 需要 peer 侧应答，单核跑不到这一步
  （`-smp 1` 停在 payload 的 `0x51340000` 时钟初始化）；
- 因此主线应当 **`-smp 2`（A15 + peer）**，单核只做对照；下一步是查
  `0x4002915C` 索引的那张表（`[lr]` 全局）与 peer 的应答条件。
