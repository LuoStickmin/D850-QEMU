# boot monitor 控制块写探针：`0x4007C3B8` / `0x4007C3D0` / `0x4007C5D0`

> 2026-11-29。目的：找出**谁**在运行期填这三个位置——
> 命令表 `0x4007C3B8`、console 对象 `0x4007C3D0`、服务分派槽 `0x4007C5D0`。
> 这三处都是 RAM（在 `--bootrom` 的 7 MiB 窗内），未建模访问探针看不到，
> 所以给机器加了 `watch=on`：`0x4007C000..0x4007CFFF` 这一页用 MMIO overlay
> 转发到同一块 RAM，并把写操作的 PC/地址/值打进日志。

## 1. 为什么要看这三个

```asm
; putc 0x40001EDC                ; getc 0x40001EB2
0x40001EDE  ldr r0, =0x4007C3D0   0x40001EB6  ldr r0, =0x4007C3D0
0x40001EE2  ldr r0, [r0]          0x40001EB8  ldr r0, [r0]
0x40001EE4  cmp r0, #0            0x40001EBA  cmp r0, #0
0x40001EEC  beq -> return -1      0x40001EC2  beq -> return -1
0x40001EFC  blx 0x40028708        0x40001EC8  bl  0x40001BB6
```

`0x40028708`（写）/ `0x400286D0`（读）都再从 `[0x4007C5D0]` 取真正的设备例程：

```asm
0x40028714  ldr r3, =0x4007C5D0
0x40028724  ldr r3, [r3]
0x40028728  blx r3            ; r0 = {handle,len,buf,consumed}, r1 = 0x80840400
```

镜像里 `[0x4007C3D0] = 0`、`[0x4007C5D0] = 0`，所以 putc/getc 一律返回 -1，
shell 停在 `0x40002302` 空转——这是每次 run 的末尾 PC，也是 `uart=0B` 的原因。

## 2. 探针改动（`qemu/nikon-d850-lab.c`）

- 新增机器选项 `watch=on`；
- 在 `0x4007C000` 铺 4 KiB `MemoryRegionOps`，读写都转发到 `bootrom` 的 RAM
  （`memory_region_get_ram_ptr` + 偏移），写时打印：

  ```text
  d850-watch: pc=0x........ wr addr=0x4007c... size=N value=0x........  [<-- hot]
  ```

- `hot` 标记的就是上面三个槽；rom loader 在 reset 时的填充（pc=0）不打印。

## 3. 验证探针本身工作

assisted init（`--init`，entry `0x1037CE30`，8 s）：

```text
d850-watch: pc=0x1037d60c wr addr=0x4007c2e0 size=4 value=0x00000010
d850-watch: pc=0x1037d61c wr addr=0x4007c2e4 size=4 value=0x00000001
d850-watch: pc=0x4002909c wr addr=0x4007c348 size=4 value=0x00711880
d850-watch: pc=0x4000095e wr addr=0x4007c34c size=4 value=0x103a3f70
d850-watch: pc=0x10235628 wr addr=0x4007c000 size=4 value=0x00000000   （零填充 0x4007C000..）
...
```

共 182 条。前两条正是文档里 init 写 `0x4007C2E0=0x10`、`0x4007C2E4=1`，
证明探针在 MMU 开/关两种状态下都能命中。

## 4. 结果：真实 reset 30 s 内，这一页**一次写都没有**

```text
-M nikon-d850,payload-base=0x10020000,entry=0x1037cba8,...,bootrom=runs/bootrom_seg3.bin,watch=on
-cpu cortex-a15,midr=0x410FC0F4 -smp 2
qemu-system-arm: info: nikon-d850: watching writes in 0x4007c000..0x4007d000
d850-watch 行数：0
```

同一时段里 real reset 确实进了 `0x40028FF8` 和 boot monitor `0x40002302`
（见 [m2-rerun.md](m2-rerun.md)），所以不是"没跑到"。

也就是说：**命令表、console 对象、服务槽都是纯静态数据，我们跑的代码从不填它们。**

> ⚠️ 2026-11-29 补充：这个"零写"可能受 **VA→PA 映射**影响——如果客机读写的窗口
> 是 DRAM 里的副本（`0x40000000 → 0x80000000`），写就会落在 `0x8007Cxxx` 而
> 被我们漏掉。见 [console-attempt.md](console-attempt.md)。
assisted init 那次也只有 `0x4007C2E0/4`、`0x4007C348/34C` 和一次零填充
（`0x4007C000..0x4007C0B4`，PC `0x10235628/2C`），**没有**碰这三个槽。

## 5. 静态对照：注册代码在哪、为什么没执行

- `[0x4007C3D0]` 在窗内只有两处引用：`0x40001F28`（putc 字面量）和
  `0x40000A5C`（另一个字面量池）。用这个字面量的代码在 `0x400009A2`：

  ```asm
  0x400009A2  ldr r0, =0x4007C3D0
  0x400009A4  str r4, [r0]          ; 注册 console 对象
  ```

  它是 `0x4000094C` 这个函数的一段。assisted 路径在 `0x4000097C` 就拐走了
  （之后 `blx 0x400179A8` → `0x10235618`），没走到 `0x400009A2`；
  real reset 路径的 trace 里出现过 `0x40000998`，但这一页的写探针没有记录，
  说明 `0x400009A4` 实际没有执行（或走了另一边）。
- `[0x4007C5D0]` 在窗内有 **72** 处引用，集中在 `0x400279B0..` 的服务桩
  ——它是整个设备 I/O 的分派指针，不只 console 用。
- `[0x4007C3B8]` 只有解析器 `0x400020F0` 一处引用，静态表里只有 `Help`。

## 6. 结论与下一步

1. 控制台不是"打印函数没实现"，而是**整个 I/O 分派槽 `[0x4007C5D0]` 为 0**；
   在它被填之前，`Help`、提示符、回显全都不可能工作。
2. 注册代码存在（`0x400009A4`），但我们的两条路径都没执行到。下一步二选一：
   - **追 `0x4000094C` 的分叉**：找出从 `0x4000097C`/`0x40000998` 到
     `0x400009A4` 的条件（大概率是某次设备探测/返回值判断），把那个条件补上；
   - **直接造对象**：在 bootrom RAM 里放
     `{handle=1}` 的对象、把 `[0x4007C3D0]` 指过去，并给 `[0x4007C5D0]`
     填一个按上述 ABI 实现的 stub（r0=结构指针、r1=0x80840400/读操作码、
     成功返回 0），把字节接到 QEMU chardev——立刻就能看到提示符并喂 `Help`。

## 7. 复现

```sh
# 构建（overlay 已含 watch）
cp qemu/nikon-d850-lab.c qemu/nikon-d850-lab.h $QEMU/hw/arm/
ninja -C $QEMU/build qemu-system-arm

# 真实 reset + 写探针
timeout -s INT 30 $QEMU/build/qemu-system-arm \
  -M nikon-d850,payload-base=0x10020000,entry=0x1037cba8,flash-size=0x2000000,\
bootrom=runs/bootrom_seg3.bin,watch=on \
  -cpu cortex-a15,midr=0x410FC0F4 -m 128M -smp 2 -display none -monitor none \
  -serial null -D runs/watch/qemu.log -d in_asm,int,guest_errors \
  -no-reboot -nic none -kernel "$FW/b1330_131.bin"
grep -a d850-watch runs/watch/qemu.log
```

辅助入口同理，把 `entry` 换成 `0x1037ce30` 并加
`bootrom-tables=on,bootrom-arg=0x00708000`。
