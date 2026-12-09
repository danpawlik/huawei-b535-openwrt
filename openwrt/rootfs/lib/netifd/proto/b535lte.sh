#!/bin/sh
# netifd protocol "b535lte" ("Мобильная сеть") for the b535_wwan data path.
[ -n "$INCLUDE_ONLY" ] || {
 . /lib/functions.sh
 . ../netifd-proto.sh
 init_proto "$@"
}

B535_KO=/lib/modules/4.14.280+/b535_wwan.ko
B535_CTL=/proc/b535_wwan
B535_Q=/sys/module/ltev41ro/parameters

proto_b535lte_init_config() {
 no_device=1
 available=1
 proto_config_add_int metric
 proto_config_add_int rab
 proto_config_add_array 'dns:list(ipaddr)'
 proto_config_add_string apn
 proto_config_add_string username
 proto_config_add_string password
 proto_config_add_string auth
 proto_config_add_string pdptype
 proto_config_add_string bands
 proto_config_add_string earfcn
 proto_config_add_string pci
}

b535lte_address() {
 local wire
 # Preferred: live query through /proc/b535_modemctl (repeatable; activates
 # cid1 when a re-attach left no bearer). Push UCI modem settings first.
 if [ -w /proc/b535_modemctl ] && [ -f /usr/lib/b535-modem/modem.sh ]; then
  /usr/bin/b535-modem apply >/dev/null 2>&1 ||
   logger -t b535lte "Modem did not confirm all LTE settings while bringing up the interface"
  ( . /usr/lib/b535-modem/modem.sh; b5_ensure_ip 60 ) && return 0
 fi
 echo cid1 > "$B535_Q/query" 2>/dev/null
 sleep 2
 wire=$(sed -n 's/^cid=1 pdp_type=[13] ipv4_nonzero=1 .*ipv4_wire=\([0-9a-f]\{8\}\).*$/\1/p' "$B535_Q/cid1_address")
 [ "${#wire}" = 8 ] || return 1
 case "$wire" in *[!0-9a-f]*) return 1;; esac
 echo "$((0x$(echo $wire | cut -c1-2))).$((0x$(echo $wire | cut -c3-4))).$((0x$(echo $wire | cut -c5-6))).$((0x$(echo $wire | cut -c7-8)))"
}

proto_b535lte_setup() {
 local interface="$1" metric rab ip
 json_get_vars metric rab
 [ -d "$B535_Q" ] || { proto_notify_error "$interface" LTE_NO_CONTROL; proto_block_restart "$interface"; return 1; }
 [ "$(cat $B535_Q/eps_registered 2>/dev/null)" = Y ] || echo eps > "$B535_Q/query" 2>/dev/null
 ip=$(b535lte_address) || { proto_notify_error "$interface" LTE_NO_ADDRESS; return 1; }
 [ -e "$B535_CTL" ] || /usr/lib/b535-radio/bin/load-module "$B535_KO" "" || {
  proto_notify_error "$interface" LTE_DRIVER_LOAD; proto_block_restart "$interface"; return 1; }
 if ! grep -q '^prepare_rc=0 started=1 fault=0' "$B535_CTL"; then
  grep -q '^prepare_rc=0 ' "$B535_CTL" || echo prepare > "$B535_CTL" 2>/dev/null
  echo "start ${rab:-5}" > "$B535_CTL" 2>/dev/null
  grep -q '^prepare_rc=0 started=1 fault=0' "$B535_CTL" || {
   proto_notify_error "$interface" LTE_DATAPATH_FAILED; proto_block_restart "$interface"; return 1; }
 fi
 ip link set wwan0 up
 proto_init_update wwan0 1
 proto_add_ipv4_address "$ip" 32
 proto_add_ipv4_route 0.0.0.0 0 '' '' "${metric:-50}"
 proto_send_update "$interface"
}

proto_b535lte_teardown() {
 # Data path stays armed (DMA buffers owned by hardware until cold reset);
 # only the network configuration is withdrawn.
 local interface="$1"
 proto_init_update "*" 0
 proto_send_update "$interface"
}

[ -n "$INCLUDE_ONLY" ] || add_protocol b535lte
