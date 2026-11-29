# Building on WSL2 without admin rights or the Store (measured)

> Measured on 2026-11-28: a stripped-down Windows 10 21H2 (19044) with no
> Microsoft Store and **no administrator rights** for the current process still
> builds the `nikon-d850` overlay's `qemu-system-arm` from source. This page
> only records the steps that were verified, plus the traps; it is not a
> general WSL tutorial.
>
> Result: QEMU 11.1.0, `arm-softmmu`, a 98 MB `qemu-system-arm`, 2131 ninja
> targets, about 1 h 45 min on 2 cores. `-M help` lists both `nikon-d850` and
> `nikon-d850-mcore`.

## 1. Why not a distribution installer

WSL itself is enabled (`wsl --status` reports default version 2) but no
distribution is installed. Both usual routes are unavailable:

- Microsoft Store: not present on this machine;
- `wsl --install -d Ubuntu-22.04`: still uses the Store CDN and needs admin.

`wsl --import` with an official rootfs works as the current user:

```powershell
# ubuntu-base 22.04.5: 29.8 MB, from cdimage.ubuntu.com
curl.exe -L -o C:\Users\Ivan\wsl\ubuntu-base-22.04.5.tar.gz `
  https://cdimage.ubuntu.com/ubuntu-base/releases/22.04/release/ubuntu-base-22.04.5-base-amd64.tar.gz
wsl --import D850-Ubuntu C:\Users\Ivan\wsl\D850-Ubuntu `
  C:\Users\Ivan\wsl\ubuntu-base-22.04.5.tar.gz --version 2
wsl -d D850-Ubuntu -- bash -lc "cat /etc/os-release; uname -r; nproc"
```

`ubuntu-base` is a minimal rootfs (`apt`, `bash` and `coreutils` are there;
`ca-certificates` and `sudo` are not); the login identity is root.

## 2. Dependencies: watch apt's HTTPS

`ubuntu-base` has no system CA store, so `apt` over `https://` fails with
`Certificate verification failed ... Could not handshake`, followed by
`Unable to locate package ...`. Use an **http** mirror first:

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

`python3-tomli` is not optional: QEMU 11.1's `mkvenv` needs `tomli` on
Python 3.10 (`tomllib` only exists from 3.11). Without it configure stops at
`*** Ouch! *** found no usable tomli`.

## 3. Source and overlay

`download.qemu.org` is unreachable from this host; GitHub works:

```sh
curl -L -o /root/qemu.tar.gz \
  https://codeload.github.com/qemu/qemu/tar.gz/refs/tags/v11.1.0
cd /root && tar xzf qemu.tar.gz && cd qemu-11.1.0
python3 /path/to/D850-QEMU/qemu/prepare_source.py .
```

`prepare_source.py` copies `hw/arm/nikon-d850-lab.c/.h` and appends the
`meson.build` / `Kconfig` / `configs/devices/arm-softmmu/default.mak` lines;
re-running it is idempotent.

## 4. Pre-seed the subprojects

QEMU 11.1 pulls subprojects through meson `*.wrap` files (`keycodemapdb`,
`dtc`, `berkeley-testfloat-3`, `berkeley-softfloat-3`, ...). In this WSL,
`git clone https://gitlab.com/qemu-project/...` fails with
`gnutls_handshake() failed: The TLS connection was non-properly terminated`,
and meson stops:

```text
ERROR: Subproject keycodemapdb is buildable: NO
Git command failed: ['/usr/bin/git', 'fetch', '--depth', '1', 'origin', 'f5772a6...']
```

Use the GitHub mirrors at the revisions named in `subprojects/*.wrap`:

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
# apply what each wrap's patch_directory would do:
cp packagefiles/berkeley-testfloat-3/* berkeley-testfloat-3/
cp packagefiles/berkeley-softfloat-3/* berkeley-softfloat-3/
```

`keycodemapdb` is mandatory (`ui/` references it unconditionally); `dtc` can
come from `libfdt-dev`, but pre-seeding it is simpler.

## 5. Build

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

`--disable-tools` only drops `qemu-img` and friends; GTK/SDL/VNC off removes
the need for their development packages.

## 6. Re-run with the build

```sh
cd /mnt/c/path/to/D850-QEMU
python3 tools/run.py \
  --qemu /root/qemu-11.1.0/build/qemu-system-arm \
  --payload /path/to/b1330_131.bin \
  --cpu-extra midr=0x410FC0F4 --smp 2 \
  --bootrom runs/bootrom_seg3.bin --timeout 30 \
  --out runs/realreset --trace in_asm
```

The 2026-11-28 measurements are in
[evidence/m2-rerun.en.md](../evidence/m2-rerun.en.md): the assisted init runs
with 0 exceptions up to `0x10235618` (the old-base cp1 undef is gone), and the
real reset reaches the boot monitor at `0x40002302`.

## 7. Traps

| Symptom | Cause | Fix |
| --- | --- | --- |
| apt `Certificate verification failed` | `ubuntu-base` has no CA store | switch to an `http://` mirror |
| `found no usable tomli` | Python 3.10 has no `tomllib` | `apt install python3-tomli` |
| `gnutls_handshake() failed` while meson fetches a subproject | WSL-to-gitlab TLS fails here | pre-seed `subprojects/` from GitHub mirrors |
| `Subproject ... is buildable: NO` | same as above (directory holds only `.git`) | delete the half-made directory and re-seed |
| first `wsl -d ...` takes 1–2 minutes | WSL2 VM cold start | later calls in the same VM are seconds; keep long jobs in one session |

## 8. Scope

- This is a host-assisted build: it produces no flashable image and does not
  change the natural-power-on conclusions;
- only QEMU 11.1.0 + `arm-softmmu` was verified; other versions/targets are
  untested;
- ~1 h 45 min on 2 cores is a measurement, not a promise;
- network reachability (GitHub direct, mirrors) is environment-specific; this
  page records one reproducible path.
