# Heap fixture: read-triggered large-bin nodes (2026-12-07)

> 目标：不改 stock 字节，让 allocator 按已实测的节点格式拿到一块，观察
> alloc 成功后的下一处失败。

## 1. 为什么原来的 fixture 没生效

原来的 `D850_HEAP_FIXTURE` 在 machine init 时直接写：

```text
0x400EA064 = 0x400F0000
```

但 boot 后面的 heap init 会把 bin 头重新初始化为空链表，所以写得太早，
fixture 被覆盖；`0x400F0000` 也不是已验证节点地址。

## 2. 新 fixture：读触发

在 PA `0x800EA064` 放 4 字节 MMIO overlay（VA `0x400EA064`）：

- 第一次读：写节点 `0x400EB000` 的字段并返回 `0x400EB000`；
- 第二次读：写节点 `0x400FC000` 的字段并返回它；
- 之后：返回 sentinel `0x400EA060`。

节点字段按 [heap-alloc.md](heap-alloc.md) 已验证格式：

```text
[node-8]  end
[node]    self
[node+4]  sentinel 0x400EA060
[node+8]  self+8
[node+0xC] self+8
```

这样节点是在 heap init 之后才建立，不会被覆盖。

## 3. 实测

命令：

```sh
D850_HEAP_FIXTURE=1 D850_SERVICE_ACK=1 \
  qemu-system-arm -M nikon-d850,...,bootrom=...,\
  -cpu cortex-a15,midr=0x410FC0F4 -smp 2 ...
```

stderr：

```text
nikon-d850: heap fixture at large-bin head
nikon-d850: heap fixture serve 0x400eb000
nikon-d850: service ack model at 0x8007C5D4
```

in_asm：

```text
0x40018a64 命中 1 次     ; allocator 取块路径
exceptions: 2 × SVC
最后 PC: 0x4000239E ...  ; monitor 输入循环
```

结论：

```text
allocator 第一块已经取到
但 boot 仍在 init_kernel 错误路径中进 monitor
没有到 0x400141A6 / 0x40004400
```

## 4. 当前解释

fixture 只覆盖了 **第一次** large-bin 读；下一步要么：

1. 继续给 allocator 后续请求供块（读计数/多节点）；
2. 或直接抓 `0x400141A6` 处 alloc 的返回值和第二次请求大小；
3. 确认 init_kernel 当前错误是不是已经不再是 allocator。

## 5. 状态

```text
read-trigger fixture：已实现并验证第一次 serve
alloc 取块：命中
init_kernel：仍未进入
```

## 6. 22:00 双点取证（2026-12-07）

### 6.1 `0x400141A6` alloc

把 fixture 扩成：

```text
0x800EA064（large head）
0x800EA060（small head）
```

两个 head 都按读计数返回节点，节点地址按 `0x20000` 递增。

第一次完整运行：

```text
0x400141AA  r0 = 0x4010B000
            r7 = 0x00002FF0
```

即：

```text
open path 的 alloc(0x2FF0) 成功
```

之前只覆盖 `0x400EA064` 时，`0x400141AA` 仍是 `r0=0`；说明这条
alloc 实际会读 **small head `0x400EA060`**，不能只补 large head。

### 6.2 init_kernel 错误已变成 start_system

SVC 打印处 `0x4002C9AC`：

```text
r0 = 0x4000451C  -> "!ERROR! start_system"
lr = 0x40004455
```

`0x4000451C` 的字符串确认：

```text
!ERROR! start_system
!ERROR! init_kernel
!ERROR! init_system_slave
```

所以 allocator 夹具已经把错误从 `init_kernel` 推进到 **start_system**。

### 6.3 start_system 的第一个失败检查

错误分支 `0x4000444E`：

```text
r0 = 0xFFF50000   ; 错误码
```

回溯到：

```text
0x400043F0  start_system
0x400043F4  bl 0x40019166
0x400043F8  cmp r0,#0
0x400043FA  blt error
```

`0x40019166` 内部：

```text
0x4001916C  bl 0x40021416   -> r0 = 0
0x40019174  bl 0x4001F336   -> r0 = 0xFFF50000
0x40019178  cmp r0,#0
```

即：

```text
0x40021416：成功返回 0
0x4001F336：最终返回 0xFFF50000
```

`0x4001F336` 在 `0x4001F378` 时 r0 还是 `5`，说明不是入口立即失败，
错误在它后续路径里产生。

进一步抓到：

```text
0x4001F406  bl 0x4000E6A6
0x4001F40A  r0 = 0xFFF50000
0x4001F40E  movlt r5,r0
0x4001F448  r5 = 0xFFF50000
```

`0x4000E6A6` 的第一道检查：

```asm
4000e6ac  ldr  r0, [r0, #4]
4000e6b0  bics r0, r0, #0xc1
4000e6b4  ldrne r0, =0xFFF50000
4000e6b8  bne  0x4000E7B4
```

调用时：

```text
r0 = 0x4010DE38   ; 输入结构
[r0+4] = r7 = 0x4010DDE4
```

即 flags 字段是 `0x4010DDE4`，包含 `~0xC1` 的非零位，直接返回
`0xFFF50000`。

所以下一步不是继续追 allocator，而是查 start_system 输入结构的
`+4` flags 为什么被填成 `0x4010DDE4`（或它本来应该是什么）。



### 6.4 结论

```text
heap allocator：已通过 0x400141A6 的 0x2FF0 请求
init_kernel：已通过
start_system：失败于 0x40019166 -> 0x40021416
错误码：0xFFF50000
```

下一步应检查 `0x4001F336` 后续路径为什么返回 `0xFFF50000`，
而不是继续加 heap 节点。

## 7. 22:00 自动任务：r7 来源与 stack 重叠（2026-12-08）

### 7.1 `r7` 变成 `0x4010DDE4` 的位置

```text
0x4001F3E2  bl 0x40020752
0x4001F3E6  r7 = 0x4010DDE4
```

调用前：

```text
0x4001F3E2  r7 = 0x40
0x40020752  entry r13 = 0x4010DE30
0x400207E4  r13 = 0x4010DE18
0x4001F3E6  r13 = 0x4010DE30
```

`0x40020752` push 了 `{r4,r5,r6,r7,r8,lr}`，保存的 r7 槽是
`0x4010DE24`；返回后 r7 变成 `0x4010DDE4`，说明保存槽被覆盖。

### 7.2 根因：fixture 节点压到 stack

16 节点 fixture 使用：

```text
0x400EB000 + i * 0x20000, size 0x10000
```

其中一个节点覆盖：

```text
0x4010D000..0x4010E000
```

而当前 stack 在：

```text
0x4010DE30
```

输入结构在：

```text
0x4010DE48
```

所以 `0x4010DDE4` 不是固件 flags，而是 **fixture 节点/stack 重叠造成的
栈内容破坏**。

### 7.3 修正 fixture

改成 8 个安全节点：

```text
0x400EB000 + i * 0x4000, size 0x4000
last end = 0x4010B000
```

全部位于 stack 下方。

### 7.4 修正后的结果

```text
heap fixture serve 0x400eb000 ... 0x40107000
0x400141AA r0 = 0x400EF000
0x4000E6A6 flags 检查通过
start_system 的 FFF50000 不再出现
```

新的下一处失败：

```text
0x4001F440  r0 = 0xFFDF0000
```

它来自：

```text
0x4001F43C  bl 0x40012F04
```

`0x40012F04` 校验请求/服务表；输入结构在 `0x400F1E50`。
下一步查 `0x40012F04` 为什么返回 `0xFFDF0000`。

### 7.5 `FFDF0000` 的下一层

`0x40012F04` 尾部：

```asm
40012fa2  ldr  r5, [r6, #0x1c]
40012fa4  cmp  r5, #0
40012fa6  ble  0x40012FC0
40012fa8  adds r0, r5, #3
40012faa  bic  r1, r0, #3
40012fae  ldr  r0, =0x4007C6CC
40012fb0  ldr  r0, [r0]
40012fb2  bl   0x40018EB2
40012fb6  movs r8, r0
40012fba  it eq
40012fbc  ldreq r5, =0xFFDF0000
40012fbe  beq  0x4001304C
```

即：

```text
0x40018EB2 返回 0 -> r5 = 0xFFDF0000
```

这不是 flags 错误，而是 **又一次分配失败**。下一步记录：

```text
[r6+0x1c]      ; 请求大小
[0x4007C6CC]   ; 计数/倍数
0x40018EB2 的 alloc 入参/返回值
```

### 7.6 服务分配通过后的下一个 alloc（2026-12-10）

在 8 个安全节点后增加两个 0x1000 节点：

```text
0x4010B000
0x4010C000
```

结果：

```text
0x40018EB2(0x3C,0x14) -> 0x0（成功）
0x4001F440 r0 = 0
```

但随后 **第二次** `0x400141A6` 的 alloc 失败：

```text
0x400141AA  r0 = 0
            r7 = 0x1FF0
```

所以新的真实阻塞是：

```text
第二次 open/alloc(0x1FF0) 没有块
```

再补一个 `0x4010E000`/0x2000 节点会进入异常/不正常路径，不能继续
用任意地址堆节点；下一步必须查这个 0x1FF0 请求的真实 bin/页池。

### 7.7 `LR=0x4001B398` 不是 malloc 返回（2026-12-11）

第二次 `0x400141AA` 现场的 `LR=0x4001B398` 不能直接当成 allocator
返回地址。对应代码：

```asm
4001b390  mov r0, r4
4001b394  bl  0x4002DD1C
4001b398  add r0, r0, #1
```

而 `0x4002DD1C` 是：

```asm
4002dd1c  ldrex r1,[r0]
4002dd20  sub   r2,r1,#1
4002dd24  strex r3,r2,[r0]
4002dd34  bx lr
```

这是**原子递减**，不是分配器。

所以当前不能把第二次 0x1FF0 失败解释为“0x4001B398 调用了
malloc”。需要先确认 CPU/上下文；`-smp 1` 对照根本到不了 stage-2
（0x400141AA 命中 0 次），说明它是双核路径的一部分。

### 7.8 fixture 耗尽时的 CPU 上下文（2026-12-12）

在 fixture 耗尽路径记录 `current_cpu` 和 PC：

```text
heap fixture exhausted cpu=0 pc=0x40018a2a lr=0x40018a17
```

以及后续大量的：

```text
heap fixture exhausted cpu=0 pc=0x4001908e lr=0x40018ad5
heap fixture exhausted cpu=0 pc=0x400190fe lr=0x40018ad5
heap fixture exhausted cpu=0 pc=0x4001910a lr=0x40018ad5
heap fixture exhausted cpu=0 pc=0x40018a4e lr=0x40018a17
```

说明：

```text
第二次 0x1FF0 的分配路径确实在 CPU0
走的是 0x40018xxx/0x400190xx 的 bin 遍历
不是 CPU1
```

继续把节点加到 16 个仍会在这些 PC 上耗尽，说明它不是“再加几个节点”
的问题，而是 allocator 需要真实的 bin/页池结构。

### 7.9 不能简单重复返回同一个节点（2026-12-12）

试过让 head 每次读都返回同一个节点：

```text
0x400EB000，size 0x1000
```

结果：

```text
0x400141AA 命中 1
stage-2 / 0x40004400 命中
exceptions = 6536
最后 PC 在 0x00000FD4..0x00001000
```

即：

```text
同一个节点被重复分配 -> 低地址/异常风暴
```

所以正确下一步不是“每次读都返回新节点”，也不是“永远返回同一个”，
而是：

```text
跟踪 guest 对 head 的写，模拟 block 被摘除/切分
```

这需要把 fixture 从“读计数”改成“head 写状态机”。

### 7.10 head 读取地址确认（2026-12-13）

给 fixture 读入口加无条件探针后，实际访问是：

```text
heap fixture read addr=0x0 size=4 cpu=0
```

并且每次读都命中同一个 offset 0，随后 serve 新节点。

说明：

- allocator 确实走到 fixture；
- 读是 4 字节、CPU0；
- 当前 small/large head 共用同一个 4 字节 alias，**无法区分两个 head**；
- 之前把 region 改成 8 字节的尝试没有命中，需要改用两个独立
  4 字节 MemoryRegion（0x800EA060 和 0x800EA064），而不是一个 8 字节区。








