# console 夹具的副作用：`init_kernel` 很可能是假失败

日期：2026-11-30

## 结论

`!ERROR! init_kernel` **不是 stock 启动的必然行为**，而是 `console=on`
伪造设备对象后把 boot 代码带进了另一条 init 路径。

## A. 无 console 基线

`bootrom_seg3` + stock b1330，**不加 `console=on`**：

```text
PC 命中 0x40002302 （boot monitor 输入循环）
0x40004400 / 0x40004D78 / 0x40017576 都没有命中
UART 无输出
1 个 data abort (DFAR=0xC)
```

也就是说，stock 路径停在 monitor，不会主动跑到 `init_kernel`。

## B. 加 console=on，输入为空

`console=on` + 空 input：

```text
命中 0x40004D78 / 0x40017576
UART 打印 !ERROR! init_kernel
```

即使没有输入 `Help`，只要 console 对象存在，就会进入 init 路径。

## 触发点

console 夹具伪造了：

```text
[0x4007C3D0] = console object
[0x400E8464] = alias of [0x4007C3D0]
```

boot 代码看到设备对象存在，才进入：

```text
0x400009xx  console/device registration
0x400175xx  device init
0x40004D78  init service
0x40004400  init_kernel
```

所以当前 `!ERROR! init_kernel` 的来源是**假设备对象不完整**，
不能据此判断真实固件 init_kernel 失败。

## 回退建议

1. 先回退 `console=on` 的伪造对象/别名；
2. 回到 M2 基线（只到 boot monitor `0x40002302`）；
3. 用**真实设备对象/服务表**或真实 monitor 命令再触发 init；
4. 在夹具去掉之前，不要把 `!ERROR! init_kernel` 当结论。

## 当前判断

- shell 能工作，是因为我们伪造了 console；
- `init_kernel` 失败，很可能也是同一个伪造对象导致的；
- 继续“补服务”之前应先回退，确认 stock 路径。
