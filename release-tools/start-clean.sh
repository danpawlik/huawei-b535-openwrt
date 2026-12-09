#!/system/bin/busybox sh
# B535 single-image launcher (own 4.14 kexec path only).
# bootstrap.sh verifies /online/b535-launch.tar.gz (sha via hash-files-arm) then
# extracts it to /run/launch and execs this script. All launch files + the kernel
# live in that one image; only mutable state (enabled/pending/chosen-zimage) and the
# :2222 host key stay on /online. Self-recovery preserved: writes "pending" before
# kexec; /etc/init.d/b535-own414-ack in the own OpenWrt clears it on success, else the
# next cold boot stays on stock. Integrity: the image is verified as a whole by
# bootstrap before anything here runs, so no per-file hash checks remain.
set -u
bb=/system/bin/busybox
export PATH=/bin:/system/bin:/system/sbin:/system/usr/bin:/system/usr/sbin:/app/bin:/sbin

L=/run/launch                       # extracted image root
A=/online/b535-own414-autostart     # persistent mutable state (flags)
base=$L/chainload                   # kexec helpers + .ko
cand=$L/kernel                      # zImage + dtb
component=$L/nft-components          # ecall-client-arm
LOG=/run/b535-fastboot.log
SETTLE=${B535_GATE_SETTLE:-4}

: > "$LOG" 2>/dev/null || true
log(){ echo "$($bb awk '{print int($1*10)/10}' /proc/uptime) $*" >> "$LOG" 2>/dev/null || true; }
fallback(){ log "FALLBACK: $* -> stay stock (:2222)"; exit 1; }

log "single-image launch start"
[ ! -d /owner ] || { log "owner maintenance session -> no launch"; exit 0; }

# ---- own414 gate (self-recovery via pending) ----
run_own=1
[ -f "$A/enabled" ] && [ ! -e "$A/disabled" ] && [ ! -L "$A/disabled" ] || run_own=0
[ ! -e "$A/pending" ] && [ ! -L "$A/pending" ] || { run_own=0; log "pending set -> stay stock"; }
[ "$($bb cat /proc/sys/kernel/osrelease)" = '4.14.280+' ] || run_own=0
if [ "$run_own" != 1 ]; then
  log "own414 not eligible -> stay stock"
  exit 0
fi

# ---- single-shot lock ----
$bb mkdir /run/b535-fastboot.lock 2>/dev/null || { log "lock exists, exit"; exit 1; }
boot=$($bb cat /proc/sys/kernel/random/boot_id)

# ---- module-policy patch (REQUIRED to insmod our .ko) via ecall client ----
$bb mkdir -p /run/b535-native-components
$bb mount -o bind "$component" /run/b535-native-components
$bb mount -o remount,bind,ro,exec,nosuid,nodev /run/b535-native-components
comp=/run/b535-native-components/bin
[ -x "$comp/ecall-client-arm" ] || fallback "ecall client absent"
major=$($bb awk '$2 == "ecall_tty" {print $1; exit}' /proc/devices)
case "$major" in 220) ;; *) fallback "ecall_tty major ${major:-missing}";; esac
[ -c /dev/ecall_tty0 ] || { $bb mknod /dev/ecall_tty0 c "$major" 0 && $bb chmod 600 /dev/ecall_tty0 || fallback "ecall dev"; }

# ---- GATE: wait until the last vendor module (wal+hmac) is loaded, then settle. ----
i=0
until $bb grep -q '^wal ' /proc/modules && $bb grep -q '^hmac ' /proc/modules; do
  i=$((i+1)); [ "$i" -lt 90 ] || { log "gate timeout, proceeding"; break; }
  $bb sleep 1
done
log "vendor modules present uptime=$($bb awk '{print int($1)}' /proc/uptime); settle ${SETTLE}s"
$bb sleep "$SETTLE"

"$comp/ecall-client-arm" --patch-b535-module-policy >> "$LOG" 2>&1 || fallback "module-policy patch rejected"
log "module policy patched"

# ================= kexec sequence (verbatim from working launch-ordinary.sh) =================
copy_tool() {
 src=$1; dst=$2; tmp=$2.copy.$$
 [ -f "$src" ] && [ ! -L "$src" ] || return 1
 [ ! -L "$dst" ] && { [ ! -e "$dst" ] || [ -f "$dst" ]; } || return 1
 [ ! -e "$tmp" ] && [ ! -L "$tmp" ] || return 1
 "$bb" cp -f "$src" "$tmp" || return 1
 "$bb" chmod 700 "$tmp" || return 1
 "$bb" cmp "$src" "$tmp" || return 1
 "$bb" mv -f "$tmp" "$dst" || return 1
 "$bb" cmp "$src" "$dst" || return 1
}
remove_node() { "$bb" rm -f "$1" || { if [ -e "$1" ] || [ -L "$1" ]; then return 1; fi; }; }
set -e
for mod in b535_q_preflight b535_kexec_freezer b535_active_lab_stop native_clock_observe; do
 [ ! -d "/sys/module/$mod" ] || { log "module $mod still live"; exit 1; }
done
for dev in /dev/b535_q_preflight /dev/b535_kexec_freezer /dev/b535_active_lab_stop; do
 [ ! -e "$dev" ] && [ ! -L "$dev" ] || { log "stale device $dev"; exit 1; }
done
[ ! -L /run/b535-chainload ]
$bb mkdir -p /run/b535-chainload; $bb chmod 700 /run/b535-chainload
for name in reserve-dtb-arm chainload-client-excluded-arm configure-handoff-excluded-arm read-preflight-arm; do
 copy_tool "$base/$name" "/run/b535-chainload/$name"
done
$bb insmod "$base/b535_q_preflight.ko"
major=$($bb awk '$2=="b535_q_preflight" {print $1}' /proc/devices)
case "$major" in ''|*[!0-9]*) exit 1;; esac
$bb mknod /dev/b535_q_preflight c "$major" 0; $bb chmod 600 /dev/b535_q_preflight
snap=$(/run/b535-chainload/read-preflight-arm)
value() { echo "$snap" | $bb awk -F ': ' -v key="\"$1\"" 'index($1,key) {gsub(/,/,"",$2);print $2;exit}'; }
ipf=$(value ipf_base); psam=$(value psam_idle_mapping); edma=$(value edma_base); spe=$(value spe_base)
for v in "$ipf" "$psam" "$edma" "$spe"; do case "$v" in ''|*[!0-9]*) exit 1;; esac; done
log "preflight ipf=$ipf psam=$psam edma=$edma spe=$spe"
/run/b535-chainload/reserve-dtb-arm "$cand/board-nand-4.14.dtb" /run/b535-chainload/board-414-reserved.dtb
$bb rmmod b535_q_preflight
remove_node /dev/b535_q_preflight || exit 1
$bb insmod "$base/b535_kexec-excluded.ko"
major=$($bb awk '$2=="b535_kexec_freezer" {print $1}' /proc/devices)
case "$major" in ''|*[!0-9]*) exit 1;; esac
$bb mknod /dev/b535_kexec_freezer c "$major" 0; $bb chmod 600 /dev/b535_kexec_freezer
cli=/run/b535-chainload/chainload-client-excluded-arm
image=$cand/zImage
log "zImage=$image"
echo "zImage" > "$A/chosen-zimage"
$bb rm -f "$A/expected-notes"
if [ -f "$cand/zImage.notes" ] && [ ! -L "$cand/zImage.notes" ]; then
 $bb awk 'NR==1 {print $1}' "$cand/zImage.notes" > "$A/expected-notes"
fi
"$cli" load "$image" /run/b535-chainload/board-414-reserved.dtb
"$cli" verify "$image" /run/b535-chainload/board-414-reserved.dtb
/run/b535-chainload/configure-handoff-excluded-arm "$ipf" "$psam" "$edma" "$spe"
echo "native_boot=$boot" > "$A/pending"
$bb sync
log "B535_STANDALONE_414_HANDOFF_VERIFIED -> execute"
# Native kexec execute has returned "execute: Invalid argument" once on a
# verified image. Retry that exact error a single time. If execute returns
# at all, the jump did not happen: move pending aside so the next cold boot
# tries again. A successful execute does not return; ack clears pending.
err=/run/b535-chainload/execute.stderr
if "$cli" execute >"$err" 2>&1; then
  exit 0
else
  rc=$?
fi
msg=$($bb cat "$err" 2>/dev/null || true)
log "execute returned rc=$rc err=$msg"
if [ "$msg" = "execute: Invalid argument" ]; then
  log "retry execute after EINVAL"
  $bb sleep 2
  "$cli" verify "$image" /run/b535-chainload/board-414-reserved.dtb
  if "$cli" execute >"$err" 2>&1; then
    exit 0
  else
    rc=$?
  fi
  msg=$($bb cat "$err" 2>/dev/null || true)
  log "execute retry returned rc=$rc err=$msg"
fi
$bb mv -f "$A/pending" "$A/pending.returned" || $bb rm -f "$A/pending"
$bb sync
log "pending moved aside because execute returned"
exit "$rc"
