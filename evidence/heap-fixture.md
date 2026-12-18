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

> ⚠️ 本节的“第二次 alloc(0x1FF0)”已被 §7.11 撤回：`0x1FF0` 是上下文
> 未确认的 r7，不是已验证的 alloc size。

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

> 这里确认的是 CPU0/bin 遍历，不是 0x1FF0 的请求大小；后者见 §7.11。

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

### 7.11 `0x1FF0` 不是已验证的 alloc size（2026-12-14）

在 fixture 耗尽时记录 CPU0 的寄存器：

```text
heap fixture exhausted cpu=0 pc=0x40018A2A lr=0x40018A17
                        r0=0x400EA060 r7=0x000000D3
```

即 allocator 的 head 读现场：

```text
r0 = sentinel 0x400EA060
r7 = 0x000000D3
```

`0x1FF0` **不在** allocator 的 head 读现场。它只是第二次
`0x400141AA` 命中时的 r7，且该命中的 LR 已证明不是 malloc 返回。

所以当前阻塞的准确表述是：

```text
CPU0 allocator 在 0x40018A2A/0x400190xx 耗尽
第二次 0x400141AA 命中上下文未确认
0x1FF0 是未验证值，不是确认的 alloc size
```











## 8. 两个独立 head 的映射验证（2026-12-14）

把 fixture 改成两个独立 4 字节 MemoryRegion：

`	ext
0x800EA060  small head
0x800EA064  large head
`

分别带独立 callback/tag，运行 stock：

`	ext
heap small head write addr=0x0 size=4 value=0x400ea060 cpu=0
heap large head write addr=0x0 size=4 value=0x400ea060 cpu=0
heap large head read  addr=0x0 size=4 cpu=0
`

结论：

- 两个 4 字节 region 都能被客机命中；
- small/large 的写/读路径可区分；
- callback 的 ddr 都是 0，因为各自是独立的 4 字节 region；
- 目前只是诊断映射，返回 sentinel，不能作为最终 fixture；
- 下一步在这两个 callback 上分别维护 current block/guest 写状态。

## 9. 独立 head 状态机实现（2026-12-14）

两个独立 MemoryRegion 各自维护：

```text
small: current head / live flag
large: current head / live flag
```

规则：

- 读：没有 live 时分配下一块并记住；之后重复读返回同一个 head；
- 写：`0`/sentinel 视为摘除，下一次读才前进；非零指针更新当前 head；
- 不再每次读都换节点。

运行 stock 后观察到：

```text
heap large head write ... value=0x400ea060
heap large head write ... value=0x400ea060
heap fixture serve 0x400eb000
heap large head read ... head=0x400eb000
heap large head read ... head=0x400eb000   ; 重复读同一块，不再消耗

heap fixture serve 0x400ef000
heap small head read ... head=0x400ef000
heap small head write ... value=0x400f1ff8  ; guest 写内部 next
heap small head read ... head=0x400f1ff8
heap small head write ... value=0x400ef000
...
```

结论：

- small/large 两个 head 的读写已经分开；
- guest 写 head 的路径已经被捕获；
- small head 由 guest 更新为内部节点（0x400F1FF8 等），不再由 fixture 每读换块；
- 但运行仍到 monitor，`0x400141AA` 只命中 1 次；没有产生新的可验证 alloc 成功；
- 当前仍需要真实块切分/真实 bin，fixture 的状态机本身不足以推进到 T-Kernel。

## 10. 状态机后的下一次成功（2026-12-14）

独立 head 状态机运行后，第二次 `0x400141AA` 不再失败：

```text
第一次  r0 = 0x400EF000
第二次  r0 = 0x400F28B8
```

服务表分配仍通过：

```text
0x40012FB2  r0=0x3C r1=0x14
0x4001F440  r0=0
0x400043F8  r0=0
```

新的失败点：

```text
0x4000444A  r0 = 0xFFD70000
0x4000444E  r0 = 0xFFD70000
0x4002C9AC  r0 = 0x4000451C  ; "!ERROR! start_system"
lr = 0x40004455
```

所以当前阻塞已经从：

```text
CPU0 allocator bin 耗尽
```

推进到：

```text
start_system 返回 0xFFD70000
```

下一步查 `0x4000444A` 前的调用（lr=0x10021AB1）为什么返回 `0xFFD70000`。

## 11. `0xFFD70000` 的调用链（2026-12-15）

`start_system` 的最后一个检查：

```text
0x40004446  bl 0x40018988
0x40018988  b.w 0x4001781C
0x4001781C  movw ip,#0x19F3 ; movt ip,#0x1002 ; bx ip
            -> 0x100219F3
```

payload 侧：

```text
0x10021A20  blx 0x101E2318  ; r0=0x2C，返回 0x400F50B8（成功）
0x10021A86  bl  0x10021B98  ; r0=0x28，r1=sp+0x38
0x10021A8A  r0 = 0xFFD70000
0x10021AB8  r4 = 0xFFD70000
```

`0x10021B98` 是 veneer：

```text
0x10021B98  movs r2,#0
0x10021B9A  b.w 0x101E1648
```

即 start_system 的 `0xFFD70000` 来自 `0x10021B98 -> 0x101E1648`。

下一步查 `0x101E1648` 为什么返回 `0xFFD70000`。

## 12. `0xFFD70000` 落在服务 dispatcher（2026-12-15）

`0x101E1648` 本身是 veneer：

```text
0x101E1648  movw ip,#0x2F05
0x101E164C  movt ip,#0x4001
0x101E1650  bx ip
        ->  0x40012F05
```

即：

```text
0x10021B98 -> 0x101E1648 -> 0x40012F04
```

调用现场：

```text
r0 = 0x28        ; service/request number
r1 = sp+0x38     ; request structure
```

`0x40012F04` 内部：

```text
0x40012F64  ldr r7,=0xFFD70000
0x40012FD8  cmp ip,sl          ; sl = 0x103A49F0
0x40012FDC  movne r5,r7        ; mismatch -> 0xFFD70000
```

请求结构由调用者先写：

```text
[sp+0x38] = 0x800
[sp+0x3C] = 1
[sp+0x40] = ...
```

所以当前不是 allocator，也不是 `0x4000E6A6`，而是：

```text
start_system 下发 service 0x28
-> 0x40012F04 的 service dispatcher/table 校验失败
-> r5 = 0xFFD70000
```

下一步查 `[0x4007C6E8+8]` 的服务表、entry 0x28 和期望的
`0x103A49F0` 之间为何不匹配。






## 13. 服务表 entry 0x28 为空（2026-12-15）

QMP 读取服务表：

```text
[0x4007C6E8]   = 0x78
[0x4007C6E8+4] = 0x10
[0x4007C6E8+8] = 0x400F6CB0   ; service table base
```

entry 0x28 的位置：

```text
base + 0x28*0x40 - 0x40 = 0x400F7670
```

QMP 读到：

```text
0x800F7670: 0x00000000 0x00000000 0x00000000 0x00000000
0x800F6CB0: 0x00000000 0x00000000 ...
```

而 dispatcher 期望：

```text
[entry+4] == 0x103A49F0
```

所以 entry 0x28 是**空条目**，`ip` 为零，`ip != sl`，返回
`0xFFD70000`。

当前阻塞的具体形式：

```text
service 0x28 的 table entry 未初始化
0x400F7670 区域全 0
期望 [entry+4] = 0x103A49F0
```

下一步不是改 dispatcher，而是查谁应该初始化这张服务表（`0x400F6CB0`），
以及 `0x103A49F0` 这个期望对象/方法的来源。


## 14. 不能仅凭 post-boot QMP 断言 entry 0x28 为空（2026-12-15）

QMP 在 boot 到 monitor 后读服务表：

```text
[0x4007C6E8]   = 0x78
[0x4007C6E8+4] = 0x10
[0x4007C6E8+8] = 0x400F6CB0
```

并读：

```text
0x800F6CB0: all 0
0x800F6E70: all 0   ; entry 8
0x800F6EB0: all 0   ; entry 9
0x800F70D0: all 0   ; entry 0x11
0x800F7670: all 0   ; entry 0x28
```

但之前 service 0x8/0x9/0x11 的调用是**成功通过** dispatcher 的，这说明：

```text
post-boot snapshot 里全零 != service 调用时 entry 一定为空
```

可能原因：表在调用后才清零、QMP 读到的物理页不是当时映射、或表是临时构造的。
因此不能只凭此快照把 `0x400F7670` 直接判定为根因。

另外，payload 文件偏移 `0x17A12F4`（VA `0x117C12F4`）附近有一串数据：

```text
0x4007C6E8
0x400F6CB0
0x103A49F0
0x4007C630
0xFFFFEE00
0xFFFFF500
0xFFFFEF00
0xFFFFD700
0xFFFFDF00
...
```

这更像一个**服务表模板/常量表**，而不是直接把 `0x400F7670` 清零。
下一步必须在 `0x40012F60..0x40012FDC` 的**调用时**抓 `r4`、`[r4+4]`，
并与 service 0x8 的同一现场对比，才能确认 entry 0x28 失败的真实原因。


## 15. entry 0x28 实际上被初始化（2026-12-16）

加了透明的 service-table probe（PA `0x800F6CB0`，读/写转发 DRAM）后，
运行时捕获到初始化写：

```text
svc table write 0x400F768C .. 0x400F76AC  value=0  pc=0x40012D32..0x40012D42
svc table write 0x400F7684 value=0          pc=0x40012D44
svc table write 0x400F7674 value=0x103A49F0 pc=0x40012D46
svc table write 0x400F7688 value=0          pc=0x40012D48
```

即：

```text
entry 0x28 的 [entry+4] 地址 0x400F7674 被写成 0x103A49F0
```

所以上一节“entry 0x28 是空的”只是 **post-boot QMP 快照**，
不是调用时状态；实际启动代码 `0x40012D3x` 会初始化它。

目前仍不知道：

- 初始化发生在 service 0x28 调用之前还是之后；
- dispatcher 在调用时看到的 `[0x4007C6E8+8]` / `r4` 是否指向这张表；
- 为什么 service 0x28 仍返回 0xFFD70000。

下一步必须在 service 0x28 调用时抓 `r4` 和 `[r4+4]`（或对 base pointer
`0x4007C6F0` 也做读探针），不能再拿 post-boot 快照当根因。

补充：当前 probe 只看到对 entry 0x28 的**初始化写**，没有看到 dispatcher
对该 entry 的运行时读（过滤范围 0x400F7670..0x400F76AF）。这进一步说明
调用时 `r4` 可能没有指向这里，或表基址指针在调用时还不是 0x400F6CB0；
需要先抓 `[0x4007C6F0]` / r4。



## 16. 表基址运行时读数（2026-12-17）

增加第二个透明 probe（PA `0x8007C6E8`，只记录读 `[+8]` 即表基址）后，
运行时读到：

```text
svc hdr read 0x4007C6F0 = 0x400F6CB0  pc=0x40012D2A  r0=0x28  r4=0x103A49F0
```

这是 `0x40012D2x` 初始化循环（r0=0x28 时同样在初始化 entry 0x28）读到的
表基址；`0x40012D46` 随即把 `0x400F7674` 写为 `0x103A49F0`。

结论：

```text
表基址在初始化时是 0x400F6CB0
entry 0x28 确实被写成 [entry+4]=0x103A49F0
```

但还没有抓到 service 0x28 调用时 `0x40012FCE` 附近的 `r4/[r4+4]` 读；
加 probe 后 8 秒内 `0x40012F60` 只命中 2 次、没有到达
`0x4000444A`，可能是 probe/日志把启动拖慢了，不能据此判断失败已消失。

下一步需要延长运行时间或在 `0x40012F60`/`0x40012FCE` 上做断点，
只抓 service 0x28 那一次。
