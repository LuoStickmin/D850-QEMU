# D850 working loader（短分析）

## 模块范围（2026-12-01 更正）

`D850_0131.dec` 的模块范围：

```text
0xB0      a1330  [0xB0, 0x1000B2)
0x1000B2  wma    [0x1000B2, 0x1D79DD)
0x1D79DD  tpj    [0x1D79DD, 0x1E59DF)
0x1E59DF  b1330  [0x1E59DF, EOF)
```

所以 `full 0x545A1F` 落在 **b1330**，不是 wma，也不是 a1330。
a1330（M-core）的 reset 在提取镜像 `0xD4`（big-endian `0xC20D`），本补丁不在 a1330。

> 2026-12-19 更正：本文旧版曾把 `0x545A1F` 归到 wma；用实际 `FENESTRA_SIGNED_v3.dec`
> 与 stock `D850_0131.dec` 逐字节比较后，所有内容差异都在 **b1330**。

## 指纹

- 文件：`D850_0131_FLASHED_WORKING_LOADER.bin`
- 大小：27,660,549 B
- SHA-256：`b24aad103fa2f075af8b18a2a3be5af8a25406eb170e585accbab68631d08c42`
- 与 `D850_0131_FENESTRA_SIGNED_v3.bin` **完全相同**
- 对应明文 `D850_0131_FENESTRA_SIGNED_v3.dec`
  - SHA-256：`07dcfcfa281ef00bed172e722280c4671debc0e18d263a3773717cfac23b7e06`

## 与 stock 的差异（2026-12-19 实测）

解密命令：

```sh
python clean-tools/decrypt_dslr2.py \
  --key clean-tools/key_all.json \
  --firmware D850_0131_FLASHED_WORKING_LOADER.bin \
  --out D850_0131_FENESTRA_SIGNED_v3.dec --force
```

输出 `v3.dec` 的 SHA-256 为
`07dcfcfa281ef00bed172e722280c4671debc0e18d263a3773717cfac23b7e06`，与上方记录一致。

`v3.dec` 对 stock `D850_0131.dec`：**20 段 / 221 B** 差异：

| full offset | 模块 | 差异 |
|---:|---|---|
| `0x0..0x14` | 容器头 | 20 B packaging-B header digest |
| `0x2689BB` | **b1330** | 4 B |
| `0x545A1F` 起 | **b1330** | 注入 loader（含 `WLM1P` 字符串） |
| `0x546E07` / `0x546E0F` | **b1330** | 两个表项字节 `0x85 -> 0x05` |
| `0x1A610F3` | **b1330** 尾部 | 2 B |

模块范围核对：

```text
a1330 [0x000000B0, 0x001000B2)
wma   [0x001000B2, 0x001D79DD)
tpj   [0x001D79DD, 0x001E59DF)
b1330 [0x001E59DF, EOF)
```

`0x545A1F` 在 b1330 内，模块内相对偏移：

```text
0x545A1F - 0x1E59DF = 0x360040
```

结论：**Fenestra loader 补丁在 b1330（A-core 主模块），不在 wma，也不在 a1330/tpj。**
a1330、wma、tpj 没有内容差异。

## Loader 关键代码（b1330，Thumb）

入口 full offset `0x545A1F`（b1330 模块范围 `0x1E59DF..EOF`）：

```text
0x545A25  ldr r0,=0xE0103800
0x545A27  ldr r1,[r0]
0x545A29  cmp r1,#1
0x545A2B  beq 0x545AA9        ; once 标志已置位则跳过
0x545A2D  ldr r0,=0x00103800 ; 读缓冲
0x545A31  movs r2,#0x20
0x545A33  ldr r3,=0xEF0000D8
0x545A35  blx r3             ; 服务调用 A
0x545A43  ldr r1,=0x00103800
0x545A45  ldr r2,=0x5700000F
0x545A4B  blx 0x1910232B     ; 服务调用 B
0x545A53  blx 0x1D10232B     ; 服务调用 C
0x545A5B  cmp r5,#0x40       ; 读回长度 >= 64
0x545A61  ldr r1,[0x00103800]
0x545A65  cmp r1,#0x5700000F ; 头 magic
0x545A69  ldr r1,[0x00103828]
0x545A6D  cmp r1,#0x50314D4C ; "LM1P"（WLM1P 的一部分）
0x545A71  ldr r2,[0x00103830]
0x545A73  cmp r2,#0x40       ; 大小 >= 0x40
0x545A77  cmp r2,r5           ; 大小 < 读回长度
```

字符串：

```text
0x545AC3  WLM1P
0x545ADF  B:\FENESTRA\CORE.WLM
```

## 日志插桩建议

**在 b1330 侧插桩；`0x545A1F` 在 b1330 模块内，不在 wma/a1330。**

建议断点/记录：

| full offset | 记录 |
|---|---|
| `0x545A1F` | 入口 r0-r4、SP；是否已加载 |
| `0x545A25/27` | `[0xE0103800]` 的 once 值 |
| `0x545A35` | 服务 A 的目标、r0/r1/r2、返回 r0 |
| `0x545A4B` | 服务 B 的目标、r1/r2、返回 r0 |
| `0x545A53` | 服务 C 的返回 |
| `0x545A5B` | 读回长度 `[sp]` |
| `0x545A61/69/71` | `0x103800`、`0x103828`、`0x103830` 三个头字段 |
| `0x545ADF` | 路径字符串 |
| `0x546E07/0F` | 被改表项 |

判断“已加载”的最小证据：

1. `[0xE0103800] == 1`（或从 0 变 1）；
2. `0x00103800` 读缓冲里出现 `0x5700000F`；
3. `0x00103828 == 0x50314D4C`；
4. `0x00103830` 是合理的大小（>=0x40 且小于读回长度）；
5. 之后 A-core 共享标志（HANDOFF 的 `0x103800DC`）变化。

## CORE.WLM（2026-12-19）

提供的 `CORE.WLM`：

```text
size 2780 B
SHA-256 dd359a52c47005bf4df36f46d15fabb90d591422904ae4bd3c9789a0cf8994de
```

开头为 `WLM1`，名称 `Fenestra Core Menu`，包含字符串
`Fenestra Core v2`、`B:\FENESTRA\BOOT.LOG`、`FENESTRA CORE OK`。

注意：loader 代码在 `[0x103828]` 比较的是 `0x50314D4C`（`LM1P`，`WLM1P` 的一部分）；
这份原始 `CORE.WLM` 中没有 `WLM1P` 字样，头是 `WLM1`。因此实际 file-service 读回
缓冲区是否带封装/偏移，以及这份 WLM 是否与 v3 loader 直接配套，仍需要看真实
服务调用时的缓冲区，不能仅凭文件名认定兼容。

## 未确定

- b1330 的运行时基址到 full offset 的精确换算；
- 三个 `blx` 目标（`0xEF0000D8`、`0x1910232B`、`0x1D10232B`）是服务 ID、SVC 还是函数指针；
- `0xE0103800` 是共享寄存器还是内存别名；
- CORE.WLM 被复制/跳转到的最终地址。
