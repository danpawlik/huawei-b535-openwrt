#!/bin/sh
# r3: root squashfs -> initramfs pin -> kernel; prints the new root sha, kernel build and notes
set -eu
W=/home/boomx/b535-lte-parser/release-r4-20261209
O=/home/boomx/b535-lte-parser/release-r4-20261209/kernel-out
T=/home/boomx/b535-lte-parser/build-4.14/B535-OpenWrt-sources/linux-4.14
rm -f $W/openwrt-root.squashfs
mksquashfs $W/root $W/openwrt-root.squashfs -comp xz -b 131072 -all-root -noappend -no-progress -quiet
R=$(sha256sum $W/openwrt-root.squashfs | cut -c1-64)
python3 $W/initramfs/mk-cpio.py $R $W/initramfs/combined-r3.cpio >/dev/null
grep -q "^CONFIG_INITRAMFS_SOURCE=\"$W/initramfs/combined-r3.cpio\"" $O/.config
make -C $T O=$O ARCH=arm CROSS_COMPILE=arm-none-eabi- -j6 zImage > $W/initramfs/build.log 2>&1
B=$(strings $O/vmlinux | grep -m1 'Linux version 4.14' | sed 's/.*#\([0-9]*\) .*/\1/')
arm-none-eabi-objcopy -O binary --only-section=.notes $O/vmlinux $W/initramfs/notes.bin
cp $O/arch/arm/boot/zImage $W/zImage-r3; cp $O/vmlinux $W/vmlinux-r3
echo "root=$R build=$B notes=$(sha256sum $W/initramfs/notes.bin | cut -c1-64) squashfs=$(stat -c %s $W/openwrt-root.squashfs)"
