#!/bin/sh
# netifd wireless driver for the resident Hi1151 APs.
# One primary AP per radio and an optional second 5 GHz AP.
# Both 5 GHz APs share the radio channel and bridge.
# Manual /etc/init.d/b535-radio hostapd is left alone while its pid files exist.
. /lib/netifd/netifd-wireless.sh
. /usr/lib/b535-radio/hostapd-render.sh

init_wireless_driver "$@"

B=/usr/lib/b535-radio
R=/tmp/b535-netifd
OWN4_NOTES=54950c82409371af5e337367ae5bdc6e4c9c19ac2f6c126a67249d398320b99a
DRIVER_UPDATE_NOTES=3127aefb0fa94d22a9b04b0b125269af4b5cdce82e0eab3cd2b2f54c07075de7
TX_FIX_NOTES=91566024f882a3f46b4978de03cd22dbfd592038a2fbbf53623ff1f459f9cf8f
RX_FIX_NOTES=87d7d9577a171f1c5f6e789d69370316620dc912f2ef6c0569fdda19987771cf
DMA_IRQ_NOTES=9c04dacc4b1735fc9165ed413a328e929d08bdc559b6d5e7b4bfbb8ba9b0b0f2
HAL=55edac02464b811ffee347b9eff4fccc086a575168893310e2875c495856860b

drv_b535_hisi_init_device_config() {
	config_add_string phy
	config_add_boolean disabled
}
drv_b535_hisi_init_iface_config() {
	config_add_string ifname
	config_add_boolean disabled hidden isolate
}
drv_b535_hisi_init_vlan_config() { :; }
drv_b535_hisi_init_station_config() { :; }
drv_b535_hisi_cleanup() { :; }

b535_notify() {
	local previous rc
	json_set_namespace wdev previous
	"$@"; rc=$?
	json_set_namespace "$previous"
	return "$rc"
}
b535_error() { echo "b535_hisi: $*" >&2; return 1; }

b535_device() {
	case "$1" in
	radio0) expected_if=wlan0; expected_phy=phy1; expected_band=2g;;
	radio1) expected_if=wlan5; expected_phy=phy0; expected_band=5g;;
	*) b535_error 'unsupported radio section'; return 1;;
	esac
}

b535_validate_vif() {
	
	local mode encryption ifname network ssid key bridge vlans stas isolate proxy_arp multicast_to_unicast network_vlan radio_macaddr disabled hidden
	json_get_var bridge bridge
	json_get_keys vlans vlans
	json_get_keys stas stas
	[ -z "$vlans$stas" ] || { failed=1; return; }
	json_select config
	json_get_vars mode encryption ifname ssid key isolate proxy_arp multicast_to_unicast disabled hidden
	json_get_values network_vlan network_vlan
	json_get_values radio_macaddr radio_macaddr
	json_get_values network network
	json_select ..
	# LuCI spells WPA2-PSK/CCMP several ways; the AP profile is the same.
	case "$encryption" in psk2+ccmp|psk2+aes) encryption=psk2;; esac
	# A new LuCI interface has no ifname: give it the fixed name of the free slot.
	if [ -z "$ifname" ]; then
		if [ "$count" = 0 ]; then ifname=$expected_if
		elif [ "$expected_if" = wlan5 ] && [ -z "$extra_id" ]; then ifname=wlan5extra
		fi
	fi
	[ -z "$network_vlan$radio_macaddr" ] &&
		[ "${isolate:-0}:${proxy_arp:-0}:${multicast_to_unicast:-0}" = 0:0:0 ] || { failed=1; return; }
	# Stay on the existing wifi bridge. Do not create another SSID or move the AP.
	[ "$mode" = ap ] || { failed=1; vif_error=MODE_NOT_AP; return; }
	[ "$network:$bridge" = wifi:br-wifi ] || { failed=1; return; }
	case "$ifname" in
	"$expected_if")
		[ "$count" = 0 ] || { failed=1; return; }
		count=1
		;;
	wlan5extra)
		[ "$expected_if" = wlan5 ] && [ -z "$extra_id" ] && [ "$encryption" = psk2 ] || { failed=1; return; }
		extra_id=$1
		extra_ssid=$ssid
		extra_key=$key
		extra_disabled=${disabled:-0}
		extra_hidden=${hidden:-0}
		return 0
		;;
	*) failed=1; return;;
	esac
	case "$encryption" in
	psk2|none) ;;
	*) failed=1; vif_error=ENCRYPTION; return;;
	esac
	vif_id=$1
	vif_ssid=$ssid
	vif_key=$key
	vif_encryption=$encryption
	vif_disabled=${disabled:-0}
	vif_hidden=${hidden:-0}
}

b535_identity() {
	[ -s "$R/$expected_if.owner" ] || return 1
	read -r pid started < "$R/$expected_if.owner"
	case "$pid:$started" in
	*[!0-9:]*|:*|*:) return 1;;
	esac
	[ "$pid" -gt 1 ] && [ "$started" -gt 0 ] || return 1
	b535_process_matches
}
b535_process_matches() {
	[ "$(readlink -f "/proc/$pid/exe")" = "$B/bin/hostapd" ] || return 1
	[ "$(cat "/proc/$pid/comm" 2>/dev/null)" = hostapd ] || return 1
	[ "$(awk '{print $22}' "/proc/$pid/stat" 2>/dev/null)" = "$started" ] || return 1
	tr '\000' '\n' < "/proc/$pid/cmdline" | grep -Fqx "$R/$expected_if.conf"
}
# hostapd -B returns before the BSS is up: HT40 coexistence scan (HT_SCAN) or
# country update can take several seconds. Wait for ENABLED, fail on DISABLED.
b535_wait_enabled() {
	local i st
	for i in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20; do
		st=$("$B/bin/hostapd_cli" -p "$R/ctrl-$1" status 2>/dev/null | sed -n 's/^state=//p')
		case "$st" in
		ENABLED) return 0;;
		DISABLED) return 1;;
		esac
		sleep 1
	done
	return 1
}

# A hostapd started for CONF that never wrote its pid file has no owner record.
# Stop it by exact config path so it cannot hold the interface.
b535_kill_unowned() {
	local conf=$1 d p
	for d in /proc/[0-9]*; do
		p=${d#/proc/}
		[ "$(readlink -f "$d/exe" 2>/dev/null)" = "$B/bin/hostapd" ] || continue
		tr '\000' '\n' < "$d/cmdline" 2>/dev/null | grep -Fqx "$conf" || continue
		kill -TERM "$p" 2>/dev/null
	done
}

b535_stop() {
	local started attempt
	if [ ! -e "$R/$expected_if.owner" ]; then
		[ ! -e "$R/$expected_if.pid" ] || { b535_error 'incomplete owner record'; return 1; }
		return 0
	fi
	if ! b535_identity; then
		case "$pid:$started" in
		*[!0-9:]*|:*|*:) b535_error 'invalid owner record'; return 1;;
		esac
		[ "$pid" -gt 1 ] && [ "$started" -gt 0 ] || {
			b535_error 'incomplete owner record'
			return 1
		}
		if [ -d "/proc/$pid" ] &&
			[ "$(awk '{print $22}' "/proc/$pid/stat" 2>/dev/null)" = "$started" ]; then
			b535_error 'owner identity changed'
			return 1
		fi
	else
		kill -TERM "$pid" || return 1
		for attempt in 1 2 3 4 5 6 7 8 9 10; do
			b535_process_matches || break
			sleep 1
		done
		b535_process_matches && { b535_error 'hostapd did not stop'; return 1; }
	fi
	rm -f "$R/$expected_if.pid" "$R/$expected_if.owner" "$R/$expected_if.conf"
}

b535_pins_ok() {
	local running_notes ready_expected
	running_notes=$(sha256sum /sys/kernel/notes) || return 1
	running_notes=${running_notes%% *}
	case "$running_notes" in
		"$OWN4_NOTES"|"$DRIVER_UPDATE_NOTES"|"$TX_FIX_NOTES"|\
		"$RX_FIX_NOTES"|"$DMA_IRQ_NOTES")
			grep -Fxq "$running_notes" "$B/kernel-notes.sha256" || return 1 ;;
		02c11d55140433b39a03a2e5d251798886a15fff84490ca75bdda03f1c87f296|6c431212ae621ee653599d668de7762ab66a9bbe842232de91bfb17b5b759c1c)
			# Locally built diagnostic kernel approved by prepare-radio.
			;;
		*) grep -Fxq "$running_notes" /etc/b535-kernel-notes.allow 2>/dev/null || return 1 ;;
	esac
	[ "$(awk 'NR==1{print $1}' "$B/hal-warm.sha256")" = "$HAL" ] || return 1
	[ "$(sha256sum "$B/modules/hal-warm.ko" | awk '{print $1}')" = "$HAL" ] || return 1
	ready_expected="b535-radio-v1 boot=$(cat /proc/sys/kernel/random/boot_id) notes=$running_notes hal=$HAL"
	[ "$(cat /tmp/b535-radio/ready)" = "$ready_expected" ]
}

b535_stop_for_setup() {
	if [ "$expected_if" = wlan5 ]; then
		b535_extra_stop || { wireless_setup_failed EXTRA_STOP_FAILED; return 1; }
	fi
	b535_stop || { wireless_setup_failed STOP_FAILED; return 1; }
}

b535_prepare_configs() (
	umask 077
	mkdir -p "$R" && stage=$(mktemp -d "$R/.$expected_if.XXXXXX") || {
		wireless_setup_failed CONFIG_WRITE_FAILED
		return 1
	}
	trap 'rm -rf "$stage"' EXIT
	trap 'exit 1' HUP INT TERM
	b535_render_hostapd "$band" "$channel" "$htmode" "$vif_ssid" "$vif_encryption" "$vif_key" "$expected_if" "$R" "$vif_hidden" \
		> "$stage/$expected_if.conf" || { wireless_setup_failed UNSUPPORTED_RADIO_CONFIG; return 1; }
	if [ -n "$extra_id" ] && [ "$extra_disabled" != 1 ]; then
		b535_render_hostapd "$band" "$channel" "$htmode" "$extra_ssid" psk2 "$extra_key" wlan5extra "$R" "$extra_hidden" \
			> "$stage/wlan5extra.conf" || { wireless_setup_failed EXTRA_START_FAILED; return 1; }
	fi
	b535_stop_for_setup || return 1
	mv "$stage/"*.conf "$R/" || { wireless_setup_failed CONFIG_WRITE_FAILED; return 1; }
)

drv_b535_hisi_setup() {
	local phy channel band htmode noscan count=0 failed=0 vif_id vif_ssid vif_key vif_encryption vif_disabled vif_error
	local dev_disabled disabled pid started extra_id extra_ssid extra_key extra_disabled vif_hidden extra_hidden attempt
	b535_device "$1" || { wireless_setup_failed INVALID_RADIO; return 1; }
	json_select config
	json_get_vars phy channel band htmode noscan dev_disabled disabled
	dev_disabled=${disabled:-0}
	json_select ..
	[ "$phy:$band" = "$expected_phy:$expected_band" ] && [ "${noscan:-0}" = 0 ] || {
		wireless_setup_failed UNSUPPORTED_RADIO_CONFIG
		return 1
	}
	for_each_interface '' b535_validate_vif
	[ "$failed" = 0 ] && { [ -z "$extra_id" ] || [ "$count" = 1 ]; } || {
		wireless_setup_failed "${vif_error:-UNSUPPORTED_VIF_CONFIG}"
		return 1
	}
	[ -f /etc/b535-radio/netifd-enabled ] && [ -f /tmp/b535-radio/ready ] || {
		wireless_setup_failed DRIVER_NOT_PREPARED
		return 1
	}
	b535_pins_ok || { wireless_setup_failed STALE_OR_UNVERIFIED_PIN; return 1; }
	[ ! -s /tmp/b535-radio/hostapd-wlan0.pid ] && [ ! -s /tmp/b535-radio/hostapd-wlan5.pid ] || {
		wireless_setup_failed LEGACY_OWNER_PRESENT
		return 1
	}
	[ "$(basename "$(readlink -f /sys/class/net/$expected_if/phy80211)")" = "$expected_phy" ] || {
		wireless_setup_failed WRONG_PHY
		return 1
	}
	if [ "$dev_disabled" = 1 ] || [ "${vif_disabled:-0}" = 1 ] || [ "$count" = 0 ]; then
		b535_stop_for_setup || return 1
		b535_notify _wireless_set_up
		return $?
	fi
	umask 077
	b535_prepare_configs || return 1
	rm -f "$R/$expected_if.pid"
	"$B/bin/hostapd" -B -P "$R/$expected_if.pid" "$R/$expected_if.conf" || {
		b535_kill_unowned "$R/$expected_if.conf"
		wireless_setup_failed HOSTAPD_START
		return 1
	}
	for attempt in 1 2 3 4 5; do [ ! -s "$R/$expected_if.pid" ] || break; sleep 1; done
	pid=$(cat "$R/$expected_if.pid" 2>/dev/null)
	case "$pid" in
	''|*[!0-9]*) b535_kill_unowned "$R/$expected_if.conf"; wireless_setup_failed INVALID_PID; return 1;;
	esac
	started=$(awk '{print $22}' "/proc/$pid/stat")
	printf '%s %s\n' "$pid" "$started" > "$R/$expected_if.owner.new"
	mv "$R/$expected_if.owner.new" "$R/$expected_if.owner"
	b535_identity || { wireless_setup_failed PROCESS_IDENTITY; return 1; }
	if ! b535_wait_enabled "$expected_if"; then
		b535_stop
		wireless_setup_failed AP_NOT_ENABLED
		return 1
	fi
	if ! b535_notify _wireless_add_process "$pid" "$B/bin/hostapd" 1 ||
		! b535_notify _wireless_add_vif "$vif_id" "$expected_if"; then
		b535_stop
		wireless_setup_failed NOTIFY_FAILED
		return 1
	fi
	if [ -n "$extra_id" ] && [ "$extra_disabled" != 1 ]; then
		b535_extra_start || {
			b535_extra_stop
			b535_stop
			wireless_setup_failed EXTRA_START_FAILED
			return 1
		}
	fi
	b535_notify _wireless_set_up
}

# Reserve this fixed name for netifd. A foreign interface is never removed.
b535_extra_stop() (
	expected_if=wlan5extra
	if [ ! -e "$R/wlan5extra.created" ]; then
		[ ! -e /sys/class/net/wlan5extra ]
		return $?
	fi
	[ ! -L "$R/wlan5extra.created" ] || return 1
	if [ ! -e /sys/class/net/wlan5extra ]; then
		b535_stop || return 1
	else
		[ "$(cat /sys/class/net/wlan5extra/ifindex)" = "$(cat "$R/wlan5extra.created")" ] || return 1
		b535_stop || return 1
		ip link set dev wlan5extra down || return 1
		echo 'wlan5extra destroy' > /sys/hisys/hipriv || return 1
		[ ! -e /sys/class/net/wlan5extra ] || return 1
	fi
	rm -f "$R/wlan5extra.created" "$R/wlan5extra.conf"
)

b535_extra_start() (
	expected_if=wlan5extra
	[ ! -e /sys/class/net/wlan5extra ] || return 1
	echo 'Hisilicon1 create wlan5extra ap packet_engine 0' > /sys/hisys/hipriv || return 1
	[ -d /sys/class/net/wlan5extra ] || return 1
	cat /sys/class/net/wlan5extra/ifindex > "$R/wlan5extra.created" || return 1
	[ "$(basename "$(readlink -f /sys/class/net/wlan5extra/phy80211)")" = phy0 ] || return 1
	rm -f "$R/$expected_if.pid"
	"$B/bin/hostapd" -B -P "$R/$expected_if.pid" "$R/$expected_if.conf" || { b535_kill_unowned "$R/$expected_if.conf"; return 1; }
	local attempt
	for attempt in 1 2 3 4 5; do [ ! -s "$R/$expected_if.pid" ] || break; sleep 1; done
	pid=$(cat "$R/$expected_if.pid" 2>/dev/null)
	case "$pid" in ''|*[!0-9]*) b535_kill_unowned "$R/$expected_if.conf"; return 1;; esac
	started=$(awk '{print $22}' "/proc/$pid/stat")
	printf '%s %s\n' "$pid" "$started" > "$R/$expected_if.owner.new" &&
		mv "$R/$expected_if.owner.new" "$R/$expected_if.owner" || return 1
	b535_identity || return 1
	b535_wait_enabled "$expected_if" || return 1
	b535_notify _wireless_add_process "$pid" "$B/bin/hostapd" 1 &&
		b535_notify _wireless_add_vif "$extra_id" "$expected_if"
)

drv_b535_hisi_teardown() {
	local rc=0
	b535_device "$1" || return 1
	if [ "$expected_if" = wlan5 ]; then b535_extra_stop || rc=1; fi
	b535_stop || rc=1
	return $rc
}

add_driver b535_hisi
