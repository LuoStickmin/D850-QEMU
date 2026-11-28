#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
rebuild_40000000.py  (v4) — 从 b1330 重建 0x40000000 boot ROM 窗 → QEMU bootrom .bin

v4 修正（2026-11-28，对着 b1330 真实字节逐条核对；相对 v3 的实质改动）：
  1. **段表布局默认改为 "sdl"**。b1330 在 file 0x35F7A0 起的每条记录是
     `{srcVA, dstVA, len}`（12 字节）。v3 默认 "dl"（把 w0 当 dst），扫描时只能
     命中 `记录+4`，于是把**下一条记录的 src** 当成这条的 src：
         dst=0x40000000  读到 src=0x117DD380（错，应为 0x117AE290）
         dst=0x4002F100  读到 src=0x117DD368（错，应为 0x117DD380）
     "记录非 12 字节对齐"不是原因——记录是对齐的，是字段顺序读反了。
  2. 段3 的 srcVA 就是 **0x1182A0C8**（file 0x180A0C8），不是 v3 注释/文档里
     猜的 0x1180A0C8。基址 0x10020000 已经包含了那 0x20000 的修正，
     **不要再减第二次**。
  3. 段3 `0x4007C2C8 + 0x6C1AC = 0x400E8474`，超出 512 KiB 窗；默认 --size 仍
     是 0x80000（命令表 0x4007C3B8 落在窗内，够用），但会明确告警被裁掉多少。
     要完整段3 用 `--size 0xE8474`。
  4. 输出改成 ASCII 标记（[OK]/[WARN]/[FAIL]），v3 的 ✅/⚠ 在 GBK 控制台会
     UnicodeEncodeError 直接崩掉。
  5. 新增内建自检（--no-check 可关）：
       0x40028FF8 = 00 60 A0 E3        （交班入口，ARM）
       [0x400291B8] = 0x4000094D       （stage-2 `bx ip` 的目标，bit0=1 → Thumb）
       0x4007C3B8 非 0 且能解出 Help/H （shell 命令表；全 0 = 段3 没装进来）

映射（已核对，src-base = 0x10020000）：
    file 0x178E290 -> 0x40000000  len 0x002F0D8   (srcVA 0x117AE290)
    file 0x17BD380 -> 0x4002F100  len 0x0012BA8   (srcVA 0x117DD380)
    file 0x180A0C8 -> 0x4007C2C8  len 0x006C1AC   (srcVA 0x1182A0C8)
    file 0x180A0C0 -> 0x4007BE40  len 0x0000008   (srcVA 0x1182A0C0)

用法：
    python rebuild_40000000.py "b1330_131.bin" --out bootrom_win.bin
    python rebuild_40000000.py "b1330_131.bin" --size 0xE8474 --out bootrom_full.bin
    python rebuild_40000000.py "b1330_131.bin" \\
        --seg 0x40000000:0x117AE290:0x2F0D8 \\
        --seg 0x4002F100:0x117DD380:0x12BA8 \\
        --seg 0x4007C2C8:0x1182A0C8:0x6C1AC
    python rebuild_40000000.py "b1330_131.bin" --dump-table 0x4007C3B8
    python rebuild_40000000.py "b1330_131.bin" --find-refs 0x400034B8
"""
import sys, os, struct, argparse

WIN = 0x40000000
ENTRY = 0x40028FF8
SHELL_TABLE = 0x4007C3B8


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("firmware")
    ap.add_argument("--out", default="bootrom_win.bin")
    ap.add_argument("--size", type=lambda x: int(x, 0), default=0x80000)
    ap.add_argument("--src-base", type=lambda x: int(x, 0), default=0x10020000,
                    help="b1330 的 VA 基址（默认 0x10020000；file = VA - base）")
    ap.add_argument("--seg", action="append", default=[],
                    help="显式段 dst:srcVA:len（可多次，hex 可带 0x）")
    ap.add_argument("--table-start", type=lambda x: int(x, 0), default=0x35F700)
    ap.add_argument("--table-end", type=lambda x: int(x, 0), default=0x35F900)
    ap.add_argument("--layout", default="sdl", choices=["sdl", "dl", "dsl"],
                    help="段表字段顺序；b1330 实际是 sdl = {src,dst,len}")
    ap.add_argument("--dump-table", type=lambda x: int(x, 0), default=0)
    ap.add_argument("--find-refs", type=lambda x: int(x, 0), default=0)
    ap.add_argument("--no-check", action="store_true", help="跳过内建自检")
    a = ap.parse_args()

    p = a.firmware.strip().strip('"').strip("'")
    if not os.path.exists(p):
        p = os.path.abspath(p)
    if not os.path.exists(p):
        print("[FAIL] 找不到: %s" % a.firmware)
        sys.exit(2)
    data = open(p, "rb").read()
    n = len(data)
    print("文件 %s size=%d(0x%X)  src-base=0x%X  窗=0x%X"
          % (os.path.basename(p), n, n, a.src_base, a.size))

    # ---- 取段集合 ----
    segs = []   # (dst, srcVA, len)
    if a.seg:
        for s in a.seg:
            parts = s.replace("0x", "").replace("0X", "").split(":")
            if len(parts) != 3:
                print("[FAIL] --seg 格式应为 dst:srcVA:len ，收到 %r" % s)
                sys.exit(2)
            dst, srcva, ln = (int(x, 16) for x in parts)
            segs.append((dst, srcva, ln))
        print("\n[段] 使用 --seg 显式 %d 段：" % len(segs))
    else:
        def to_dst_src_len(w):
            # b1330: w = (src, dst, len)
            if a.layout == "sdl":
                return w[1], w[0], w[2]
            if a.layout == "dl":          # v3 的旧读法（dst, len, src）
                return w[0], w[2], w[1]
            return w[0], w[2], w[1]       # dsl（dst, src, len）
        raw = []
        off = a.table_start
        while off + 12 <= min(a.table_end + 12, n):
            dst, srcva, ln = to_dst_src_len(struct.unpack_from("<3I", data, off))
            if (WIN <= dst < WIN + 0x1000000) and (0 < ln < 0x4000000) \
               and (a.src_base <= srcva < a.src_base + n):
                raw.append((dst, srcva, ln))
            off += 4
        seen = set()
        for dst, srcva, ln in raw:
            if dst in seen:
                continue
            seen.add(dst)
            segs.append((dst, srcva, ln))
        segs.sort()
        print("\n[段] 段表扫描 %d 条（layout=%s, src-base=0x%X）："
              % (len(segs), a.layout, a.src_base))
        if not segs:
            print("[WARN] 一条都没扫到：先试 --layout sdl，或直接用 --seg 给。")

    for dst, srcva, ln in segs:
        f = srcva - a.src_base
        note = ""
        if not (0 <= f and f + ln <= n):
            note += "  [WARN] 源越界(裁尾)"
        if dst - WIN + ln > a.size:
            note += "  [WARN] 超出 --size，尾部会被裁"
        print("  dst=0x%08X srcVA=0x%08X file=0x%X len=0x%X%s"
              % (dst, srcva, f, ln, note))

    # ---- 重建 ----
    win = bytearray(b"\x00" * a.size)
    for dst, srcva, ln in segs:
        d = dst - WIN
        if d < 0 or d >= a.size:
            continue
        f = srcva - a.src_base
        if f < 0 or f >= n:
            continue
        take = min(ln, n - f, a.size - d)
        if take > 0:
            win[d:d + take] = data[f:f + take]
    # v4.1: relative --out is resolved against the current directory, not the
    # firmware directory (v3/v4.0 wrote into e.g. nov7/patch_repos/runs/).
    outbin = a.out if os.path.isabs(a.out) else os.path.join(os.getcwd(), a.out)
    with open(outbin, "wb") as fh:
        fh.write(win)
    print("\n已写出 %s (%d B, 非零 %d)"
          % (outbin, len(win), sum(1 for x in win if x)))

    # ---- 工具函数 ----
    def hexat(va, k):
        o = va - WIN
        if 0 <= o and o + k <= len(win):
            return " ".join("%02X" % x for x in win[o:o + k])
        return "<窗外>"

    def w32(va):
        o = va - WIN
        return struct.unpack_from("<I", win, o)[0] if 0 <= o + 4 <= len(win) else None

    def cstr(va, limit=32):
        """payload VA 的 C 字符串（按 src-base 取文件）"""
        fo = va - a.src_base
        if not (0 <= fo < n):
            return None
        end = data.find(b"\x00", fo, fo + limit)
        return data[fo:end if end >= 0 else fo + limit]

    # ---- 内建自检 ----
    if not a.no_check:
        print("\n[自检]")
        e = hexat(ENTRY, 4)
        if e == "00 60 A0 E3":
            print("  [OK]   0x40028FF8 = %s (mov r6,#0，干净 ARM 入口)" % e)
        else:
            print("  [FAIL] 0x40028FF8 = %s（期望 00 60 A0 E3）-> 检查 --seg/--src-base"
                  % e)
        ip = w32(0x400291B8)
        if ip is None:
            print("  [WARN] 0x400291B8 不在窗内，跳过 stage-2 指针检查")
        elif ip == 0x4000094D:
            print("  [OK]   [0x400291B8] = 0x4000094D（bit0=1，Thumb -> 0x4000094C）")
        else:
            print("  [WARN] [0x400291B8] = 0x%08X（预期 0x4000094D）" % ip)
        slot = w32(SHELL_TABLE)
        if slot is None:
            print("  [WARN] 0x4007C3B8 在窗外（--size 太小？）")
        elif slot == 0:
            print("  [WARN] 0x4007C3B8 = 0：段3 没装进来"
                  "（加 --seg 0x4007C2C8:0x1182A0C8:0x6C1AC）")
        else:
            nm, al, hd = struct.unpack_from("<3I", win, SHELL_TABLE - WIN)
            s1 = cstr(nm) or b"?"
            s2 = cstr(al) or b"?"
            print("  [OK]   命令表[0] name=%r alias=%r handler=0x%08X"
                  % (s1, s2, hd))

    # ---- 关键地址 ----
    print("\n[关键地址]")
    for va, nm in [(0x40000000, "窗起点"), (0x40001000, "TTBR0"),
                   (0x400022F8, "boot monitor 输入循环"), (0x40004400, "T-Kernel init"),
                   (0x400044E3, "!ERROR! init_kernel"), (0x40028868, "服务调用点"),
                   (0x40028FF8, "交班/入口"), (0x4007C3B8, "shell 命令表"),
                   (0x4007C5D0, "服务表槽(运行时填)"), (0x400034B8, "Thumb veneer")]:
        print("  0x%08X %-18s %s" % (va, nm, hexat(va, 12)))

    # ---- 解命令表 ----
    if a.dump_table:
        print("\n[命令表 @0x%08X]" % a.dump_table)
        o = a.dump_table - WIN
        for i in range(32):
            e = o + i * 12
            if e < 0 or e + 12 > len(win):
                break
            nm, al, hd = struct.unpack_from("<3I", win, e)
            if nm == 0:
                print("  [%2d] name=0 -> 表在此结束" % i)
                break

            def txt(ptr):
                s = cstr(ptr)
                if s and all(32 <= c < 127 for c in s):
                    return repr(s)
                return "0x%08X" % ptr

            print("  [%2d] name=%-28s alias=%-12s handler=0x%08X"
                  % (i, txt(nm), txt(al), hd))

    # ---- find refs ----
    if a.find_refs:
        tgt = struct.pack("<I", a.find_refs & 0xFFFFFFFF)
        wb = bytes(win)
        hits, i = [], 0
        while True:
            j = wb.find(tgt, i)
            if j < 0:
                break
            hits.append(j)
            i = j + 1
            if len(hits) > 40:
                break
        print("\n[引用 0x%08X] 窗内命中 %d 处：" % (a.find_refs, len(hits)))
        for h in hits[:40]:
            print("  窗内0x%08X (VA 0x%08X)" % (h, h + WIN))
        if not hits:
            print("  说明：该地址是 `bl`/`bx` 的 PC 相对目标或由代码算出，"
                  "不是字面量；`--find-refs` 找不到不代表调用不存在。")


if __name__ == "__main__":
    main()
