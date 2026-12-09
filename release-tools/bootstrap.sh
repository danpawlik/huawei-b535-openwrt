#!/system/bin/busybox sh
umask 077
export PATH=/bin:/system/bin:/system/sbin:/system/usr/bin:/system/usr/sbin:/app/bin:/sbin
bb=/system/bin/busybox
$bb grep -q ' /online yaffs2 rw,' /proc/mounts || exit 1
state=/online/ssh
$bb mkdir -p "$state" /dev/pts
$bb chmod 700 "$state"
$bb mount -t devpts devpts /dev/pts 2>/dev/null || true
key="$state/host_ed25519"
if [ ! -s "$key" ]; then
 /system/custom/dropbearkey -t ed25519 -f "$key.new" >/run/custom-key.log 2>&1 || exit 1
 $bb chmod 600 "$key.new"
 $bb mv -f "$key.new" "$key" || exit 1
fi
$bb touch "$state/authorized_keys"
$bb chmod 600 "$state/authorized_keys"
i=0
until $bb ifconfig br0 2>/dev/null | $bb grep -q 192.168.8.1; do
 i=$((i+1)); [ "$i" -lt 40 ] || exit 1; $bb sleep 3
done
# ---- launch our OpenWrt from the single image ----
# r3: one launch attempt per boot; never while the USB RAM installer owns the board (/owner).
# The image and its sha are copied into a dedicated tmpfs first, and that private copy is
# what gets verified and extracted (no swap between check and use). /online is noexec,
# so the verifier runs from /run.
IMG=/online/b535-launch.tar.gz
SHA=/online/b535-launch.sha
HT=/online/hash-files-arm
L=/run/launch
V=$L/.img
hf=/run/b535-hash-files
log=/run/b535-launch-verify.log
if [ -d /owner ]; then
 echo "owner maintenance session: launch skipped" >$log
elif ! $bb mkdir /run/b535-bootstrap.lock 2>/dev/null; then
 echo "launch already attempted this boot" >$log
elif [ -f "$IMG" ] && [ -f "$SHA" ] && [ -f "$HT" ]; then
 $bb umount $L 2>/dev/null || true
 $bb rm -rf $L
 $bb mkdir -p $L
 if ! $bb mount -t tmpfs -o size=16m,mode=0755,nodev,nosuid tmpfs $L; then
  echo "launch tmpfs failed: launch skipped" >$log
 elif $bb mkdir $V && $bb cp "$IMG" "$SHA" $V/ && $bb cp -f "$HT" "$hf" && $bb chmod 700 "$hf" \
   && "$hf" $V/b535-launch.sha $V >$log 2>&1 \
   && $bb tar xzf $V/b535-launch.tar.gz -C $L >/run/b535-launch-extract.log 2>&1; then
  $bb rm -rf $V
  [ -d /owner ] || $bb sh $L/start-clean.sh >/run/b535-clean-start.log 2>&1 &
 else
  echo "launch image check/extract failed: launch skipped" >>$log
  $bb umount $L 2>/dev/null || true
 fi
fi
# ---- rescue SSH :2222 (always, survives a failed/aborted launch) ----
while :; do
 /system/custom/dropbear -B -F -E -D "$state" -r "$key" -p 192.168.8.1:2222 -P /run/custom-ssh.pid >>/run/custom-ssh.log 2>&1
 $bb sleep 5
done
