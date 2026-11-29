# Read-watch：真实 reset 读的是 DRAM 别名 0x80001F28

日期：2026-11-29

## 目的

判定 guest 的 `0x40000000` 窗到底来自：

- PA `0x40001F28`（bootrom RAM），还是
- PA `0x80001F28`（TTBR0_S 映射后的 DRAM 副本）。

## 方法

1. 新增机器选项 `readwatch=on`：在 PA `0x40001F28` 和 `0x80001F28`
   各放一个 4 字节只读探针，记录 PC / 地址 / 值。
2. 为强制 guest 真正读一次 console 对象字面量，测试用 bootrom 把
   `0x400022F8` 改成：

   ```text
   ldr.w pc, [pc, #0]
   .word 0x40001EDC
   ```

   直接执行一次 `putc`，然后返回原调用者。
3. 真实 reset 跑 10 s。

## 结果

```text
d850-readwatch: pc=0x40001ede hi addr=0x80001f28 value=0x4007c3d0
d850-readwatch: pc=0x40001eb6 hi addr=0x80001f28 value=0x4007c3d0
```

统计：

```text
2905 次读
lo (0x40001F28): 0
hi (0x80001F28): 2905
值: 0x4007C3D0
PC: 0x40001EDE (putc), 0x40001EB6 (getc)
```

## 结论

真实 reset 下：

```text
VA 0x40000000 -> PA 0x80000000
VA 0x40001F28 -> PA 0x80001F28
```

guest 读的是 **DRAM 副本**，不是 bootrom RAM 里的原字面量。

因此：

- 之前把 console 对象/stub 补在 `0x400F0100` / `0x400F0000` 不会被看到；
- `0x4007C3B8` 命令表、`0x4007C5D0` 服务槽如果被读，也应按
  `0x8007Cxxx` 处理；
- 后续对象/表/stub 要放到 `0x800Fxxxx` 或对应 DRAM 地址；
- `watch=on` 的 `0x4007C000` 页也应同时观察 `0x8007C000`。

## 测试用 patch（未入库）

- `runs/bootrom_putc.bin`：`0x22F8` 强制 putc；
- `runs/b1330_putc.bin`：b1330 窗源同位置 patch；
- `readwatch=on` 是机器侧真实新增，已入库。
