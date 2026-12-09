# b535-modem: modem requests over /proc/b535_modemctl (ltev41ro >= v45).
# busybox ash. Verified message formats: see b535-wwan/MODEMCTL.md.
# Every function leaves the raw reply hex in $B5_HX.
B5_CTL=/proc/b535_modemctl
B5_Q=/sys/module/ltev41ro/parameters
B5_CACHE=/tmp/b535-modem
B5_AT=65549   # WUEPS_PID_AT (A-core AT agent): replies are addressed here

b5_le32() { printf '%02x%02x%02x%02x' $(($1&255)) $(($1>>8&255)) $(($1>>16&255)) $(($1>>24&255)); }
b5_le16() { printf '%02x%02x' $(($1&255)) $(($1>>8&255)); }
# hex LE at hex offset $2 (bytes*2), $3 bytes -> decimal (unsigned)
b5_u() { _v=; _j=$(( $2 - 1 )); while [ $_j -ge 0 ]; do _v=$_v${B5_HX:$(( $1 + _j*2 )):2}; _j=$((_j-1)); done; echo $((0x${_v:-0})); }
b5_s16() { _x=$(b5_u $1 2); [ $_x -ge 32768 ] && _x=$((_x-65536)); echo $_x; }
b5_hexstr() { printf '%s' "$1" | hexdump -v -e '1/1 "%02x"'; }
b5_pad() { _p=$1; while [ ${#_p} -lt $2 ]; do _p=${_p}00; done; echo "$_p"; }

# b5_xact <to-pid> <msg> <reply-msg-hex> <payload-hex> [sender] [timeout-ms]
# CTRL env: control block placed after msg id (default TAF_MMA_CTRL for AT client 0).
b5_xact() {
	[ -w "$B5_CTL" ] || { echo "modemctl: $B5_CTL missing" >&2; return 2; }
	_ctrl=${CTRL-$(b5_le32 $B5_AT)0000fa00}
	_body="$(b5_le32 $(($2)))$_ctrl$4"
	_hex="$(b5_le32 0)$(b5_le32 ${5:-152})$(b5_le32 0)$(b5_le32 $1)$(b5_le32 $((${#_body}/2)))$_body"
	B5_HX=
	# one channel for everyone (page polling, watchdog, proto, CLI): without this lock a
	# caller can read another caller's reply (that once wrote a garbage SYSCFG = no bands)
	{
		flock 9 || return 1   # busybox flock: no -w; every xact has its own kernel timeout
		echo "xact $1 $B5_AT $3 ${6:-4000} $_hex" > "$B5_CTL" 2>/dev/null || return 1
		B5_HX=$(sed -n 2p "$B5_CTL" | awk '{print $3}')
	} 9>>/tmp/b535-xact.lock
	# the reply must be the message we asked for
	[ -n "$B5_HX" ] && [ "${B5_HX:40:8}" = "$(b5_le32 $((0x$3)))" ] || { B5_HX=; return 1; }
}
b5_mta() { CTRL=0000fa00 b5_xact 209 "$1" "$2" "$3" $B5_AT "${4:-4000}"; }

# ---- operator / SIM -------------------------------------------------------
b5_opname() {
	case "$1" in
		250-01) echo "МТС";; 250-02) echo "МегаФон";; 250-99|250-28) echo "Билайн";;
		250-20|250-39) echo "T2";; 250-11) echo "Yota";; 250-62) echo "Т-Мобайл";;
		250-35) echo "Мотив";; 250-32) echo "Win Mobile";; 250-34) echo "Крымтелеком";;
		250-27) echo "Летай";; 250-50) echo "СберМобайл";; 250-60) echo "Волна";;
		255-*) echo "Украина ${1#*-}";; 257-*) echo "Беларусь ${1#*-}";;
		"") echo "";; *) echo "$1";;
	esac
}
# PLMN of registered network (MMA COPS query 0x1067 -> 0x1068): "250-01"
b5_plmn() {   # rc 1 = not registered, rc 2 = query failed
	b5_xact 157 0x1067 1068 "" || return 2
	[ ${#B5_HX} -ge 72 ] || return 2
	_mcc=$(printf '%x' $(b5_u 56 4)); _mnc=$(printf '%x' $(b5_u 64 4) | tr -d f)
	[ "$_mcc" = 0 ] || [ "$_mcc" = fff ] && return 1   # fff = not registered
	[ ${#_mnc} -lt 2 ] && _mnc=0$_mnc
	echo "$_mcc-$_mnc"
}
# MSISDN from SIM (USIM EF 6F40 record 1, USIMM_READFILE 7)
b5_msisdn() {
	mkdir -p $B5_CACHE
	[ -s $B5_CACHE/msisdn ] && { cat $B5_CACHE/msisdn; return 0; }
	_p=$(b5_pad "$(b5_hexstr 3F007FFF6F40)" 120)
	CTRL= b5_xact 101 7 7 "0000000000000000$(b5_le32 12)${_p}0000000000000100" $B5_AT || return 1
	[ "$(b5_u 48 4)" = 0 ] || return 1          # ulResult
	_len=$(b5_u 212 2); [ "$_len" -ge 14 ] 2>/dev/null || return 1
	_rec=${B5_HX:224:$((_len*2))}; _a=$(( (_len-14)*2 ))
	_bl=$((0x${_rec:$_a:2})); _ton=${_rec:$((_a+2)):2}
	[ $_bl -ge 2 ] && [ $_bl -le 11 ] || { echo none > $B5_CACHE/msisdn; echo none; return 0; }
	_bcd=${_rec:$((_a+4)):$(( (_bl-1)*2 ))}; _num=; _i=0
	while [ $_i -lt ${#_bcd} ]; do _num=$_num${_bcd:$((_i+1)):1}${_bcd:$_i:1}; _i=$((_i+2)); done
	_num=$(echo "$_num" | tr -d 'fF')
	[ "$_ton" = 91 ] && _num=+$_num
	[ -n "$_num" ] || _num=none
	echo "$_num" > $B5_CACHE/msisdn; echo "$_num"
}

# ---- current bearer address (APS dynamic info 0x111 -> evt 0x917) ----------
# rc: 0 ip printed, 1 no bearer, 2 query failed (do not treat as "no bearer")
b5_ip() {
	b5_xact 308 0x111 1 01000000 || return 2
	[ "${B5_HX:48:8}" = 17090000 ] || return 2   # evt 0x917
	[ ${#B5_HX} -ge 96 ] || return 1                # short 0x917 = no context
	_n=$(b5_u 80 4); _i=0
	while [ $_i -lt $_n ] && [ $_i -lt 32 ]; do
		_o=$((88+608*_i))
		if [ "${B5_HX:$((_o+8)):2}" = 01 ]; then
			_w=${B5_HX:$((_o+248)):8}
			[ ${#_w} = 8 ] && [ "$_w" != 00000000 ] || return 1
			echo "$((0x${_w:0:2})).$((0x${_w:2:2})).$((0x${_w:4:2})).$((0x${_w:6:2}))"; return 0
		fi
		_i=$((_i+1))
	done
	return 1
}

# ---- APN (APS prim PDP 0x101 set / 0x102 get -> evt 0x903; auth 0x119) ----
b5_apn_get() {   # $1 cid (default 1): prints "cid= pdp= apn="
	_cid=${1:-1}; b5_xact 308 0x102 1 "" 152 5000 || return 1
	_n=$(b5_u 80 4); _i=0
	while [ $_i -lt $_n ] && [ $_i -lt 32 ]; do
		_o=$((88+312*_i))
		if [ $((0x${B5_HX:$_o:2})) = $_cid ]; then
			_al=$((0x${B5_HX:$((_o+56)):2})); _ah=${B5_HX:$((_o+58)):$((_al*2))}
			echo "cid=$_cid pdp=$((0x${B5_HX:$((_o+8)):2})) apn=$(printf "$(echo "$_ah" | sed 's/../\\x&/g')")"; return 0
		fi
		_i=$((_i+1))
	done
	echo "cid=$_cid pdp=0 apn="
}
# b5_apn_set <cid> <apn> [pdp 1=IP 2=IPV6 3=IPV4V6]. NOTE: modem then waits ~50 s on
# the A-core rfile service (NV flush) before answering anything else.
b5_apn_set() {
	_st=$(b5_pad "03000000 01$(printf %02x $1)$(printf %02x ${3:-3})00$(b5_pad "$(b5_hexstr "$2")" 200)" 320 | tr -d ' ')
	b5_xact 308 0x101 1 "$_st" 152 5000
}
# b5_auth_set <cid> <auth 0 none,1 PAP,2 CHAP> <user> <pass>
b5_auth_set() {
	_st="0d000000 01$(printf %02x $1)$(printf %02x $2)00 00000000000000 00$(b5_pad "$(b5_hexstr "$4")" 200)$(b5_pad "$(b5_hexstr "$3")" 200)"
	b5_xact 308 0x119 1 "$(echo $_st | tr -d " ")" 152 5000
}

# ---- bands (MMA SYSCFG query 0x1039 -> 0x103a, set 0x1006 -> 0x1007) ------
# LTE band mask (hex64, bit n-1 = Bn) lives at para hex 40..55 (low u32, high u32)
B5_LMASK_ALL=00000020880800c5
b5_syscfg_para() { b5_xact 157 0x1039 103a "" || return 1; echo "${B5_HX:72:104}"; }
b5_bands_get() {
	_pa=$(b5_syscfg_para) || return 1
	[ "${#_pa}" = 104 ] || return 1
	B5_HX=$_pa; _lo=$(b5_u 40 4); _hi=$(b5_u 48 4)
	printf 'mask=%08x%08x\n' $_hi $_lo
}
b5_bands_set() {   # $1 = hex64 mask (16 hex digits, high first); private _bs* vars
	_bsm=$(echo "$1" | tr 'A-F' 'a-f' | sed 's/^0x//')
	case "$_bsm" in *[!0-9a-f]*|"") echo "bad mask" >&2; return 1;; esac
	[ ${#_bsm} -le 16 ] || { echo "bad mask" >&2; return 1; }
	while [ ${#_bsm} -lt 16 ]; do _bsm=0$_bsm; done
	[ $(( 0x${_bsm:0:8} & ~0x${B5_LMASK_ALL:0:8} )) = 0 ] && [ $(( 0x${_bsm:8:8} & ~0x${B5_LMASK_ALL:8:8} )) = 0 ] ||
		{ echo "unsupported band" >&2; return 1; }
	[ "$_bsm" = 0000000000000000 ] && { echo "empty band set" >&2; return 1; }
	_bspa=$(b5_syscfg_para) || return 1
	[ ${#_bspa} = 104 ] || { echo "syscfg read failed" >&2; return 1; }
	_bsnew=${_bspa:0:40}$(b5_le32 $((0x${_bsm:8:8})))$(b5_le32 $((0x${_bsm:0:8})))${_bspa:56}
	b5_xact 157 0x1006 1007 "$_bsnew" 152 10000 || return 1
	[ ${#B5_HX} -ge 64 ] && [ "$(b5_u 56 4)" = 0 ] || return 1
	[ "$(b5_bands_get)" = "mask=$_bsm" ]
}

# ---- LTE frequency / cell lock (MTA M2M freqlock 0x38 set, 0x39 -> 0x1041) --
# set: {u8 enable, u8 mode(4=LTE), rsv[6], G[8] W[8] TD[8], L{u32 earfcn,u16 pci,u8 type 1 freq|2 cell,u8}}
# query cnf: {ctrl, u8 state[G,W,TD,L], G W TD[24], L{u32 earfcn,u16 pci,u8 type}}
b5_lock_get() {
	b5_mta 0x0039 1041 "" || return 1
	[ ${#B5_HX} -ge 126 ] || return 1
	_x=${B5_HX:62:2}; _en=$((0x${_x:-0})); _e=$(b5_u 112 4); _p=$(b5_u 120 2); _x=${B5_HX:124:2}; _t=$((0x${_x:-0}))
	[ $_en = 1 ] && [ $_t = 2 ] && { echo "lock=cell earfcn=$_e pci=$_p"; return 0; }
	[ $_en = 1 ] && [ $_t = 1 ] && { echo "lock=freq earfcn=$_e"; return 0; }
	[ $_en = 0 ] && { echo "lock=none"; return 0; }
	return 1   # unknown lock type/state
}
b5_lock_set() {   # <earfcn> [pci]
	_z=0000000000000000
	if [ -n "$2" ]; then _l="$(b5_le32 $1)$(b5_le16 $2)0200"; else _l="$(b5_le32 $1)00000100"; fi
	b5_mta 0x0038 1040 "0104000000000000$_z$_z$_z$_l" || return 1
	[ ${#B5_HX} -ge 64 ] && [ "$(b5_u 56 4)" = 0 ]
}
# apply a state printed by b5_lock_get and confirm it by reading it back
b5_lock_restore() {   # "lock=none" | "lock=freq earfcn=N" | "lock=cell earfcn=N pci=M"
	_lr_e=$(echo "$1" | sed -n 's/.*earfcn=\([0-9]*\).*/\1/p'); _lr_p=$(echo "$1" | sed -n 's/.*pci=\([0-9]*\).*/\1/p')
	_lr_i=0
	while [ $_lr_i -lt 3 ]; do
		case "$1" in
			lock=none) b5_lock_clear >/dev/null 2>&1 ;;
			*) b5_lock_set "$_lr_e" "$_lr_p" >/dev/null 2>&1 ;;
		esac
		[ "$(b5_lock_get 2>/dev/null)" = "$1" ] && return 0
		_lr_i=$((_lr_i+1)); sleep 1
	done
	return 1
}
b5_lock_clear() { b5_mta 0x0038 1040 "$(b5_pad "" 80)" || return 1; [ ${#B5_HX} -ge 64 ] && [ "$(b5_u 56 4)" = 0 ]; }

# ---- tower scan (MMA NET_SCAN 0x1062 -> 0x1063), ~5-20 s ------------------
# prints: earfcn= pci= band= rsrp= plmn= operator= tac= cell=
b5_scan() {
	# scan only bands the modem is allowed to use (others -> cause 8)
	_cm=$(b5_bands_get | sed 's/mask=//'); case "$_cm" in ????????????????) ;; *) _cm=$B5_LMASK_ALL;; esac
	[ "$_cm" = 0000000000000000 ] && _cm=$B5_LMASK_ALL
	_bl=$(b5_le32 $((0x${_cm:8:8})))$(b5_le32 $((0x${_cm:0:8})))
	b5_xact 157 0x1062 1063 "1400$(b5_le16 $((65536-125)))02000000$_bl" 152 30000 || return 1
	_res=$((0x${B5_HX:54:2})); _n=$((0x${B5_HX:58:2}))
	[ $_res = 0 ] || { echo "state=error cause=$((0x${B5_HX:56:2}))"; return 1; }
	_i=0
	while [ $_i -lt $_n ] && [ $_i -lt 20 ]; do
		_o=$((64+88*_i))
		_mcc=${B5_HX:$((_o+33)):1}${B5_HX:$((_o+35)):1}${B5_HX:$((_o+37)):1}
		_mnc=$(echo ${B5_HX:$((_o+41)):1}${B5_HX:$((_o+43)):1}${B5_HX:$((_o+45)):1} | tr -d f)
		_blo=$(b5_u $((_o+72)) 4); _bhi=$(b5_u $((_o+80)) 4); _b=0; _k=0
		while [ $_k -lt 64 ]; do
			if [ $_k -lt 32 ]; then [ $(( (_blo>>_k)&1 )) = 1 ] && { _b=$((_k+1)); break; }
			else [ $(( (_bhi>>(_k-32))&1 )) = 1 ] && { _b=$((_k+1)); break; }; fi
			_k=$((_k+1))
		done
		echo "earfcn=$(b5_u $_o 4) pci=$(b5_u $((_o+8)) 4) band=$_b rsrp=$(b5_s16 $((_o+52))) plmn=$_mcc-$_mnc operator=$(b5_opname $_mcc-$_mnc | tr ' ' _) tac=$(b5_u $((_o+28)) 2) cell=$(b5_u $((_o+64)) 4)"
		_i=$((_i+1))
	done
	echo "state=done count=$_n"
}

# ---- PDP activation (+CGACT: APS msg 1, {u8 state, pad3, u8 cid[32]} -> evt 0x911) --
b5_cgact() {   # <state 0|1> [cid=1]
	_c=$(b5_pad "$(b5_pad '' $(( ${2:-1} * 2 )))01" 64)
	b5_xact 308 1 1 "0$1000000$_c" 152 8000 || return 1
	[ "${B5_HX:48:8}" = 11090000 ] && [ ${#B5_HX} -ge 80 ] && [ "$(b5_u 72 4)" = 0 ]   # evt 0x911
}
# Print the cid1 IPv4; activate cid1 if the modem has no bearer (after a re-attach
# nobody on the A-core "dials" any more). Waits up to $1 s (default 40).
b5_ensure_ip() {
	_w=${1:-40}; _t=0; _act=0
	while :; do
		_ip=$(b5_ip); _rc=$?
		[ $_rc = 0 ] && [ -n "$_ip" ] && { echo "$_ip"; return 0; }
		# activate only on a confirmed "no bearer" (rc 1), never because a query failed
		if [ $_rc = 1 ] && { [ $_act = 0 ] || [ $((_t % 15)) = 0 ]; }; then b5_cgact 1 1 >/dev/null 2>&1; _act=1; fi
		[ $_t -ge $_w ] && return 1
		sleep 3; _t=$((_t+3))
	done
}
