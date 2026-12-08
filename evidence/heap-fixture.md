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

