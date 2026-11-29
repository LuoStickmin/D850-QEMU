# console 打通尝试：对象 + 服务桩已就位，客机仍不消费（2026-11-29）

> 本文记录一次**未完成**的尝试，避免后来者重复踩坑。结论：`console=on` 的
> 机器侧管线全部装好且自检通过，但客机的 `putc`/`getc` 根本不读我们改的字面量，
> 怀疑客机执行的是窗口在 **DRAM 的另一份副本**（VA→PA ≠ 恒等）。

## 1. 目标与 ABI

`watch` 那轮已经确认：`putc 0x40001EDC` / `getc 0x40001EB2` 先读
`[0x4007C3D0]`（console 对象），再经 `0x40028708`（写）/`0x400286D0`（读）
从 `[0x4007C5D0]` 取设备例程。两个包装器构造的结构是：

```text
r0 = &{handle, len, buf, consumed_ptr}
r1 = 0x80840400 (写) / 0x80830400 (读)
r2 = 调用者的 LR
返回 r0 = 0 表示成功；consumed_ptr 写回实际字节数
```

于是“造对象 + 造桩”就能绕开缺失的注册代码。

## 2. 做了什么（`console=on`）

- 对象 `0x400F0100 = {0x100, 1, 0, 0}`（`[+4]` 是 handle，必须非 0）；
- 指针槽 `0x400F0300 = object`、`0x400F0304 = stub`；
- ARM 桩 `0x400F0000`（`arm-none-eabi-as` 汇编，128 B）：按上面的 ABI
  把 `len` 字节写到 TX，或从 RX 取 1 字节；`consumed` 写回；返回 0；
- TX/RX 寄存器 `0x400F0200/04/08`（MMIO，接 serial chardev 和有界输入缓冲）；
- 重指字面量：`0x40001F28`（对象）、`0x40028704/3C`（服务槽）；
- 输入来自 `console-input` 文件（`Help\n`），输出进 `-serial file:...uart.log`。

顺带修了一个**真实**问题：bootrom 原来用 `rom_add_blob_fixed` 在 reset 时写入，
会把 init 阶段打的补丁覆盖掉；改为 init 时 `memcpy` 直接进 RAM。

## 3. 结果

| 检查 | 结果 |
| --- | --- |
| 机器侧自检（host 读 `0x4007C3D0`） | ✅ `0x400f0100` |
| 对象/桩/输入安装 | ✅ `console object 0x400f0100, stub 0x400f0000, 5 input bytes` |
| 客机相关 TB 被翻译 | ✅ `0x40001eb2`、`0x40001edc`、`0x400021ee`、`0x40002302` |
| 客机经页 overlay 读 `0x4007C3D0` | ❌ 回调只被自检命中 |
| 把 `0x40001F28` 改成 `0xDEADBEE0` | ❌ 客机没有读它（无 `0xdeadbee0` 访问） |
| 桩 `0x400F0000` | ❌ 从未执行 |
| `uart.log` | ❌ 仍只有 1 字节 `0x04`（来自机器内其它调试路径） |

## 4. 假设：客机跑的是 DRAM 里的窗口副本

M1 的证据是 payload 的 TTBR1 把 `0x40000000..` 映射到物理 `0x80000000`。
如果 real reset 的页表也这样，那么：

- 客机取指 `VA 0x40002302` → `PA 0x80002302`；
- 客机读 `VA 0x4007C3D0` → `PA 0x8007C3D0`；
- 我们打在 `PA 0x4000xxxx`（bootrom RAM）上的补丁全部不可见。

这也解释了写探针的异常：assisted 路径能抓到 182 次写（确实写
`PA 0x4007C000`），real reset 抓到 **0** 次——可能不是没人写，而是写到了
`PA 0x8007Cxxx`。**所以 `d850-watch.md` §4 的"零写"结论要加这个前提。**

## 5. 下一次一次构建就能判定

把同一个 poison 同时写到两处，看哪一处被读：

```text
PA 0x40001F28  -> 0xDEADBEE0     (bootrom RAM，已试：无命中)
PA 0x80001F28  -> 0xDEADBEE0     (DRAM 副本)
```

- 命中 `0x80001F28` → 证实 DRAM 副本；之后对象/桩/槽放到 `0x800F0000` 一带，
  写探针也要看 `0x8007C000`；
- 都不命中 → 读 TTBR0/TTBR1/TTBCR 实际值（机器里已有 `D850DBG` 钩子可复用），
  按页表算出真实 PA。

## 6. 复现

```sh
cd /path/to/D850-QEMU
printf 'Help\n' > runs/console/in.txt
$QEMU -M nikon-d850,payload-base=0x10020000,entry=0x1037cba8,\
flash-size=0x2000000,bootrom=runs/bootrom_seg3.bin,console=on,\
console-input=runs/console/in.txt \
  -cpu cortex-a15,midr=0x410FC0F4 -m 128M -smp 2 -display none -monitor none \
  -serial file:runs/console/uart.log -D runs/console/qemu.log \
  -d in_asm,int,guest_errors -no-reboot -nic none \
  -kernel "$FW/b1330_131.bin"
```

看 `runs/console/qemu.err` 的 `console self-test`/`console object` 行、`uart.log`
是否出现 `\nTM> ` 提示符，以及 `qemu.log` 里有没有 `d850-con: tx`。
