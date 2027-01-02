#!/bin/bash
# Real rows as GitHub runs them: Ubuntu 24.04 with GCC 13 and LLVM 18, in a folder of its own inside any WSL distribution. Nothing is installed there, and no root is needed:
#     wsl -d Ubuntu-22.04 -- bash headers/ubuntu24_in_wsl.sh ARCHIVE PLACE --only llvm --compiler "Linux GCC"
# ARCHIVE: that Ubuntu, packed. If it is not there, it is made from Ubuntu's own base and packages (.github/workflows/real.yml has the same). PLACE: a folder on a disk of Linux.
# The rest goes to real.py.
set -eu -o pipefail
archive=$(realpath -m "$1") place=$(realpath -m "$2") here=$(cd "$(dirname "$0")/.." && pwd)
shift 2
base=https://cdimage.ubuntu.com/ubuntu-base/releases/24.04/release/ubuntu-base-24.04.5-base-amd64.tar.gz
sum=e77b6f10c2590cef872b33ee9f635a0e3fd1f57fb074c0e52b5c7f56147a0c86
packages="g++ cmake ninja-build python3 gdb ca-certificates llvm-18-dev libclang-18-dev clang-18 libc++-18-dev libc++abi-18-dev libzstd-dev zlib1g-dev libvulkan1 mesa-vulkan-drivers
    libfreetype-dev libfontconfig-dev fonts-dejavu-core libx11-dev libxext-dev libxinerama-dev libxrandr-dev libxcursor-dev libxcomposite-dev libxrender-dev libxi-dev"
root=$place/root
inside() { # a command in there, and its words
    unshare -rmpf bash -c 'mount --rbind /dev "$0/dev" && mount -t proc proc "$0/proc" && cat /etc/resolv.conf > "$0/etc/resolv.conf" && exec chroot "$0" /usr/bin/env -i HOME=/root PATH=/usr/lib/llvm-18/bin:/usr/sbin:/usr/bin:/sbin:/bin LC_ALL=C.UTF-8 bash -c "$@"' "$root" "$@"
}
if [ ! -e "$place/ready" ]; then
    mkdir -p "$root"
    if [ -e "$archive" ]; then
        tar -xf "$archive" -C "$root"
    else
        curl -sSfLo "$place/base.tar.gz" "$base"
        echo "$sum  $place/base.tar.gz" | sha256sum -c
        tar -xzf "$place/base.tar.gz" -C "$root" --exclude='dev/*'
        rm -f "$root/etc/resolv.conf"
        inside 'apt-get -o APT::Sandbox::User=root update -qq && apt-get -o APT::Sandbox::User=root install -y -qq --no-install-recommends --download-only $0' "$packages"
        # Unpacked, not installed: who installs changes owners, which only root can.
        for package in "$root"/var/cache/apt/archives/*.deb; do dpkg-deb --fsys-tarfile "$package" | tar -x --keep-directory-symlink --no-same-owner -C "$root"; done
        inside 'ldconfig; cat /usr/share/ca-certificates/mozilla/*.crt > /etc/ssl/certs/ca-certificates.crt; rm -f /var/cache/apt/archives/*.deb; rm -rf /var/lib/apt/lists/*'
        mkdir -p "$(dirname "$archive")"
        tar -cf - -C "$root" --exclude='./dev/*' --exclude='./proc/*' . | xz -1 -T2 > "$archive.part"
        mv "$archive.part" "$archive"
    fi
    touch "$place/ready"
fi
mkdir -p "$root/work/rows"
tar -C "$here" --exclude=./out --exclude='./build*' --exclude=./.git -cf - . | tar -xf - -C "$root/work/rows"
inside 'cd /work/rows && cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DLINKRULE_HEADERS=ON -DCMAKE_PREFIX_PATH=/usr/lib/llvm-18 &&
    cmake --build build -j 2 --target linkrule-bind linkrule-bind-check linkrule-client linkrule-vm linkrule-open-model && exec python3 headers/real.py --jobs 2 "$@"' real "$@"
