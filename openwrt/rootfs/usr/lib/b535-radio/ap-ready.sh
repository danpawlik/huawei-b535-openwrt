#!/bin/sh
# Bring-up check run by /etc/init.d/b535-radio (netifd branch) at every boot.
# Not a daemon: one bounded run, logs
# to /tmp/b535-radio/ap-ready.log, exit 0 only when AP + br-wifi + UCI dnsmasq
# are verified. No routes/addresses are added by hand; netifd owns them.
set -u
set -f
LOG=/tmp/b535-radio/ap-ready.log
ctrl=/tmp/b535-netifd
MAX=${AP_READY_MAX:-120}
log() { printf '%s %s\n' "$(cut -d' ' -f1 /proc/uptime)" "$*" >> "$LOG"; }
: > "$LOG"
sleep 2
[ "${AP_READY_RELOAD_NETWORK:-1}" = 0 ] || ubus call network reload >> "$LOG" 2>&1
t=0
# 1. netifd 'wifi' interface up with an IPv4 address on br-wifi
while [ "$t" -lt "$MAX" ]; do
 ip link set br-wifi up 2>/dev/null
 if ubus call network.interface.wifi status 2>/dev/null | grep -q '"up": true' &&
    ip -4 -o addr show dev br-wifi 2>/dev/null | grep -q 'inet '; then break; fi
 ubus call network.interface.wifi up >/dev/null 2>&1
 t=$((t+1)); sleep 1
done
[ "$t" -lt "$MAX" ] || { log 'FAIL wifi interface/address'; exit 1; }
log "wifi up after ${t}s"
# 2. both hostapd BSS ENABLED (same check prepare-run uses)
for iface in wlan0 wlan5; do
 case "$iface" in wlan0) radio=radio0; vif=default_radio0;; wlan5) radio=radio1; vif=default_radio1;; esac
 [ "$(uci -q get wireless.$radio.disabled)" = 1 ] && continue
 [ "$(uci -q get wireless.$vif.disabled)" = 1 ] && continue
 while [ "$t" -lt "$MAX" ]; do
  /usr/lib/b535-radio/bin/hostapd_cli -p "$ctrl/ctrl-$iface" status 2>/dev/null | grep -qx state=ENABLED && break
  t=$((t+1)); sleep 1
 done
 [ "$t" -lt "$MAX" ] || { log "FAIL hostapd $iface"; exit 1; }
done
log "hostapd enabled at ${t}s"
# 3. (re)generate UCI dnsmasq config now that br-wifi has an address
/etc/init.d/dnsmasq reload >> "$LOG" 2>&1
while [ "$t" -lt "$MAX" ]; do
 set -- $(pidof dnsmasq 2>/dev/null)
 if [ "$#" = 1 ] && [ "$(readlink -f /proc/$1/exe)" = /usr/sbin/dnsmasq ]; then
  cfg=$(tr '\000' '\n' < /proc/$1/cmdline | awk 'p=="-C"{print;exit} {p=$0}')
  case "$cfg" in /var/etc/dnsmasq.conf.*)
   # dhcp-range present AND really listening on UDP 53 (0035) and 67 (0043)
   if grep -q '^dhcp-range=' "$cfg" &&
      grep -qi ':0035 ' /proc/net/udp && grep -qi ':0043 ' /proc/net/udp; then
    log "dnsmasq ready pid=$1 cfg=$cfg after ${t}s"; exit 0
   fi;;
  esac
 fi
 t=$((t+1)); sleep 1
done
log 'FAIL dnsmasq not ready'; exit 1
