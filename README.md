# D850-QEMU

> [English](README.en.md)

> M-core (Firmware A / a1330) track: [English](docs/mcore.en.md) | [涓枃](docs/mcore.md)

Nikon D850锛圗XPEED 5 / E5锛夊浐浠剁爺绌剁敤鐨?QEMU 楠岃瘉鍘熷瀷锛氫竴涓?`nikon-d850`
鏉跨骇 overlay銆佷竴涓繍琛?鍙栬瘉宸ュ叿锛屼互鍙婁粠 `b1330_131.bin` 鐪熷疄瀛楄妭寰楀嚭鐨勫惎鍔ㄩ摼缁撹銆?
> 鏈粨搴?*涓嶅寘鍚畬鏁?Nikon 鍥轰欢銆佸瘑閽ユ垨鏀瑰悗闀滃儚**锛涙枃妗ｅ彧寮曠敤璇存槑鎵€闇€鐨勭煭鎸囦护瀛?鍦板潃銆傚浐浠剁敱浣犳湰鍦版彁渚涳紝宸ュ叿鍙銆?>
> 璁稿彲锛?*GPL-2.0-or-later**锛堜唬鐮佷笌鏂囨。锛壜?闈炲畼鏂归」鐩?路 涓?Nikon 鏃犲叧鑱?路
> 浣跨敤鍓嶈闃呰 [娉曞緥澹版槑](LEGAL.md)銆?
## 鏍稿績鐩爣锛堝厛璇伙級

**鐩爣**锛氭妸宸茶В瀵嗙殑 D850 涓婚暅鍍忔寜鎺ㄦ柇鍩哄潃瑁呰繘 QEMU锛屽洖绛斿洓涓湁椤哄簭鐨勯棶棰橈細

1. **D0** reset 瀛?`0x1037CBA8` 鑳戒笉鑳借捣璺戯紵瀹冮渶瑕?boot ROM 鎻愪緵浠€涔堬紵
2. **D1** 闀滃儚鍐?init锛坄0x1037CE30`锛夊仛浜嗕粈涔堬紝MMU 鎵撳紑鍚庣己浠€涔堬紵
3. **D2** 琛ヤ笂缂哄け鐨勯〉琛ㄥ悗锛宨nit 鑳戒笉鑳借窇瀹屽苟浜ゆ帴锛?4. **D3** 浜ゆ帴鍒?`0x40028FF8` 涔嬪悗锛岃繕缂哄摢娈典唬鐮侊紵

**杈圭晫**锛?
- 涓嶆ā鎷?CMOS/ISP/瀛樺偍/UI锛屼笉鍋氭暣鏈?emulation锛?- 涓嶆彁渚涚鍚嶃€侀噸鎵撳寘鎴栧崌绾у鍣ㄥ鐞嗭紱
- 涓嶆槸鑷劧涓婄數鍚姩锛氬叆鍙ｃ€佹爤銆侀〉琛ㄥす鍏烽兘鏄富鏈轰晶杈呭姪锛岀粨璁烘寜鈥滆緟鍔╁惎鍔ㄢ€濇爣娉ㄣ€?
## 褰撳墠鐘舵€侊紙2026-11-30锛?
| 椤圭洰 | 鐘舵€?|
| --- | --- |
| 鏈哄櫒 `nikon-d850` | 鉁?宸插啓骞跺湪 QEMU 11.1.0 涓婄紪璇戙€佸疄璺?|
| 闀滃儚瑁呭叆 | 鉁?`b1330_131.bin`锛?5,671,414 B锛夛紱payload 鍩哄潃 **`0x10020000`**锛團enestra 鍩哄潃锛宖ile 0 = VA `0x10020000`锛夛紝瑙?[evidence/bootrom-base.md](evidence/bootrom-base.md) |
| reset 瀛?`0x1037CBA8` | 鉁?鐪?reset handler锛歠ile `0x35CBA8` = `ldr pc` 鈫?`msr cpsr` 鈫?鍏?cache锛涚湡瀹?reset 宸茶秺杩?MIDR gate 杩涘叆 `0x40028FF8` stage-2 鍜?boot ROM |
| M1锛歁MU/bootarg | 鉁?瀹夊叏 `TTBR0=0x10389000`锛涜櫄鎷?`0x400E8450` 鈫?鐗╃悊 `0x800E8450`锛屽凡鍔?bootarg 鍒悕 |
| M2锛歍-Kernel | 鈿狅笍 T-Kernel 宸插湪 `0x40000000` 绐楀唴瀹氫綅锛屼絾 **stock 璺緞娌℃湁鐪熸杩涘叆 init**锛涘喎璺?init_kernel/FirstLoad 鍏ㄩ儴澶辫触锛圼evidence/entry-path-matrix.md](evidence/entry-path-matrix.md)锛?|
| 鐪熷疄 reset 瀹炶窇 | 鉁?2026-11-30 鍩虹嚎锛歁IDR gate锛坄midr=0x000FC0F4`锛夆啋 `0x40028FF8` 鈫?boot monitor `0x40002302`锛? undef銆? 涓?non-fatal data abort锛坄DFAR=0xC`锛?|
| boot monitor / shell | 鈿狅笍 鍛戒护琛?`0x4007C3B8` 鍙湁 `Help/H/0x40001FD3`锛涙病鏈?`boot`/`load`/`init` 鍛戒护 |
| console=on 澶瑰叿 | 鈿狅笍 鍙緭鍑?`TM> Help`锛屼絾瀹冧吉閫犺澶囧璞★紝浼氭敼鍙樺惎鍔ㄨ矾寰勶紱`!ERROR! init_kernel` 寰堝彲鑳芥槸澶瑰叿鍓綔鐢紙[evidence/console-side-effects.md](evidence/console-side-effects.md)锛?|
| 鏈缓妯?MMIO | 鉁?褰撳墠 stock 璺緞鍙墿 6 涓細`0x51000020`銆乣0x51200010/14/18`銆乣0x512D0000`銆乣0x5E0014EC` |
| CPU 鍋囪 | 鉁?LPAE锛坄mcrr` 鍐?TTBR锛夛紱鐪熷疄 reset 闇€ `midr=0x000FC0F4` 鎵嶈繃 MIDR gate |
| M-core `nikon-d850-mcore`锛坅1330锛?| 鉁?璺戣繃 reset/鏃堕挓/鍛戒护鍧楋紝鍋滃湪 idle `0xC05E`锛涙棤寮傚父锛屾湭鎵惧埌 console TX |
| 鏄剧ず浠ｇ爜锛堥潤鎬侊級 | 鉁?`b1330` 鍐呮湁 `PLL_LCD`/`TFT`/`EGL`/`DMP`/`HDMI`/鑿滃崟瀛楃涓?|
| GUI / LCD | 鉂?鍥轰欢浠嶆湭鍐?framebuffer锛決EMU 鍙湁 host-side PPM dump锛堟祴璇曞崱瑙?[docs/display.md](docs/display.md)锛?|
| assisted GUI 鍐疯皟鐢?| 鈿狅笍 APPMENU 鏄彍鍗曠姸鎬?handler锛汱CD init `0x1033A3F4` 鍙皟鐢紱浠嶆棤 framebuffer |
| 鐪熸満楠岃瘉 | 鉂?鏈師鍨嬩笉浜х敓鍙埛鍐欓暅鍍忥紝涔熸病鏈夊疄鏈鸿褰?|

涓€鍙ヨ瘽锛?*M1 宸插畬鎴愶紱T-Kernel 浣嶇疆宸茬‘璁わ紝浣?stock 璺緞鍙埌 boot monitor锛?娌℃湁鎵惧埌鐪熷疄鐨?boot/load 鍛戒护鎴栬澶?鏈嶅姟琛紝M2 灏氭湭鎵撻€氾紱M3 GUI 鏈紑濮嬨€?*

> 鈿狅笍 **鍩哄潃鏇存锛?026-11-28锛?*锛歱ayload 鍩哄潃鏄?`0x10020000`锛屼笉鏄?`0x10000000`銆?> 鏈枃閲屽甫 `0x1035xxxx`/`0x1038xxxx` 鐨?*浠ｇ爜鍦板潃**鏄棫鏍囨敞锛屼竴寰?+`0x20000`锛?> 闀滃儚閲岀殑**瀛楅潰閲忓父閲?*锛圱TBR/椤佃〃/VBAR/TTBCR锛変笉鍙樸€傝瑙?> [evidence/bootrom-base.md](evidence/bootrom-base.md)銆?
缁嗚妭锛歔docs/status.md](docs/status.md)銆乕docs/boot-chain.md](docs/boot-chain.md)銆?[docs/bootrom.md](docs/bootrom.md)锛涜繍琛岃瘉鎹湪 [evidence/](evidence/README.md)銆?M1/M2 瑙?[evidence/m1-mmu.md](evidence/m1-mmu.md)銆乕evidence/m2-tkernel.md](evidence/m2-tkernel.md)锛?console 澶瑰叿鍓綔鐢ㄨ [evidence/console-side-effects.md](evidence/console-side-effects.md)锛?鍐疯烦鐭╅樀瑙?[evidence/entry-path-matrix.md](evidence/entry-path-matrix.md)銆?
## 蹇€熷紑濮?
### 鏋勫缓

闇€瑕?QEMU 11.1.0 婧愮爜鏍戝拰 C 宸ュ叿閾撅紙Linux / WSL锛夛細

```sh
cd /path/to/qemu-11.1.0
python3 /path/to/D850-QEMU/qemu/prepare_source.py .
ninja -C build qemu-system-arm
```

overlay 鍙鍔?`hw/arm/nikon-d850-lab.c` 鍜屾敞鍐岃锛屼笉鏀逛笂娓?QEMU 浠ｇ爜锛?閲嶅鎵ц `prepare_source.py` 鏄箓绛夌殑銆俀EMU 10.2.4 鏈?`CharBackend` 鏂囨湰閫傞厤锛?浣嗘湰浠撳簱鍙湪 11.1.0 涓婄紪璇戙€佸疄璺戣繃銆傝瑙?[docs/build.md](docs/build.md)銆?
### 杩愯

```sh
python3 tools/run.py \
  --qemu /path/to/qemu-11.1.0/build/qemu-system-arm \
  --payload /path/to/b1330_131.bin \
  --out runs/d850-reset --timeout 3
```

榛樿 profile锛歚payload-base=0x10020000`銆乣entry=0x1037CBA8`銆?`flash-size=0x2000000`銆丆PU `cortex-a15`锛堢湡瀹?reset 鍙﹀姞
`midr=0x000FC0F4`锛夈€?
涓変釜澶嶇幇瀹為獙锛?
```sh
# 1. reset 瀛楋細0 寮傚父銆? MMIO锛孭C 寮瑰洖 0 骞舵粦鍒?halt
python3 tools/run.py --payload "$FW/b1330_131.bin" --out runs/reset

# 2. 闀滃儚鍐?init锛氭棤椤佃〃澶瑰叿 -> prefetch abort 寰幆
python3 tools/run.py --payload "$FW/b1330_131.bin" --init --out runs/init

# 3. init + LPAE 椤佃〃澶瑰叿锛? 寮傚父锛屼氦鎺ュ埌 0x40028FF8
python3 tools/run.py --payload "$FW/b1330_131.bin" --init --e5-tables \
  --out runs/init-lpae
```

姣忔杩愯鐢熸垚 `runs/<鍚嶅瓧>/`锛歚command.json`銆乣qemu.log`銆乣uart.log`銆?`session.json`锛堝紓甯歌鏁般€丮MIO 姹囨€汇€乭alt 璁板綍锛夈€俙status=halt-unexpected`
鐜板湪琛ㄧず"璧拌繘浜嗘湭寤烘ā鐨勮繍琛屾椂渚濊禆"锛堜緥濡?`0x4007C5D0` 鏈嶅姟妲戒负 0銆佹垨鍋滃湪
`0x400022F8` 鐨勫懡浠ゅ惊鐜級锛岃€屼笉鏄互鍓嶉偅濂?sled 瑙ｉ噴銆?
## 鍏抽敭鍙戠幇锛堥兘鏉ヨ嚜鐪熷疄瀛楄妭锛?
### 1. reset 瀛?`0x1037CBA8` 鏄湡 entry锛屼笉鏄?sled

`b1330` 鐨勫悜閲忚〃鍦?**`0x10020000`**锛坒ile 0x0 = VA `0x10020000`锛夛紝
reset 鎸囬拡鏄?`0x1037CBA8`銆傛寜姝ｇ‘鍩哄潃瑙ｅ嚭鏉ユ槸 file `0x35CBA8`锛?
```text
1037cba8  ldr pc,[pc,#0x4f0]      ; [0x1037D0A0] = 0x1037CBB0
1037cbb0  msr cpsr_fsxc,#0xd3
1037cbb4  mov r0,#1
1037cbb8  mcr p15,0,r0,c9,c12,5   ; 鍏?cache/棰勬祴
...
```

浠ュ墠"`0x1037CBA8` 鏄?boot-service sled锛坄b` / `str r0,[r4]` / `pop`锛?鐨勭粨璁猴紝
鏄寜 `payload-base=0x10000000` 璇?file `0x37CBA8` 寰楀埌鐨勨€斺€旀暣浣撳亸浜?`0x20000`銆?`runs/real-reset-bootram.log`锛坄payload-base=0x10020000`銆乣midr=0x000FC0F4`锛?瀹炴祴璧伴€?`0x1037CBA8 鈫?0x1037CD3C 鈫?0x40028FF8 stage-2 鈫?boot monitor 0x40002302`锛?涓嶅啀寮瑰洖 0銆傛敞鎰忥細boot monitor 涔嬪悗娌℃湁鑷姩杩涘叆 T-Kernel锛沗console=on` 瑙﹀彂鐨?`init_kernel` 璺緞鏄吉閫犺澶囧璞″甫鍑烘潵鐨勶紙瑙?[evidence/console-side-effects.md](evidence/console-side-effects.md)锛夈€?鍩哄潃璇佹嵁瑙?[evidence/bootrom-base.md](evidence/bootrom-base.md)銆?
### 2. 闀滃儚鍐?init 浼氳嚜宸卞缓琛ㄣ€佸紑 MMU銆佽 VBAR

`0x1037CE30..0x1037D040` 鏄竴娈靛畬鏁寸殑 init 瀹夎鍣紙鏃ф枃妗ｆ爣鐨?`0x1035CE30`
鏄?`payload-base=0x10000000` 鐨勬爣娉紝浣?`0x20000`锛夛細

- 璇?`0x400E8450`锛屽啓 `0x400E8454 = 0x9000`銆乣0x400E8458 = 0x42400000`锛?- 璋冪敤 `0x1037D17C`/`0x1037D184`鈥斺€旈暅鍍忛噷杩欎袱涓嚱鏁伴兘鏄?`bx lr`锛屾槸
  **boot-ROM 鏈嶅姟鍗犱綅**锛?- 鍦?`0x1037D424` 涓€甯﹀啓 `TTBCR = 0xB1003104`锛圗AE=1锛夈€?  `TTBR1 = 0x40000000`銆乣TTBR0 = 0x40001000`锛?- 鍐?`SCTLR = 0x1005`锛圡=1锛夛紝鐒跺悗鍐?`VBAR = 0x10020000`锛堟寚鍥?file 0 鐨勫悜閲忚〃锛夛紱
- 鍐?`0x4007C2E0 = 0x10`銆乣0x4007C2E4 = 1`銆乣0x2E0014EC = 0x80000000`锛?- 鏈€鍚?`ldr ip,[pc,#0x108]` 鍙栧埌 `0x40028FF8`锛宍bx ip` 浜ょ彮銆?
### 3. 缂虹殑鏄?LPAE 椤佃〃锛屼笉鏄?init

`0x40000000`/`0x40001000` 娌℃湁椤佃〃鏃讹紝MMU 鎵撳紑鍚庣殑绗竴娆″彇鎸囧氨
translation fault锛歈EMU 鐨?LPAE 琛ㄩ亶鍘嗕互 **size=8** 璇昏繖涓や釜鍦板潃锛岄殢鍚?`IFSR=0x205/0x206`銆乣IFAR=0x1037D5D4`锛沗VBAR` 杩樻槸 0锛屽紓甯稿悜閲忓張钀藉湪 `0x0C`锛?浜庢槸閫掑綊 abort銆? 绉掑唴鍙湅鍒颁笂鍗冩 prefetch abort銆?
`--e5-tables` 鍦?`0x40000000` 鏄犲皠 256 KiB handler RAM锛屽苟鍐欏叆涓ゅ紶 4 椤?LPAE level-1 琛紙1 GiB block銆乮dentity锛夆€斺€斿垎鍒搴?TTBR1 鍜?TTBR0銆?缁撴灉 **0 寮傚父**锛宨nit 瀹屾暣璺戝畬骞朵氦鎺ュ埌 `0x40028FF8`銆傝繖鏄?*澶瑰叿**锛屼笉鏄湡鏈?boot ROM 鐨勯〉琛紱瀹冨彧璇佹槑鈥渋nit 鑷韩娌℃湁缂洪〉琛ㄩ€昏緫鈥濓紝骞舵妸缂哄彛绮剧‘鎺ㄥ埌
`0x40000000` 鍖恒€?
### 4. CPU 蹇呴』鏄?LPAE 鏍?
鍚屼竴鍏ュ彛鐢?`-cpu cortex-a9`锛歚0x1037D45C` 鐨?`mcrr p15,#1,r0,r1,c2`
锛?4 浣?TTBR1 鍐欙級鐩存帴 undefined锛孡R=`0x1037D460`銆傝繖鎺掗櫎浜?A9 鍋囪锛?涓?init 鐨?`TTBCR.EAE=1` 涓€鑷达紱榛樿 CPU 鍥犳鏄?`cortex-a15`锛圓7 鍚岀被锛夈€?鐪熷疄 reset 杩樿杩?`0x1037CC0C` 鐨?MIDR gate锛坴ariant=0銆乺evision=4锛夛紝
`-cpu cortex-a15,midr=0x000FC0F4` 瀹炴祴鍙繃銆?
## 鏈哄櫒妯″瀷锛堜竴鍙ヨ瘽鐗堬級

| 椤圭洰 | 鍙栧€?| 渚濇嵁 |
| --- | --- | --- |
| CPU | 1脳 Cortex-A15锛坄-cpu` 鍙崲 A7/A9锛?| init 浣跨敤 LPAE `mcrr`锛汚9 瀹炴祴 undefined |
| 涓婚暅鍍?| `b1330_131.bin` @ `0x10020000`锛宖lash 32 MiB | 鍚戦噺琛ㄥ湪 file 0x0 = VA `0x10020000`锛涜 [evidence/bootrom-base.md](evidence/bootrom-base.md) |
| 鍒濆 PC | `0x1037CBA8`锛坄--init` 鏀?`0x1037CE30`锛?| 鍚戦噺琛?reset 瀛?/ init 棣栧湴鍧€ |
| handler RAM | `0x40000000`锛屽彲鏄犲皠 256 KiB锛沗--e5-tables` 棰濆閾?LPAE 琛?| 寮傚父鍚戦噺 `0x4002xxxx`銆乮nit 鐨?TTBR1 鍩哄潃 |
| RAM锛堣緟鍔╂爤锛?| `0x90000000`锛?28 MiB | **缁ф壙 E4 鍋囪**锛屾病鏈?D850 璇佹嵁锛涘彧鐢ㄤ簬鏍?halt |
| 浣庡唴瀛?| `0x0..0xFFFF`锛宍0xFF0` halt 绐楀彛 | 杈呭姪鍚姩杩斿洖鍦板潃 |
| 璇婃柇 | 4 GiB catch-all锛沗strict=on` 绗竴鏉℃湭寤烘ā璁块棶鍚庡仠姝?| 鈥?|
| 宸茶娴?MMIO | `0x400E8450/54/58`銆乣0x4007C2E0/4`銆乣0x2E0014EC` | 鏈粨搴撹繍琛岃褰?|

鏈哄櫒**璇婃柇浼樺厛**锛氭湭寤烘ā璁块棶璁?`d850-probe:`锛圥C/鍦板潃/瀹藉害/鏂瑰悜锛夛紝
`strict=on` 鏃惰 `d850-strict:` 鍚庡仠姝€備笉浼氬厛濉竴鍫嗛浂鎶?boot 楠楄繃鍘汇€?
## M-core锛團irmware A / a1330锛夋梺璺?
`-M nikon-d850-mcore` 鏄嫭绔嬬殑 M-core 瀹為獙鏈哄櫒锛氳緭鍏?a1330锛團irmware A锛夛紝
鑳借窇杩?reset銆佹椂閽?鍛戒护鍧楀拰 UART 鍒濆鍖栵紝鏈€鍚庡仠鍦?idle/loop銆傚畠涓嶆敼鍙?涓婇潰 A-core 鐨?D0鈥揇3 缁撹锛汢E8 鍚戦噺琛?NVIC 鐨勫す鍏蜂笌瀹炴祴瑙?[docs/mcore.md](docs/mcore.md)锛堣嫳鏂囷細[docs/mcore.en.md](docs/mcore.en.md)锛夈€?
## 鐩綍

```text
.
鈹溾攢鈹€ qemu/
鈹?  鈹溾攢鈹€ nikon-d850-lab.c/.h     鏉跨骇妯″瀷锛坧ayload/寮傚父鍚戦噺/handler RAM/LPAE 澶瑰叿/璇婃柇锛?鈹?  鈹斺攢鈹€ prepare_source.py       鎶?overlay 瑁呰繘 QEMU 婧愮爜鏍戯紙骞傜瓑锛?鈹溾攢鈹€ tools/
鈹?  鈹斺攢鈹€ run.py                  鍚姩銆佸彇璇併€佸紓甯?MMIO 姹囨€?鈹溾攢鈹€ tests/                      涓绘満渚ф祴璇曪紙涓嶉渶瑕?QEMU 鏋勫缓锛?鈹溾攢鈹€ docs/
鈹?  鈹溾攢鈹€ status.md               褰撳墠鐘舵€併€佷笁娆″疄楠岀殑瀹屾暣鍛戒护涓庣粨鏋?鈹?  鈹溾攢鈹€ boot-chain.md           瀛楄妭绾у惎鍔ㄩ摼鍒嗘瀽锛堝悜閲忚〃/reset/init/浜ゆ帴锛?鈹?  鈹溾攢鈹€ bootrom.md              boot ROM 灏哄浼拌銆佹姄鍙栬寖鍥翠笌鈥滃彧鎷垮埌 ROM鈥濊兘璧板杩?鈹?  鈹溾攢鈹€ mcore.md                M-core锛團irmware A/a1330锛夋渶灏忔満鍣ㄤ笌瀹炴祴
鈹?  鈹溾攢鈹€ mcore.en.md             M-core prototype (English)
鈹?  鈹溾攢鈹€ display.md              GUI/LCD 鐜扮姸锛氭墽琛屽ぉ鑺辨澘銆侀潤鎬佹樉绀轰唬鐮併€佹祴璇曞崱
鈹?  鈹斺攢鈹€ build.md                鏋勫缓涓庤繍琛岃鏄?鈹溾攢鈹€ evidence/                   杩愯璇佹嵁锛圡arkdown + LPAE 澶瑰叿浜岃繘鍒讹級
鈹溾攢鈹€ README.md / README.en.md
鈹溾攢鈹€ CHANGELOG.md
鈹溾攢鈹€ LEGAL.md                    娉曞緥涓庡悎瑙勫０鏄庯紙涓嫳鍙岃锛?鈹溾攢鈹€ NOTICE.md                   鐗堟潈/璁稿彲/涓婃父/绗笁鏂?鈹溾攢鈹€ CONTRIBUTING.md / .en.md    璐＄尞瑙勫垯涓?DCO
鈹溾攢鈹€ SECURITY.md                 婕忔礊鎶ュ憡涓庡畨鍏ㄨ竟鐣?鈹溾攢鈹€ CODE_OF_CONDUCT.md          琛屼负鍑嗗垯
鈹斺攢鈹€ LICENSE                     GPL-2.0锛坥r later锛?```

## 涓?D750-QEMU 鐨勫叧绯?
鏈粨搴撴槸浠?[D750-QEMU](https://github.com/LuoStickmin/D750-QEMU) 鐨勯獙璇佹満鏂规硶涓?鎷嗗嚭鐨?D850 涓撶敤宸ヤ綔鍖恒€傛部鐢ㄤ簡瀹冪殑涓夋潯鍘熷垯锛?
- overlay 褰㈡€侊紙涓€涓澘绾?C 鏂囦欢 + 骞傜瓑娉ㄥ唽鑴氭湰锛夛紱
- 鐢ㄦ埛鑷甫鍥轰欢銆佷粨搴撲笉鍙戝竷鍥轰欢/瀵嗛挜锛?- 鏈缓妯¤闂繀椤荤暀 PC/鍦板潃璇佹嵁锛岃€屼笉鏄潤榛樿繑鍥為浂銆?
D850 涓撳睘閮ㄥ垎锛欵5 鐨?`0x10000000`/`0x40000000` 鐗堝浘銆丩PAE init 鍒嗘瀽銆?`--e5-tables` 澶瑰叿鍜?`0x40028FF8` 浜ゆ帴缁撹銆侱780/E6 鐨?`e6-prep` 绛夐€夐」浠嶄繚鐣欏湪
鍏变韩浠ｇ爜閲岋紝浣嗕笉鍦?D850 楠屾敹鑼冨洿鍐呫€?
## 杩橀渶瑕佷粈涔堬紙杈撳叆闇€姹傦級

鎸変紭鍏堢骇锛?
1. **D850 鏁寸墖 SPI flash dump**锛圕H341A/娴嬭瘯澶癸級鈥斺€旀渶鍙兘鍖呭惈 `0x40000000`
   鍖虹殑涓€绾?boot 鎴?handler 浠ｇ爜锛?2. **`0x40000000..0x40040000` 鐨?RAM dump**锛堜粠鐪熸満鎴栨湇鍔℃ā寮忚鍙栵級鈥斺€?   鐩存帴琛ヤ笂 `0x40028FF8` 鍜屼笁涓湇鍔″嚱鏁帮紱
3. **Nikon 鏈嶅姟/缁翠慨鍥轰欢閲岀殑 recovery/boot 闀滃儚**锛堝 Tornado NKN锛夛紱
4. **纭欢 UART 鍚姩鏃ュ織**鈥斺€旂‘璁?boot ROM 鎶婂摢浜涙鎷峰埌 `0x4002xxxx`锛?5. 鍏朵粬 E5 鏈哄瀷锛圖5锛夌殑鍚岀被 dump鈥斺€旂敤浜庡垽鏂?`0x400E8450/54/58` 鐨勮涔夈€?
灏哄涓庢姄鍙栬寖鍥翠及璁¤ [docs/bootrom.md](docs/bootrom.md)锛歚0x40000000` 绐楄嚦灏?~184 KiB锛堣鐩栧悜閲忥級锛屾寜娈佃〃杈圭晫鑷冲皯 ~263 KiB锛屽缓璁寜 **512 KiB**
锛坄0x40000000..0x4007FFFF`锛夋姄鍙栵紱鐗╃悊 mask ROM 鍙兘鏇村皬锛屼笖涓嶄竴瀹氭槸鍚屼竴涓笢瑗裤€?
宸茬粡鍏峰銆佹棤闇€鍐嶆彁渚涳細瑙ｅ瘑鍚庣殑 `b1330_131.bin`銆丒5 鐨勫悜閲?寮傚父琛ㄣ€?init 鍙嶆眹缂栦笌 QEMU 澶瑰叿銆乣0x40028FF8` 浜ゆ帴鐐广€?
> 涓婅堪鍥轰欢/dump 杈撳叆鍙敤浜庝綘鏈湴鐨勫垎鏋愩€?*涓嶈鎶婂浐浠躲€佸瘑閽ャ€乥oot ROM銆乫lash/RAM
> dump 鎴栨敼鍚庨暅鍍忛檮鍒颁粨搴撱€乮ssue 鎴?PR**锛涘闇€璁ㄨ锛岃鍙彁渚涗笉鍚唬鐮?鏁版嵁鐨勪簨瀹炴€?> 鎽樿锛堝湴鍧€銆佸亸绉汇€佸搱甯屻€佸紓甯歌褰曪級銆?
娌℃湁鏂拌緭鍏ユ椂浠嶅彲鍋氾細鎶?`0x400E8450/54/58` 寤烘垚瀵勫瓨鍣ㄦā鍨嬶紝瑙傚療 init 鍦?涓嶅悓杩斿洖鍊间笅鐨勫垎鏀紱鎴栧 `0x40028FF8` 鏀炬渶灏?`bx lr`/`b .` 妗╋紝璁板綍杩斿洖濂戠害銆?杩欎簺閮藉睘浜庡す鍏凤紝涓嶄細鍐掑厖 boot ROM銆?
## 璁稿彲銆佹硶寰嬩笌璐＄尞

- **浠ｇ爜涓庢枃妗?*锛欸PL-2.0-or-later锛圙NU GPL v2 鎴栦换浣曟洿鏅氱増鏈級銆傚畬鏁?GPLv2
  鏂囨湰瑙?[LICENSE](LICENSE)锛汼PDX 澶翠笌 [NOTICE.md](NOTICE.md) 缁欏嚭鈥滄垨鏇存櫄鐗堟湰鈥?  鐨勯€夋嫨鏉冦€?- **鐗堟潈**锛欳opyright (C) 2026 LuoStickmin and D850-QEMU contributors锛?  閮ㄥ垎鏂规硶涓庢澘绾т唬鐮佹簮鑷綔鑰呯殑 [D750-QEMU](https://github.com/LuoStickmin/D750-QEMU)
  锛圙PL-2.0-or-later锛夈€?- **涓嶅惈鍥轰欢/瀵嗛挜**锛氫粨搴撲笉鍖呭惈瀹屾暣 Nikon 鍥轰欢銆佽В瀵嗘ā鍧椼€並8/T1/T2/T3銆乥oot ROM銆?  flash/RAM dump銆佸彲鍒峰啓鏀瑰悗闀滃儚鎴?Nikon 瀛椾綋/鍥炬爣/UI 绱犳潗銆?- **闈炲畼鏂?*锛氫笌 Nikon Corporation 鏃犲叧鑱旓紝鏈幏鎺堟潈銆佽禐鍔╂垨鑳屼功锛涒€淣ikon鈥?  鈥淒850鈥濃€淓XPEED鈥濇槸鍚勮嚜鏉冨埄浜虹殑鍟嗘爣锛屼粎鐢ㄤ簬鎸囧悕鎬ц鏄庛€?- **涓嶆槸娉曞緥鎰忚**锛氶€嗗悜宸ョ▼銆佸弽瑙勯伩锛堝 DMCA 搂1201銆丒U 2009/24/EC锛夈€丒ULA銆?  鍑哄彛绠″埗涓庝繚淇棶棰樺洜鍙告硶杈栧尯鑰屽紓锛涗娇鐢ㄥ墠璇峰挩璇㈠緥甯堛€?- **鏃犳媴淇?*锛氭寜 GPL 鐨勨€淎S IS鈥濇潯娆炬彁渚涳紱涓嶅鐩告満鎹熷潖銆佸彉鐮栥€佹暟鎹涪澶便€佷繚淇?  澶辨晥鎴栨硶寰嬪悗鏋滆礋璐ｃ€俀EMU 涓嶆槸瀹夊叏杈圭晫锛岃鍦ㄩ殧绂荤幆澧冭繍琛屻€?
| 鏂囦欢 | 鍐呭 |
| --- | --- |
| [LICENSE](LICENSE) | GPLv2 鍏ㄦ枃 |
| [NOTICE.md](NOTICE.md) | 鐗堟潈銆佽鍙寖鍥淬€佷笂娓镐笌绗笁鏂?|
| [LEGAL.md](LEGAL.md) | 娉曞緥涓庡悎瑙勮鏄庯紙涓嫳鍙岃锛岄潪娉曞緥鎰忚锛?|
| [CONTRIBUTING.md](CONTRIBUTING.md) / [CONTRIBUTING.en.md](CONTRIBUTING.en.md) | 璐＄尞瑙勫垯銆丏CO銆佺姝㈠唴瀹?|
| [SECURITY.md](SECURITY.md) | 婕忔礊鎶ュ憡涓庡畨鍏ㄨ竟鐣?|
| [CODE_OF_CONDUCT.md](CODE_OF_CONDUCT.md) | 琛屼负鍑嗗垯 |

