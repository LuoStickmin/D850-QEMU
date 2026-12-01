# 双核 co-sim：共享文件 mailbox 已打通（2026-12-01）

## 结论

共享内存管道已经能在两个 QEMU 进程之间工作：

- A-core mailbox：`0x900F0000`
- M-core mailbox：`0x30000000`
- 后端同一个 host 文件：`/dev/shm/d850-mbox`（4 KiB，`RAM_SHARED`）

验证：

```text
A-core -device loader 写 0x11223344
  -> /dev/shm/d850-mbox = 44 33 22 11

M-core -device loader 写 0xAABBCCDD
  -> /dev/shm/d850-mbox = DD CC BB AA
```

说明两边的 guest 物理地址确实落在同一个 host 文件页上。

## 实现

A-core `nikon-d850` 新增：

```text
-machine ...,mbox=/dev/shm/d850-mbox
```

映射：

```c
memory_region_init_ram_from_file(&s->mbox, ..., 0x1000, 0,
                                 RAM_SHARED, s->mbox_path, 0, ...);
memory_region_add_subregion_overlap(sysmem, 0x900F0000, &s->mbox, 1);
```

M-core `nikon-d850-mcore` 同样新增 `mbox=`，映射到：

```text
0x30000000
```

M-core 镜像限制 1 MiB，所以测试用 `a1330_0131.bin` 截到 1,048,576 B。

## A-core 修正审计

按计划先检查了 A-core：

- stock 基线固定为：`payload-base=0x10020000`、无 `console=on`、无冷跳；
- 真实 reset 到 `0x40028FF8` stage-2，再停 monitor `0x40002302`；
- `0x400E8450` 物理别名 `0x800E8450` 正确；
- `console=on` 仍只是诊断夹具，不能当固件结论；
- 没有发现新的 A-core 代码错误会阻塞 co-sim。

## 还没做

- 两个 guest 还没有真正读写 mailbox（目前只用 `-device loader` 验证映射）；
- 没有定义/实现 guest 侧 ready/cmd/ack 协议；
- 没有单 QEMU 异构 A15+M4 machine scaffold。

## 下一步

1. 给 A/M 各加最小 guest 侧 mailbox 轮询代码或 MMIO 门铃；
2. 观察 M-core 写 ready 后 A-core 是否离开 monitor；
3. 再做单 QEMU 异构 machine。
