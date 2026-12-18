# 分配器链路与空闲块格式（2026-12-06）

> 承接 `D850_P0_分配链结论.md`。本文记录：heap 初始化、分配器内部、**已验证的空闲块节点格式**，
> 以及一次成功的"注入空闲块 → alloc 返回块 → boot 继续"实验。
>
> ⚠️ **2026-12-14 更正**：本文 §5 末尾的“下一次 0x1FF0 请求”后来被证明
> **上下文未确认**；allocator head 读现场 r7 是 `0xD3`，不是 `0x1FF0`。
> 详见 [heap-fixture.md](heap-fixture.md) §7.11。本文保留为历史取证记录。

## 1. 触发链（回顾）

```text
0x400040FA  bl 0x4001402C        ; 设备/镜像 open
0x400140FE/0x40004100: cmp r0,#0 ; ≤0 → 打印 + 0x4002C814（monitor）
0x400141A6  bl 0x40017EB0        ; alloc(0x2FF0)
0x400141AA  ldr r4,=0xFFDF0000
0x400141B0  beq  0x400143D2      ; alloc==0 → open 返回 0xFFDF0000
```

## 2. heap 初始化（已确认正常）

- `0x40004328`：从描述符复制 start/end → `0x4007C564/568`
  （实测 start=0x400E96CC、end=0x42400000）
- `0x40017ECC` 的池检查：`end > start` → **通过**
- `0x40017EF4-40017F16`：把池改造成 **2 KB 页池**
  - `pages = (end - align2k(start)) / 0x800`（约 17000 页）
  - 描述符 `0x400E9FF4`：`[+0]=pages [+4]=pages [+0xC]=页区起点`
  - `0x40017F16` 把 bump 游标置为 end（**设计行为**）
- heap 描述符在 `0x400EA050`，bin 链表头在 `0x400EA060`（small）与 `0x400EA064`（large）
- `0x40018F86`（heap init）把 bin 头初始化为**自指空链表**（`0x40018FC6` 写 `[0x400EA064]=0x400EA060`）

> 结论：**空间充足，但 boot 从未把页池的块按格式挂进 bin** → alloc 空链表 → 返回 0。

## 3. 分配器内部（`0x400189F4`）

```text
入口: r0 = size, r1 = 0x400EA050（heap 描述符）
r6 = 0x4007C630（函数向量 0x400097A0/A4/AC/B0）
r8 = 0x42400000

40018A24  cmp.w r5, r2, lsr #2   ; 小/大对象分类
40018A2A  ldr   r3, [r0, #4]     ; large bin 头
40018A2E  cmp   r3, r1           ; == sentinel → 空 → 返回 0
40018A32  ldr   r0, [r3, #-8]    ; 块结束地址
40018A36  subs  r0, r0, r3       ; 块大小
40018A38  cmp   r0, r5
40018A3A  bhi   0x40018A40       ; 大 → 下一个
40018A3C  bhs   0x40018A64       ; 相等 → 取用
40018A40  ldr   r3, [r3, #4]     ; next（large 链走 +4）
```

取块（`0x40018A64`）：

```text
40018A68  ldr  ip,[r3,#8]        ; tree next
40018A6C  add  r0,r3,#8
40018A70  cmp  ip,r0
40018A72  beq  0x40018AB6        ; 自指 → 无 tree 下一个
40018A74  ldr  r1,[r3,#0xC]      ; tree prev
40018A76  str  ip,[r1]           ; 维护 tree 链
...
40018AB6  ldr  r1,[r3]           ; bin next
40018ABA  cmp  r1,r0
40018ABC  beq  0x40018AC8        ; 自指 → 无 bin 下一个
...
40018AC8  sub.w r0,r3,#8
40018AD0  bl   0x40019046        ; 切分
```

## 4. 空闲块节点格式（**实测验证**）

```text
[node-8]   块结束地址（end）
[node+0]   bin next   （自指 = 无下一个）
[node+4]   bin prev / sentinel（0x400EA060）
[node+8]   tree next  （自指 = node+8）
[node+0xC] tree prev
```

## 5. 成功实验（gdb 注入）

在 `0x400141A6` 前注入（节点 `0x400EB000`，位于已映射 heap 区）：

```text
[0x400EA064] = 0x400EB000
[0x400EB000] = 0x400EB000
[0x400EB004] = 0x400EA060
[0x400EB008] = 0x400EB008
[0x400EB00C] = 0x400EB008
[0x400EAFF8] = 0x400EC000        ; end = node + 0x1000
```

结果：

```text
ALLOC RETURN: r0 = 0x400EB000    ✓ 成功
随后又命中 0x400141A6（r0 = 0x1FF0）→ boot 继续申请下一块
```

⇒ **格式正确**，且分配成功后 boot 会继续走 `0x4001402C` 之后的逻辑。

## 6. 下一步

1. **把注入变成机器模型里的一次性夹具**（例如把 `0x400EA064` 做成读触发 MMIO：
   首次读返回节点并写好节点字段），跑 150 s 看是否命中 `0x40004102`；
2. 或顺着这个格式找"页池 → bin"的真实函数，补上缺失的调用；
3. 注意：节点必须放在**已映射**的 heap 区（`0x400F0000` 处 gdb 写入不生效，说明那里未映射；
   `0x400EB000` 可用）。
