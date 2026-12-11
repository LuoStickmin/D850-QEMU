# 证据索引（2026-12-07）

所有会话均由 `tools/run.py` 生成；固件为本地提供的 `b1330_131.bin`
（D850 C:1.31，SHA-256 `97E1DA12…204003`），仓库不附带固件。

英文页：`*.en.md` 是同一页的英文版（[English index](README.en.md)）。
本次新增/更正的页在表格最前面。

| 文件 | 内容 | 关键结果 |
|---|---|---|
| [heap-fixture.md](heap-fixture.md) | **heap fixture 与 allocator 推进（2026-12-12）** | 8 个安全节点让 `alloc(0x2FF0)` 返回 `0x400EF000`，服务表 `0x4B0` 可通过；第二次 `0x1FF0` 在 CPU0 的 `0x40018A2A/0x400190xx` 遍历中失败；fresh-node/replay 两种 fixture 均无效 |
| [wfe-doorbell.md](wfe-doorbell.md) | **WFE / rendezvous / doorbell 纠正（2026-12-07）** | D850 三处 WFE：`0x1037CC84` 轮询 bootpeer `0x800E845C/60`，`0x1037D088/70C` 轮询 `0x513404EC` 服务位；`0x512D0000` doorbell 在 `0x1037CC40` 被写 0；三者分开 |
| [heap-alloc.md](heap-alloc.md) / [.en](heap-alloc.en.md) | **分配器链路与空闲块格式（2026-12-06）** | heap 初始化正常、页池 ~17000 页，但 boot 从不把块挂进 bin；实测节点格式 `[node-8]=end, [node]=self, [node+4]=sentinel, [node+8]/[node+0xC]=self+8`，注入后 alloc 返回 `0x400EB000` 且 boot 继续申请下一块 |
| [svc-4.md](svc-4.md) / [.en](svc-4.en.md) | **两次 `svc #4` 的来源与分派（2026-12-04）** | 两次都来自 `0x400288C4 svc #4`；`[0x407033BC]=0x4007BE48`，`table[4]=0x4002915C`；handler 按 MPIDR 选每核栈、按 `(r1&0x7fffffff)>>16` 查表——是跨核服务调用；之后回到 monitor 循环 `0x4000239E` |
| [d850-0xc.md](d850-0xc.md) / [.en](d850-0xc.en.md) | **`DFAR=0xC` 寄存器级定位（2026-12-04）** | gdb 停在 data abort 向量：`0x400009B8 str r3,[r0,#0xC]`，r0=`[0x400E8464]`=0；把该槽恒定 alias 到 `[0x4007C3D0]` 后 `DFAR=0xC` 消失，stock 到 stage-2 + 2 次 `svc #4`；当前阻塞转到 [heap-alloc.md](heap-alloc.md) |
| [console-attempt.md](console-attempt.md) / [.en](console-attempt.en.md) | **console 打通尝试（2026-11-29，未完成）** | 对象/桩/寄存器已装好并自检通过，但客机不读改过的字面量、桩不执行；怀疑客机跑 DRAM 副本（VA→PA ≠ 恒等） |
| [readwatch-alias.md](readwatch-alias.md) | **读探针判定 DRAM 别名（2026-11-29）** | 强制一次 putc 后 2905 次读全部命中 `0x80001F28`，0 次 `0x40001F28`；证实 VA `0x40000000` → PA `0x80000000` |
| [console-dram.md](console-dram.md) | **DRAM console + shell 打通（2026-11-29）** | 对象/stub/slots 放 `0x800Fxxxx`，五个字面量/设备别名 MMIO；stock b1330 输出 `!ERROR! init_kernel` + `TM> Help` → `Help(H)` → `TM>` |
| [console-side-effects.md](console-side-effects.md) | **console 夹具副作用（2026-11-30）** | 无 console 基线不进 `init_kernel`；加 `console=on`（即使空输入）才进 `0x40004D78/0x40017576` 并报错——错误很可能是假设备对象导致 |
| [entry-path-matrix.md](entry-path-matrix.md) | **冷跳候选入口矩阵（2026-11-30）** | init_kernel/FirstLoad 裸跳跑飞或落异常向量；stage-2 回 monitor；没有裸跳能到 T-Kernel |
| [d850-watch.md](d850-watch.md) / [.en](d850-watch.en.md) | **控制块写探针（2026-11-29）** | real reset 30 s 内 `0x4007C000..0x4007CFFF` **零写**：命令表、console 对象、服务槽都是静态数据；注册代码在 `0x400009A4` 但没执行（**零写结论受 VA→PA 问题影响，见 console-attempt**） |
| [bootrom-base.md](bootrom-base.md) / [.en](bootrom-base.en.md) | **基址更正（2026-11-28）** | payload 基址是 `0x10020000`；本文其余页里的 `0x1035xxxx` 代码地址 +`0x20000`；字面量常量不变 |
| [m2-rerun.md](m2-rerun.md) / [.en](m2-rerun.en.md) | **2026-11-28 实跑复跑**（本机构建 QEMU 11.1.0） | 正确基址下 assisted init 0 异常并跑到 `0x10235618`（cp1 undef 消失）；real reset 进 boot monitor `0x40002302` |
| [d850-reset.md](d850-reset.md) | 从 reset 字 `0x1037CBA8` 起跑 | 0 异常、0 MMIO；PC 弹回 0 并滑到 halt（**旧基址 `0x10000000` 的结果，见 [bootrom-base.md](bootrom-base.md)**） |
| [d850-init-no-fixture.md](d850-init-no-fixture.md) | 辅助入口 `0x1035CE30`（正确基址 `0x1037CE30`），无页表夹具 | MMU 打开后 prefetch abort；表遍历读 `0x40000000`/`0x40001000` size=8 |
| [d850-init-lpae.md](d850-init-lpae.md) | 同一入口 + `--e5-tables` | **0 异常**；init 跑完并 `bx ip` 到 `0x40028FF8` |
| [d850-cpu-a9.md](d850-cpu-a9.md) | `-cpu cortex-a9` 对照 | `mcrr`（TTBR1）undefined；证明走 LPAE |
| [lcd-testcard.md](lcd-testcard.md) | 主机写入 320×240 ARGB 测试卡 + LCD dump | 管线通；**不是固件画面** |
| [bootrom-alt-stage2.md](bootrom-alt-stage2.md) | ALT 重建 + `--bootrom --boot-tables` | 进入 `0x40028FF8` 真代码，但入口/r2 不对 → data abort；**偏移高了 0x20000，已被下一行修正** |
| [bootrom-correct-stage2.md](bootrom-correct-stage2.md) | 修正到 Fenestra live delta 的映射 | `0x40028FF8` 是 ARM 入口，stage-2 写 `0xC0111450/...`；**旧文里 "`0x400034B8` undef" 已撤回：那是 `payload-base=0x10000000` 造成的偏移，见 [bootrom-base.md](bootrom-base.md)** |
| [real-reset-progress.md](real-reset-progress.md) | 真实 reset + MIDR/boot RAM/display stub | 过 MIDR，执行到显示/时钟块；停在 `0x800E845C` peer 握手 |
| [mmio-coverage.md](mmio-coverage.md) | 未建模 MMIO 统计 | stage-2 34 个、真实 reset 42 个、并集 76 个唯一地址 |
| [full-firmware-scope.md](full-firmware-scope.md) | 全固件 TOC/模块扫描 | a1330/wma/tpj/b1330 均无 `0x90001046` 直接初始化；更像 boot ROM |
| [m1-mmu.md](m1-mmu.md) | M1：TTBR/0x800E8450 别名 | 真实 reset 过 `0x1037CD3C`，进入 `0x40028FF8` stage-2 |
| [m2-tkernel.md](m2-tkernel.md) | M2：T-Kernel 入口初步（2026-11-28 修订） | T-Kernel 在 `0x40000000` 窗内；停在 `0x400022F8` 命令循环；静态 shell 只有 `Help`；服务槽 `0x4007C5D0` 为 0 |
| [working-loader.md](working-loader.md) | D850 working loader 短分析 | 补丁在 **wma**（不是 a1330）；`WLM1P`/`CORE.WLM`；日志插桩点 |
| [a1330-extract.md](a1330-extract.md) | **a1330 提取与 M-core 硬件初始化（2026-12-01）** | 模块范围 `0xB0..0x1000B2`；reset `0xC20D`；`0xC2CE` 写 `0x04200F40`；无 T-Kernel 字符串 |
| [dual-core-hypothesis.md](dual-core-hypothesis.md) / [.en](dual-core-hypothesis.en.md) | **双核同时运行猜想（2026-12-01，未验证）** | A/M 可能互相等待；UART 更像日志，握手更可能是共享内存/门铃；先双进程 co-sim，再单 QEMU A15+M4 |
| [dual-core-cosim.md](dual-core-cosim.md) | **双进程共享内存 mailbox（2026-12-01）** | A `0x900F0000` / M `0x30000000` 映射同一 host 文件；双向 loader 写入可见；guest 协议/单机异构未做 |
| [z9-method.md](z9-method.md) / [.en](z9-method.en.md) | **新方向：Z9 式 first-failure（2026-12-02）** | 原始 entry、首未知 MMIO 停止、peer/断点；A-core 停在 0x1037EB18 等 timer；下一步 TTBR/VA→PA |
| [assisted-gui.md](assisted-gui.md) | assisted 冷调用 GUI 路线 | APPMENU 是状态 handler；LCD init `0x1033A3F4` 可调用；无 framebuffer |

`lpae-table.bin` 是 `--e5-tables` 写入的 8 KiB 夹具（两张 4 项 LPAE level-1 表），
由 `tools/run.py`/机器模型生成，用于让缺失的 boot ROM 页表不再阻断翻译；
它不包含任何 Nikon 代码。
