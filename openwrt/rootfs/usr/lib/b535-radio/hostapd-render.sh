#!/bin/sh
# Render one hostapd config for the Hi1151 AP netdevs already created as
# wlan0 (2.4 GHz) and wlan5 (5 GHz). Prints the config on stdout.
# Exit 2 = caller asked for a mode the driver or this hostapd profile does not get.
# Does not start hostapd and does not touch live interfaces.

b535_fail_cap() {
	echo "b535-render: $*" >&2
	return 2
}

# 2.4: driver hi1151_2ghz_channels 1-13 (14 is in the table but not offered: no HT).
# 5: non-DFS subset of hi1151_5ghz_channels. DFS 52-144 and 4.9 GHz 184-196 stay out.
b535_channel_ok() {
	band=$1
	ch=$2
	case "$band:$ch" in
	2g:1|2g:2|2g:3|2g:4|2g:5|2g:6|2g:7|2g:8|2g:9|2g:10|2g:11|2g:12|2g:13) return 0;;
	5g:36|5g:40|5g:44|5g:48|5g:149|5g:153|5g:157|5g:161|5g:165) return 0;;
	*) return 1;;
	esac
}

# Secondary above (+) or below (-). Empty means HT20 only (channel 165).
b535_ht40_side() {
	case "$1" in
	1|2|3|4|5|6|7|36|44|149|157) echo +;;
	8|9|10|11|12|13|40|48|153|161) echo -;;
	165) echo '';;
	*) return 1;;
	esac
}

b535_vht80_center() {
	case "$1" in
	36|40|44|48) echo 42;;
	149|153|157|161) echo 155;;
	*) return 1;;
	esac
}

b535_check_text_ssid() {
	bytes=$(printf '%s' "$1" | wc -c)
	[ "$bytes" -ge 1 ] && [ "$bytes" -le 32 ] &&
		[ "$(printf '%s' "$1" | LC_ALL=C tr -d '\000-\037\177')" = "$1" ]
}

b535_check_psk() {
	[ "${#1}" -ge 8 ] && [ "${#1}" -le 63 ] &&
		[ "$(printf '%s' "$1" | LC_ALL=C tr -cd '\040-\176')" = "$1" ]
}

# 64 hex digits is a raw PSK (wpa_psk), not a passphrase.
b535_is_raw_psk() {
	[ "${#1}" = 64 ] && [ "$(printf '%s' "$1" | LC_ALL=C tr -cd '0-9a-fA-F')" = "$1" ]
}

# LuCI writes channel=auto by default. The Hi1151 driver has no survey data for
# hostapd ACS, so auto means the usual fixed channel of the band.
b535_default_channel() {
	case "$1" in
	2g) echo 6;;
	5g) echo 36;;
	esac
}

# b535_render_hostapd BAND CHANNEL HTMODE SSID ENCRYPTION KEY IFACE CTRL_DIR [HIDDEN]
b535_render_hostapd() {
	band=$1
	channel=$2
	htmode=$3
	ssid=$4
	encryption=$5
	key=$6
	iface=$7
	ctrl=$8
	hidden=${9:-0}

	case "$band" in
	2g|5g) ;;
	*) b535_fail_cap "band $band"; return 2;;
	esac
	case "$channel" in
	''|auto) channel=$(b535_default_channel "$band");;
	esac
	case "$hidden" in
	0|1) ;;
	*) b535_fail_cap "hidden $hidden"; return 2;;
	esac
	b535_channel_ok "$band" "$channel" || { b535_fail_cap "channel $channel not in source allowlist"; return 2; }
	b535_check_text_ssid "$ssid" || { b535_fail_cap 'ssid'; return 2; }
	case "$encryption" in
	psk2) b535_check_psk "$key" || b535_is_raw_psk "$key" || { b535_fail_cap 'wpa key'; return 2; } ;;
	none) key='' ;;
	*) b535_fail_cap "encryption $encryption (only psk2 or none)"; return 2;;
	esac
	case "$band:$iface" in
	2g:wlan0|5g:wlan5|5g:wlan5extra) ;;
	*) b535_fail_cap "iface $iface"; return 2;;
	esac

	# Empty htmode: 2.4 GHz HT20 (crowded band), 5 GHz 80 MHz where the channel
	# has an 80 MHz block (VHT80 checked live on ch36: driver bw:3), else VHT20.
	# BASELINE_AC (ac without ht_capab) ran at 20 MHz only.
	if [ -z "$htmode" ]; then
		if [ "$band" = 2g ]; then
			htmode=HT20
		elif b535_vht80_center "$channel" >/dev/null; then
			htmode=VHT80
		else
			htmode=VHT20
		fi
	fi

	ieee_n=1
	ieee_ac=0
	ht_capab='[SHORT-GI-20]'
	vht_chwidth=''
	vht_center=''
	case "$htmode" in
	HT20|VHT20)
		[ "$htmode" = HT20 ] || [ "$band" = 5g ] || { b535_fail_cap 'VHT on 2.4'; return 2; }
		[ "$htmode" = HT20 ] || ieee_ac=1
		;;
	HT40|VHT40)
		[ "$htmode" = HT40 ] || [ "$band" = 5g ] || { b535_fail_cap 'VHT on 2.4'; return 2; }
		side=$(b535_ht40_side "$channel") || { b535_fail_cap 'HT40 side'; return 2; }
		[ -n "$side" ] || { b535_fail_cap 'channel has no HT40 pair'; return 2; }
		ht_capab="[HT40${side}][SHORT-GI-20][SHORT-GI-40]"
		[ "$htmode" = HT40 ] || ieee_ac=1
		;;
	VHT80)
		[ "$band" = 5g ] || { b535_fail_cap 'VHT80 on 2.4'; return 2; }
		side=$(b535_ht40_side "$channel") || { b535_fail_cap 'VHT80 side'; return 2; }
		[ -n "$side" ] || { b535_fail_cap 'channel has no 80 MHz block'; return 2; }
		center=$(b535_vht80_center "$channel") || { b535_fail_cap 'no 80 MHz center'; return 2; }
		ht_capab="[HT40${side}][SHORT-GI-20][SHORT-GI-40]"
		ieee_ac=1
		vht_chwidth=1
		vht_center=$center
		;;
	BASELINE_AC)
		[ "$band" = 5g ] || { b535_fail_cap 'baseline ac on 2.4'; return 2; }
		ieee_ac=1
		ht_capab=''
		;;
	HE*|EHT*|VHT160|HT40+|HT40-)
		b535_fail_cap "htmode $htmode is not enabled (no ax/be/160 proof)"
		return 2
		;;
	*)
		b535_fail_cap "htmode $htmode"
		return 2
		;;
	esac

	case "$band" in
	2g) hw=g;;
	5g) hw=a;;
	esac

	{
		printf '%s\n' \
			'driver=nl80211' \
			"interface=${iface}" \
			'bridge=br-wifi' \
			"ctrl_interface=${ctrl}/ctrl-${iface}" \
			"ssid=${ssid}" \
			"hw_mode=${hw}" \
			"channel=${channel}" \
			"ieee80211n=${ieee_n}" \
			'wmm_enabled=1' \
			'auth_algs=1'
		if [ "$hidden" = 1 ]; then
			printf '%s\n' 'ignore_broadcast_ssid=1'
		fi
		if [ -n "$ht_capab" ]; then
			printf '%s\n' "ht_capab=${ht_capab}"
		fi
		if [ "$ieee_ac" = 1 ]; then
			printf '%s\n' 'ieee80211ac=1'
		fi
		if [ -n "$vht_chwidth" ]; then
			printf '%s\n' "vht_oper_chwidth=${vht_chwidth}" "vht_oper_centr_freq_seg0_idx=${vht_center}"
		fi
		if [ "$encryption" = psk2 ]; then
			printf '%s\n' \
				'wpa=2' \
				'wpa_key_mgmt=WPA-PSK' \
				'wpa_pairwise=CCMP' \
				'rsn_pairwise=CCMP'
			if b535_is_raw_psk "$key"; then
				printf '%s\n' "wpa_psk=${key}"
			else
				printf '%s\n' "wpa_passphrase=${key}"
			fi
		fi
	}
}
