# 无管理员 / 无 Store 的 WSL2 构建（实测记录）

> 2026-11-28 在本机实测：精简版 Windows 10 21H2（19044）、无 Microsoft Store、
> 当前进程**不是**管理员，也能从源码构建 `nikon-d850` overlay 的
> `qemu-system-arm`。本文只记录已验证的步骤和踩到的坑；不是通用 WSL 教程。
>
> 结果：QEMU 11.1.0、`arm-softmmu`、98 MB `qemu-system-arm`、2131 个 ninja
> 目标、2 核约 1 小时 45 分。`-M help` 同时列出 `nikon-d850` 和
> `nikon-d850-mcore`。

## 1. 为什么不用发行版安装器

WSL 功能已启用（`wsl --status` 显示默认版本 2），但没有装发行版。两条路都不用：

- Microsoft Store：本机没有商店；
- `wsl --install -d Ubuntu-22.04`：仍走商店 CDN，且要管理员。

用 `wsl --import` 导入一个官方 rootfs 即可，全程当前用户权限：

```powershell
# ubuntu-base 22.04.5：29.8 MB，cdimage.ubuntu.com
curl.exe -L -o C:\Users\Ivan\wsl\ubuntu-base-22.04.5.tar.gz `
  https://cdimage.ubuntu.com/ubuntu-base/releases/22.04/release/ubuntu-base-22.04.5-base-amd64.tar.gz
wsl --import D850-Ubuntu C:\Users\Ivan\wsl\D850-Ubuntu `
  C:\Users\Ivan\wsl\ubuntu-base-22.04.5.tar.gz --version 2
wsl -d D850-Ubuntu -- bash -lc "cat /etc/os-release; uname -r; nproc"
```

`ubuntu-base` 是精简 rootfs（`apt`、`bash`、`coreutils` 都在，没有
`ca-certificates`、没有 `sudo`）；登录身份是 root。

## 2. 依赖：注意 apt 的 HTTPS

`ubuntu-base` 没有系统 CA，`apt` 走 `https://` 会直接
`Certificate verification failed ... Could not handshake`，随后
`Unable to locate package ...`。先用 **http** 镜像：

```sh
cat > /etc/apt/sources.list <<'EOF'
deb http://mirrors.aliyun.com/ubuntu/ jammy main restricted universe multiverse
deb http://mirrors.aliyun.com/ubuntu/ jammy-updates main restricted universe multiverse
deb http://mirrors.aliyun.com/ubuntu/ jammy-backports main restricted universe multiverse
deb http://mirrors.aliyun.com/ubuntu/ jammy-security main restricted universe multiverse
EOF
apt-get update
apt-get install -y --no-install-recommends \
  ca-certificates curl git build-essential ninja-build pkg-config \
  libglib2.0-dev libpixman-1-dev zlib1g-dev libfdt-dev \
  python3 python3-venv python3-pip python3-tomli xz-utils file
```

`python3-tomli` 不是可选项：QEMU 11.1 的 `mkvenv` 在 Python 3.10 下需要
`tomli`（3.11 起才有标准库 `tomllib`），缺了会在 configure 阶段
`*** Ouch! *** found no usable tomli` 直接退出。

## 3. 源码与 overlay

官方 `download.qemu.org` 在本机不可达，GitHub 可用：

```sh
curl -L -o /root/qemu.tar.gz \
  https://codeload.github.com/qemu/qemu/tar.gz/refs/tags/v11.1.0
cd /root && tar xzf qemu.tar.gz && cd qemu-11.1.0
python3 /path/to/D850-QEMU/qemu/prepare_source.py .
```

`prepare_source.py` 会复制 `hw/arm/nikon-d850-lab.c/.h`、追加 `meson.build`/
`Kconfig`/`configs/devices/arm-softmmu/default.mak`，重复执行幂等。

## 4. subprojects：先手工填好

QEMU 11.1 用 meson 的 `*.wrap` 拉子项目（`keycodemapdb`、`dtc`、
`berkeley-testfloat-3`、`berkeley-softfloat-3` …）。本机 WSL 里
`git clone https://gitlab.com/qemu-project/...` 会
`gnutls_handshake() failed: The TLS connection was non-properly terminated`，
meson 随即失败：

```text
ERROR: Subproject keycodemapdb is buildable: NO
Git command failed: ['/usr/bin/git', 'fetch', '--depth', '1', 'origin', 'f5772a6...']
```

改用 GitHub 镜像、按 `subprojects/*.wrap` 里的 `revision` 预先解包：

```sh
cd /root/qemu-11.1.0/subprojects
fetch() {  # name repo rev
  rm -rf "$1"; mkdir -p "$1"
  curl -L --retry 5 -o "/tmp/$1.tar.gz" \
    "https://codeload.github.com/qemu/$2/tar.gz/$3"
  tar xzf "/tmp/$1.tar.gz" -C "$1" --strip-components=1
}
fetch keycodemapdb          keycodemapdb          f5772a62ec52591ff6870b7e8ef32482371f22c6
fetch dtc                   dtc                   b6910bec11614980a21e46fbccc35934b671bd81
fetch berkeley-testfloat-3  berkeley-testfloat-3  e7af9751d9f9fd3b47911f51a5cfd08af256a9ab
fetch berkeley-softfloat-3  berkeley-softfloat-3  b64af41c3276f97f0e181920400ee056b9c88037
# wrap 里的 patch_directory 要手工生效：
cp packagefiles/berkeley-testfloat-3/* berkeley-testfloat-3/
cp packagefiles/berkeley-softfloat-3/* berkeley-softfloat-3/
```

`keycodemapdb` 必须有（`ui/` 无条件引用它）；`dtc` 在装了 `libfdt-dev` 时
可以用系统库，但预填一份更省事。

## 5. 构建

```sh
./configure --target-list=arm-softmmu \
  --disable-docs --disable-tools --disable-guest-agent \
  --disable-slirp --disable-capstone --disable-werror \
  --disable-gtk --disable-sdl --disable-vnc
ninja -C build qemu-system-arm
build/qemu-system-arm -M help | grep nikon
```

```text
QEMU emulator version 11.1.0
nikon-d850           Nikon D850 validation prototype (EXPEED 5 / E5, boot-ROM experiments)
nikon-d850-mcore     Nikon D850 M-core (Firmware A / a1330) validation prototype
```

`--disable-tools` 只关 `qemu-img` 等工具，不影响 `qemu-system-arm`；关掉
GTK/SDL/VNC 后就不需要对应的开发包。

## 6. 用构建产物复跑

```sh
cd /mnt/c/path/to/D850-QEMU
python3 tools/run.py \
  --qemu /root/qemu-11.1.0/build/qemu-system-arm \
  --payload /path/to/b1330_131.bin \
  --cpu-extra midr=0x410FC0F4 --smp 2 \
  --bootrom runs/bootrom_seg3.bin --timeout 30 \
  --out runs/realreset --trace in_asm
```

2026-11-28 的实测结果见 [evidence/m2-rerun.md](../evidence/m2-rerun.md)：
assisted init 0 异常并跑到 `0x10235618`（旧基址下的 cp1 undef 消失），
真实 reset 进 boot monitor `0x40002302`。

## 7. 坑清单

| 现象 | 原因 | 处理 |
| --- | --- | --- |
| apt `Certificate verification failed` | `ubuntu-base` 无 CA | 换 `http://` 镜像 |
| `found no usable tomli` | Python 3.10 无 `tomllib` | `apt install python3-tomli` |
| meson 拉 subproject 时 `gnutls_handshake() failed` | 本机 WSL 到 gitlab 的 TLS 断 | 用 GitHub 镜像预填 `subprojects/` |
| `Subproject ... is buildable: NO` | 同上（目录只有 `.git`） | 删掉半成品目录后重填 |
| 首次 `wsl -d ...` 很慢（~1–2 分钟） | WSL2 VM 冷启动 | 之后同一 VM 内是秒级；长任务放一个会话里跑 |

## 8. 边界

- 这是**主机侧辅助**构建，不产生可刷写镜像，也不改变自然上电结论；
- 只验证了 QEMU 11.1.0 + `arm-softmmu`；其它版本/目标未测；
- 2 核构建约 1h45m，是实测值；核数不同差别很大；
- 网络路径（GitHub 直连、镜像可达性）因环境而异，本文只记录本机可复现的一条。
