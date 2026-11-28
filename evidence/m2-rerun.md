# M2 复跑（2026-11-28，正确基址 `0x10020000`）

> 本次是**实跑证据**：在 WSL2（Ubuntu 22.04 base rootfs，无管理员、无 Microsoft
> Store）里从源码构建了 QEMU 11.1.0 + `nikon-d850` overlay，然后用它复跑
> real reset 与 assisted init。结果支持 [bootrom-base.md](bootrom-base.md) 的
> 基址更正，并**撤回** 0.1.7/0.1.8 的 "EXPEED 自定义 cp1 必须建模" 结论。

## 1. 构建环境（可复现）

| 项 | 值 |
| --- | --- |
| 宿主 | Windows 10 21H2 19044（精简版，无 Store、当前进程非管理员） |
| WSL | WSL 3.0.5.0，WSL2 默认版本；distro 用 `wsl --import` 导入 |
| rootfs | `ubuntu-base-22.04.5-base-amd64.tar.gz`（29.8 MB，cdimage.ubuntu.com） |
| 发行版 | Ubuntu 22.04.5 LTS，gcc 11.4，glib 2.72，ninja 1.10.1，Python 3.10.12 |
| QEMU | 11.1.0（GitHub tag `v11.1.0` tarball + overlay） |
| 目标 | `arm-softmmu`，`qemu-system-arm` 98 MB，`-M help` 有 `nikon-d850` |

构建要点（都是这次踩到的坑）：

1. `ubuntu-base` 没有 `ca-certificates`，apt 走 `https://` 会
   `Certificate verification failed`；先把 `/etc/apt/sources.list` 换成
   `http://mirrors.aliyun.com/ubuntu/`。
2. QEMU 11.1 的 `mkvenv` 在 Python 3.10 下需要 `tomli`（3.11+ 有 `tomllib`）：
   `apt install python3-tomli`，或把 `tomli` wheel 放进 `python/wheels/`。
3. 本 WSL 里 gitlab.com 的 TLS 会断（`gnutls_handshake() failed`），
   meson 拉 `keycodemapdb` 失败。改为预先用 GitHub 镜像填好
   `subprojects/{keycodemapdb,dtc,berkeley-testfloat-3,berkeley-softfloat-3}`
   （commit 按 `subprojects/*.wrap` 的 `revision`），并把
   `subprojects/packagefiles/*` 补进去。
4. configure：
   ```sh
   ./configure --target-list=arm-softmmu \
     --disable-docs --disable-tools --disable-guest-agent \
     --disable-slirp --disable-capstone --disable-werror \
     --disable-gtk --disable-sdl --disable-vnc
   ninja -C build qemu-system-arm
   ```
   2 核 TCG 构建约 1h45m（2131 个目标）。

## 2. 复跑命令

```sh
# bootrom 重建（段1+2+3，含 0x4007C3B8 命令表）
python3 tools/rebuild_bootrom.py "$FW/b1330_131.bin" \
  --out runs/bootrom_seg3.bin --size 0xE8474

# A. assisted init：正确基址 + 正确入口
python3 tools/run.py --payload "$FW/b1330_131.bin" --init \
  --bootrom runs/bootrom_seg3.bin --boot-tables \
  --timeout 5 --out runs/m2-init-base20000 --trace in_asm

# B. real reset：过 MIDR gate
python3 tools/run.py --payload "$FW/b1330_131.bin" \
  --cpu-extra midr=0x410FC0F4 --smp 2 \
  --bootrom runs/bootrom_seg3.bin \
  --timeout 30 --out runs/m2-realreset-seg3-30s --trace in_asm
```

## 3. 结果 A：assisted init `0x1037CE30`

```text
status=timeout  entry=0x1037CE30  exit=0  uart=0B  mmio_events=515
exceptions: undef=0 svc=0 prefetch_abort=0 data_abort=0 irq=0 fiq=0
```

- 执行到 `0x40028FF8`（stage-2 交班） ✓
- **执行到 `0x10235618`，没有 undef** ✓ —— 旧基址（`0x10000000`）下这里
  是 `44 fc 00 21`（cp1）并产生 4167 次递归 undef；正确基址下是 file
  `0x215618` 的 Thumb 函数入口（`mov.w r2,#0; push {lr}`）。
- 之后在 `0x40002644/0x4000264a` 循环按字节写 `0xC0112088…`（值全 0，
  是清 RAM/工作区，不是 console 输出），5 s 内未走出该循环。

**结论：`CHANGELOG` 0.1.7/0.1.8 的 "EXPEED 自定义 cp1 需要建模" 撤回**——
那次 undef 是 `payload-base=0x10000000` 的偏移产物。

## 4. 结果 B：real reset `0x1037CBA8`（30 s）

```text
status=timeout  entry=0x1037CBA8  exit=0  uart=0B  mmio_events=7
exceptions: data_abort=1, 其余 0
```

- 越过 MIDR gate：`0x1037CC0C` 之后继续执行，`[0x512D0000]` 等寄存器被写；
- 进入 `0x40028FF8` ✓（`IN: 0x40028ff8`，`OBJD-T: 0060a0e3b08f10ee`）；
- 最后停在 boot monitor 的输入循环：PC `0x40002302/0x4000231a/0x4000231c`，
  并经过 `0x40002104`、`0x40001EB2/ED6`；
- 唯一异常：`Taking exception 4 [Data Abort] ... DFAR=0xc`，随后从
  `0x10020010`（向量表）继续——与 0.2.9 记录的 "1 个 data abort `DFAR=0xC`"
  一致，且**不阻断**后续 shell 循环。

也就是说：**真实 reset → stage-2 → boot ROM → boot monitor 命令循环**这条链，
在正确基址下是通的。

## 5. 结果 C：命令表 / 服务槽

- 重建的 bootrom 里 `0x4007C3B8 = {0x117A01F0 "Help", 0x117A01EC "H",
  0x40001FD3}`，`+0xC` 处 name=0 结束；`0x4007C5D0 = 0`（运行时槽）。
- 本次两个 run 都**没有执行** shell 解析器 `0x40001F38`（没有 console 输入），
  所以命令表尚未被运行到；静态内容与段3 映射已确认。
- 直接 `--entry 0x40004400` 冷跳（C1）会在 `0x4090E4xx` 一带跑飞，说明
  0.3.1 的冷跳必须像当时那样**从被 patch 的 shell 循环进入**，不能裸跳；
  服务槽 `0x4007C5D0` 为 0 的结论不变。

## 6. 仍未做

- 让 shell 真正解析一条命令（需要 console 输入模型，或在入口预置 r0 →
  命令字符串）；
- `0x4007C5D0` 的注册者（init 之后哪条 `str` 写它）；
- 自然上电（mask ROM/PSRAM/PMIC 时序）。
