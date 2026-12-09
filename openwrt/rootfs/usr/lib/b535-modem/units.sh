#!/bin/sh
# Convert ltev41ro sysfs *_raw to physical units for display.
# Evidence: head940-baseline/session75-wire.h (physical → HCSQ level),
#           head940-baseline/v41-main.c (stores wire s16/s32 as *_raw),
#           MbbPsCsCommon.h AT_HCSQ_LTE_*_VALUE_* ranges.
# Busybox ash safe.

# RSSI/RSRP/RSRQ/SINR on the wire are already physical (dBm or dB).
# session75_hcsq_* maps physical → AT^HCSQ display level; inverse is unused
# for sysfs because v41-main does not store the level.

b535_rssi_dbm() {
	# $1 = rssi_raw (signed). Valid roughly -120..-25.
	echo "$1"
}

b535_rsrp_dbm() {
	echo "$1"
}

b535_rsrq_db() {
	echo "$1"
}

b535_sinr_db() {
	echo "$1"
}

# Optional: physical → HCSQ display level (for AT-compat / debug).
# session75_hcsq_rssi: v>=-25?96 : v<-120?0 : v+121
b535_hcsq_level_rssi() {
	_v=$1
	if [ "$_v" -ge 255 ] 2>/dev/null; then echo 255
	elif [ "$_v" -ge -25 ] 2>/dev/null; then echo 96
	elif [ "$_v" -lt -120 ] 2>/dev/null; then echo 0
	else echo $((_v + 121))
	fi
}

b535_hcsq_level_rsrp() {
	_v=$1
	if [ "$_v" -ge 255 ] 2>/dev/null; then echo 255
	elif [ "$_v" -ge -44 ] 2>/dev/null; then echo 97
	elif [ "$_v" -lt -140 ] 2>/dev/null; then echo 0
	else echo $((_v + 141))
	fi
}

b535_hcsq_level_rsrq() {
	_v=$1
	if [ "$_v" -ge 255 ] 2>/dev/null; then echo 255
	elif [ "$_v" -ge -3 ] 2>/dev/null; then echo 34
	elif [ "$_v" -le -20 ] 2>/dev/null; then echo 0
	else echo $((2 * (_v + 20)))
	fi
}

b535_hcsq_level_sinr() {
	_v=$1
	if [ "$_v" -ge 255 ] 2>/dev/null; then echo 255
	elif [ "$_v" -ge 30 ] 2>/dev/null; then echo 251
	elif [ "$_v" -lt -20 ] 2>/dev/null; then echo 0
	else echo $((5 * _v + 101))
	fi
}

# CSQ 0..31 → approx dBm (3GPP 27.007 style)
b535_csq_dbm() {
	_c=$1
	[ -n "$_c" ] || { echo ""; return; }
	if [ "$_c" -eq 99 ] 2>/dev/null; then echo ""; return; fi
	echo $((2 * _c - 113))
}

# h112 bw index → MHz (TAF_LTE_BANDWIDTH_*, MbbPsCsCommon.h)
b535_bw_mhz() {
	case "$1" in
		0) echo "1.4" ;;
		1) echo "3" ;;
		2) echo "5" ;;
		3) echo "10" ;;
		4) echo "15" ;;
		5) echo "20" ;;
		*) echo "?" ;;
	esac
}

# h112_*_freq is RF in units of 100 kHz (host-wire.c: 18575 → 1857.5 MHz Band3).
# Approximate DL EARFCN for common FDD/TDD bands (3GPP 36.101 Table 5.7.3-1).
# Returns empty if band unknown / out of range.
b535_earfcn_from_rf100k() {
	_band=$1
	_rf=$2
	[ -n "$_band" ] && [ -n "$_rf" ] || { echo ""; return; }
	case "$_band" in
		1)  echo $((_rf - 21100 + 0)) ;;          # 2110 MHz, NOffs=0
		3)  echo $((_rf - 18050 + 1200)) ;;       # 1805 MHz, NOffs=1200
		7)  echo $((_rf - 26200 + 2750)) ;;       # 2620 MHz, NOffs=2750
		8)  echo $((_rf - 9250 + 3450)) ;;        # 925 MHz, NOffs=3450
		20) echo $((_rf - 7910 + 6150)) ;;        # 791 MHz, NOffs=6150
		28) echo $((_rf - 7580 + 9210)) ;;        # 758 MHz, NOffs=9210
		38) echo $((_rf - 25700 + 37750)) ;;      # 2570 MHz TDD
		40) echo $((_rf - 23000 + 38650)) ;;      # 2300 MHz TDD
		41) echo $((_rf - 24960 + 39650)) ;;      # 2496 MHz TDD
		# B32 (1452-1496 MHz, SDL): FDL_low=1452 MHz, NOffs-DL=9920, EARFCN 9920..10359
		# (3GPP TS 36.101 Table 5.7.3-1; same formula as the other rows).
		# Not checked against a file on this PC, only against the standard.
		32) [ "$_rf" -ge 14520 ] 2>/dev/null && [ "$_rf" -lt 14960 ] 2>/dev/null &&
			echo $((_rf - 14520 + 9920)) ;;
		*)  echo "" ;;
	esac
}

# Only B32 here is downlink-only (SDL): it has no UL frequency and no UL bandwidth.
b535_band_has_ul() {
	case "$1" in 32) return 1 ;; *) return 0 ;; esac
}

# DL frequency (100 kHz units) -> band candidates among the bands of the modem mask
# (B1 B3 B7 B8 B20 B28 B32 B38), comma separated. The h112 SCell record has no band
# field. Only B20 and B28 overlap (791-803 MHz): then two candidates, not a guess.
b535_band_candidates() {
	_bc=$1
	case "$_bc" in ''|*[!0-9]*) echo ""; return ;; esac
	_bl=
	[ "$_bc" -ge 21100 ] && [ "$_bc" -le 21700 ] && _bl="$_bl,1"
	[ "$_bc" -ge 18050 ] && [ "$_bc" -le 18800 ] && _bl="$_bl,3"
	[ "$_bc" -ge 26200 ] && [ "$_bc" -le 26900 ] && _bl="$_bl,7"
	[ "$_bc" -ge 9250 ]  && [ "$_bc" -le 9600 ]  && _bl="$_bl,8"
	[ "$_bc" -ge 7910 ]  && [ "$_bc" -le 8210 ]  && _bl="$_bl,20"
	[ "$_bc" -ge 7580 ]  && [ "$_bc" -le 8030 ]  && _bl="$_bl,28"
	[ "$_bc" -ge 14520 ] && [ "$_bc" -le 14960 ] && _bl="$_bl,32"
	[ "$_bc" -ge 25700 ] && [ "$_bc" -lt 26200 ] && _bl="$_bl,38"
	echo "${_bl#,}"
}

b535_rf_mhz() {
	_rf=$1
	[ -n "$_rf" ] || { echo ""; return; }
	# 0 means "no frequency in the report", not 0.0 MHz
	case "$_rf" in *[!0-9]*) echo ""; return ;; esac
	[ "$_rf" -gt 0 ] || { echo ""; return; }
	# integer.1 from 100 kHz units
	_whole=$((_rf / 10))
	_frac=$((_rf % 10))
	echo "${_whole}.${_frac}"
}

# UL frequency / bandwidth for display: empty when the report carries no UL
# (frequency 0) or the band is downlink-only. Args: band ul_freq [bw_idx]
b535_ul_mhz() {
	b535_band_has_ul "$1" || { echo ""; return; }
	b535_rf_mhz "$2"
}

b535_ul_bw_mhz() {
	b535_band_has_ul "$1" || { echo ""; return; }
	[ -n "$(b535_rf_mhz "$2")" ] || { echo ""; return; }
	b535_bw_mhz "$3"
}

# One h112_radio SCell line -> variables _sc_*. Args: ul dl ul_bw dl_bw
# (raw report values). Nothing is invented: the band is set only when the DL
# frequency selects exactly one band; otherwise _sc_cand lists the candidates.
b535_scell_fields() {
	_sc_cand=$(b535_band_candidates "$2")
	case "$_sc_cand" in ''|*,*) _sc_band= ;; *) _sc_band=$_sc_cand ;; esac
	_sc_dlmhz=$(b535_rf_mhz "$2")
	_sc_earfcn=$(b535_earfcn_from_rf100k "$_sc_band" "$2")
	_sc_ulmhz=$(b535_ul_mhz "$_sc_band" "$1")
	_sc_dlbw=$(b535_bw_mhz "$4")
	_sc_ulbw=$(b535_ul_bw_mhz "$_sc_band" "$1" "$3")
}

# h112_radio text on stdin -> "idx ul dl ul_bw dl_bw mimo" per SCell line
b535_scell_rows() {
	sed -n 's/^scell\([0-3]\) ul=\([0-9][0-9]*\) dl=\([0-9][0-9]*\) ul_bw=\([0-9][0-9]*\) dl_bw=\([0-9][0-9]*\) mimo=\([0-9][0-9]*\)$/\1 \2 \3 \4 \5 \6/p'
}
