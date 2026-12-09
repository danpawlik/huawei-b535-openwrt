#!/bin/sh
# Abstraction over /proc/b535_modemctl (Codex module, interface may still change).
# All write helpers go through b535_ctl_write so the text protocol lives in one place.
#
# Proposed line protocol (one command per write):
#   apn set <cid> <pdptype> <apn> [username] [password] [auth]
#   apn get
#   bands set <hex64>
#   bands get
#   freqlock set <earfcn> [pci]
#   freqlock clear
#   celllock set <earfcn> <pci>
#   celllock clear
#   scan start [band_mask_hex]
#   scan abort
#   scan result
#
# Read of the proc node returns last status / scan lines (module-defined).
# B535_SYSROOT prefixes paths for local mock testing.

B535_MODEMCTL_PROC="${B535_MODEMCTL_PROC:-/proc/b535_modemctl}"
B535_LTEV41_Q="${B535_LTEV41_Q:-/sys/module/ltev41ro/parameters}"

b535_root() {
	printf '%s' "${B535_SYSROOT:-}"
}

b535_path() {
	# $1 = absolute path on device
	printf '%s%s' "$(b535_root)" "$1"
}

b535_ctl_node() {
	b535_path "$B535_MODEMCTL_PROC"
}

b535_sysfs_q() {
	b535_path "$B535_LTEV41_Q"
}

b535_ctl_write() {
	_node=$(b535_ctl_node)
	if [ ! -e "$_node" ]; then
		echo "b535-modem: backend node missing: $_node" >&2
		return 1
	fi
	# shellcheck disable=SC2039
	printf '%s\n' "$*" > "$_node" 2>/dev/null || {
		echo "b535-modem: write failed: $* → $_node" >&2
		return 1
	}
	return 0
}

b535_ctl_read() {
	_node=$(b535_ctl_node)
	if [ ! -e "$_node" ]; then
		echo "unavailable"
		return 1
	fi
	cat "$_node" 2>/dev/null
}

b535_sysfs_get() {
	# $1 = parameter name under ltev41ro/parameters
	_f="$(b535_sysfs_q)/$1"
	if [ -r "$_f" ]; then
		tr -d '\n' < "$_f"
	else
		echo ""
	fi
}

b535_sysfs_query() {
	# $1 = query token: sysmode|eps|state|cid1
	_q="$(b535_sysfs_q)/query"
	[ -e "$_q" ] || return 1
	printf '%s\n' "$1" > "$_q" 2>/dev/null
}

# --- high-level ops ---------------------------------------------------------

b535_backend_apn_set() {
	# args: cid pdptype apn [user] [pass] [auth]
	# pdptype: IP|IPV6|IPV4V6 ; auth: 0=none 1=PAP 2=CHAP
	_cid=${1:-1}
	_pdp=${2:-IP}
	_apn=${3:-}
	_user=${4:-}
	_pass=${5:-}
	_auth=${6:-0}
	[ -n "$_apn" ] || { echo "b535-modem: apn required" >&2; return 1; }
	b535_ctl_write apn set "$_cid" "$_pdp" "$_apn" "$_user" "$_pass" "$_auth"
}

b535_backend_apn_get() {
	b535_ctl_write apn get
	b535_ctl_read
}

b535_backend_bands_set() {
	# $1 = hex64 LTE band mask (no 0x), empty or "all" → 7FFFFFFFFFFFFFFF
	_mask=$1
	case "$_mask" in
		""|all|ALL) _mask=7FFFFFFFFFFFFFFF ;;
	esac
	b535_ctl_write bands set "$_mask"
}

b535_backend_bands_get() {
	b535_ctl_write bands get
	b535_ctl_read
}

b535_backend_freqlock_set() {
	_earfcn=$1
	_pci=$2
	[ -n "$_earfcn" ] || { echo "b535-modem: earfcn required" >&2; return 1; }
	if [ -n "$_pci" ]; then
		b535_ctl_write freqlock set "$_earfcn" "$_pci"
	else
		b535_ctl_write freqlock set "$_earfcn"
	fi
}

b535_backend_freqlock_clear() {
	b535_ctl_write freqlock clear
}

b535_backend_celllock_set() {
	_earfcn=$1
	_pci=$2
	[ -n "$_earfcn" ] && [ -n "$_pci" ] || {
		echo "b535-modem: celllock needs earfcn and pci" >&2
		return 1
	}
	b535_ctl_write celllock set "$_earfcn" "$_pci"
}

b535_backend_celllock_clear() {
	b535_ctl_write celllock clear
}

b535_backend_scan_start() {
	_mask=${1:-}
	if [ -n "$_mask" ]; then
		b535_ctl_write scan start "$_mask"
	else
		b535_ctl_write scan start
	fi
}

b535_backend_scan_abort() {
	b535_ctl_write scan abort
}

b535_backend_scan_result() {
	b535_ctl_write scan result
	b535_ctl_read
}

# Band list "1 3 7 8" or "B1,B3,B7" → hex64 mask (bit N-1 = Band N)
b535_bands_list_to_mask() {
	_mask=0
	_high=0
	_hi_bits=""
	_ifs=$IFS
	IFS=',; '
	# shellcheck disable=SC2086
	set -- $1
	IFS=$_ifs
	for _b in "$@"; do
		_b=$(echo "$_b" | tr -d 'Bb')
		[ -n "$_b" ] || continue
		case "$_b" in
			*[!0-9]*) continue ;;
		esac
		_bit=$((_b - 1))
		if [ "$_bit" -lt 0 ] || [ "$_bit" -gt 62 ]; then
			continue
		fi
		if [ "$_bit" -lt 32 ]; then
			_mask=$((_mask | (1 << _bit)))
		else
			_hi_bits="${_hi_bits} $_bit"
		fi
	done
	for _bit in $_hi_bits; do
		_hb=$((_bit - 32))
		_high=$((_high | (1 << _hb)))
	done
	if [ "$_high" -eq 0 ]; then
		printf '%x\n' "$_mask"
	else
		printf '%x%08x\n' "$_high" "$_mask"
	fi
}
