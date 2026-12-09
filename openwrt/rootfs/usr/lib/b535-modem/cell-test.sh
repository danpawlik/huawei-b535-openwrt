# Cell comparison. Test locks are temporary and never written to UCI.

cell_candidates() {
	awk -v own="$1" '
		{
			delete row
			for (i = 1; i <= NF; i++) {
				split($i, part, "=")
				row[part[1]] = part[2]
			}
			if (row["state"] == "done") done = 1
			if (row["earfcn"] !~ /^[0-9]+$/ || row["earfcn"] > 262143 ||
			    row["pci"] !~ /^[0-9]+$/ || row["pci"] > 503)
				next
			key = (row["earfcn"] + 0) " " (row["pci"] + 0)
			if (row["plmn"] != own) {
				foreign[key] = 1
				next
			}
			if (!(key in known)) order[++n] = key
			known[key] = row["band"] + 0
		}
		END {
			if (!done) exit 1
			for (i = 1; i <= n; i++)
				if (!(order[i] in foreign))
					print order[i], known[order[i]]
		}
	' "$2"
}

cell_own_selection() {
	local carrier
	carrier=$(b5_plmn 2>/dev/null) || return 1
	cell_candidates "$carrier" "$B5_CACHE/scan" | awk -v channel="$1" -v pci="$2" '
		$1 == channel && $2 == pci { found = 1 }
		END { exit !found }
	'
}

cell_wait_operator() {
	local remaining="$2"
	while [ "$remaining" -gt 0 ]; do
		[ "$(b5_plmn 2>/dev/null)" = "$1" ] && return 0
		sleep 2
		remaining=$((remaining - 2))
	done
	return 1
}

cell_confirmation() {
	local wanted="lock=cell earfcn=$1 pci=$2" band dl
	[ "$(b5_lock_get 2>/dev/null)" = "$wanted" ] &&
		[ "$(b5_plmn 2>/dev/null)" = "$3" ] || return 1
	band=$(cat "$B5_Q/h112_band" 2>/dev/null)
	dl=$(cat "$B5_Q/h112_dl_freq" 2>/dev/null)
	if [ "${band:-0}" -gt 0 ] && [ "${dl:-0}" -gt 0 ]; then
		camped_on "$1" || return 1
		echo radio
	else
		echo lock
	fi
}

cell_refresh_address() {
	local address current metric
	address=$(b5_ensure_ip "$1") || return 1
	current=$(ip -4 -o addr show dev wwan0 | awk 'NR == 1 {sub(/\/.*/, "", $4); print $4}')
	[ "$address" = "$current" ] && return 0
	metric=$(uci_get metric)
	(
		. /lib/netifd/netifd-proto.sh
		proto_init_update wwan0 1
		proto_add_ipv4_address "$address" 32
		proto_add_ipv4_route 0.0.0.0 0 '' '' "${metric:-50}"
		proto_send_update lte
	)
}

cell_data_fault() {
	local state
	state=$(head -n 1 /proc/b535_wwan 2>/dev/null)
	case "$state" in
		*' fault=0 '*) return 1 ;;
		*' fault='*) return 0 ;;
		*) return 1 ;;
	esac
}

# Allow the modem to acknowledge a single request before doing anything else.
cell_change_lock() {
	local wanted="$1" channel pci delay
	[ "$(b5_lock_get 2>/dev/null)" != "$wanted" ] || return 0
	case "$wanted" in
		lock=none) b5_lock_clear >/dev/null 2>&1 ;;
		'lock=cell '*) channel=${wanted#*earfcn=}; pci=${channel#* pci=}
			b5_lock_set "${channel%% *}" "$pci" >/dev/null 2>&1 ;;
		'lock=freq '*) b5_lock_set "${wanted##*earfcn=}" '' >/dev/null 2>&1 ;;
		*) return 1 ;;
	esac
	# Even a lost acknowledgement can mean the modem accepted the command.
	for delay in 1 2 3; do
		sleep 5
		[ "$(b5_lock_get 2>/dev/null)" = "$wanted" ] && return 0
	done
	return 1
}

# Match consecutive observations, including the bearer address. A transition or
# missing observation resets the window. "lock" alone cannot prove the PCI.
cell_wait_stable() {
	local own="$1" needed="$2" freq="$3" pci="$4" streak=0 last= addr proof key attempt=0
	while [ "$attempt" -lt 10 ]; do
		cell_data_fault && return 1
		proof=
		if [ "$(cat /sys/class/net/wwan0/carrier 2>/dev/null)" = 1 ]; then
			if [ -n "$freq" ]; then
				proof=$(cell_confirmation "$freq" "$pci" "$own") || proof=
			elif [ "$(b5_plmn 2>/dev/null)" = "$own" ] && [ "$(b5_lock_get 2>/dev/null)" = lock=none ]; then
				proof=auto
			fi
		fi
		addr=$(ip -4 -o addr show dev wwan0 2>/dev/null | awk 'NR==1 {print $4}')
		if [ -n "$proof" ] && [ -n "$addr" ]; then
			key="$proof $addr"
			if [ "$key" = "$last" ]; then streak=$((streak + 1)); else last="$key"; streak=1; fi
			if [ "$streak" -ge "$needed" ]; then echo "$proof"; return 0; fi
		else
			last=; streak=0
		fi
		attempt=$((attempt + 1))
		[ "$attempt" -ge 10 ] || sleep 5
	done
	return 1
}

cell_progress() {
	printf '%s\n' "$*" > "$B5_CACHE/cell-test.progress.tmp" &&
		mv -f "$B5_CACHE/cell-test.progress.tmp" "$B5_CACHE/cell-test.progress"
}

cell_restore() {
	local rc="$1"
	trap - EXIT HUP INT TERM
	if [ "$rank_changed" = 1 ]; then
		cell_progress 'phase=restore'
		if ! cell_change_lock lock=none ||
		   ! cell_wait_operator "$rank_own" 24 ||
		   { [ "$rank_original" != lock=none ] && ! cell_change_lock "$rank_original"; }; then
			echo 'Не удалось восстановить исходную привязку LTE.'
			rc=1
		elif cell_data_fault; then
			echo 'Привязка восстановлена. Драйвер остановил канал LTE, требуется холодный запуск роутера.'
			rc=1
		elif ! cell_wait_operator "$rank_own" 24 || ! cell_refresh_address 18; then
			echo 'Привязка восстановлена, но соединение LTE ещё не поднялось.'
			rc=1
		fi
	fi
	if [ "$rc" = 0 ]; then printf 'operator=%s\n' "$rank_own"; fi
	[ -z "$rank_dir" ] || rm -rf "$rank_dir"
	rm -f "$B5_CACHE/cell-test.progress"
	exit "$rc"
}

cell_rank() {
	local rank_own rank_original rank_dir rank_changed=0 current_freq current_pci current_band current_key= current_result dl replies
	local freq pci band index=0 total wanted result status meter proof final_proof rank_probes scan_source=fresh
	status=$(ubus call network.interface.lte status 2>/dev/null) || return 1
	[ "$(jsonfilter -s "$status" -e '@.up')" = true ] &&
	[ "$(jsonfilter -s "$status" -e '@.l3_device')" = wwan0 ] ||
		{ echo 'Для сравнения нужно рабочее LTE-подключение.'; return 1; }
	if cell_data_fault; then
		echo 'Драйвер LTE остановил передачу данных. Требуется холодный запуск роутера.'
		return 1
	fi
	command -v curl >/dev/null || { echo 'Для сравнения нужен curl.'; return 1; }
	rank_own=$(b5_plmn 2>/dev/null) || { echo 'Оператор LTE не определён.'; return 1; }
	printf '%s\n' "$rank_own" | grep -Eq '^[0-9]{3}-[0-9]{2,3}$' || return 1
	rank_original=$(b5_lock_get) || { echo 'Не удалось прочитать исходную привязку.'; return 1; }
	rank_dir=$(mktemp -d "$B5_CACHE/cell-test.XXXXXX") || return 1
	trap 'cell_restore $?' EXIT
	trap 'exit 1' HUP INT TERM
	rank_probes=$(/usr/libexec/b535-lte-speed --prepare-cell-check)
	[ -n "$(jsonfilter -s "$rank_probes" -e '@.latency.probes[0].url')" ] ||
		{ echo 'Яндекс недоступен через текущее LTE-подключение. Соты не переключались.'; exit 1; }
	# Measure the existing bearer before any scan or lock change. An EARFCN
	# identifies a frequency; by itself it cannot identify the serving PCI.
	current_band=$(cat "$B5_Q/h112_band" 2>/dev/null)
	dl=$(cat "$B5_Q/h112_dl_freq" 2>/dev/null)
	current_freq=$(b535_earfcn_from_rf100k "$current_band" "$dl")
	current_pci=
	case "$rank_original" in
		"lock=cell earfcn=$current_freq pci="*) current_pci=${rank_original##* pci=} ;;
	esac
	cell_progress "phase=current earfcn=${current_freq:--} pci=${current_pci:--} band=${current_band:-0}"
	meter=$(B535_CELL_PROBES="$rank_probes" /usr/libexec/b535-lte-speed --cell-check)
	current_result=measured
	replies=$(jsonfilter -s "$meter" -e '@.latency_success' 2>/dev/null)
	[ -n "$meter" ] || meter='{}'
	if [ "$(b5_plmn 2>/dev/null)" != "$rank_own" ] ||
	   { [ -n "$current_freq" ] && ! camped_on "$current_freq"; } ||
	   { [ -n "$current_pci" ] && [ "$(b5_lock_get)" != "$rank_original" ]; }; then
		current_result=unavailable
		meter='{"error":"cell_changed"}'
	elif [ -n "$current_pci" ] && [ "${replies:-0}" -gt 0 ] 2>/dev/null; then
		current_key="$current_freq $current_pci"
	fi
	printf 'earfcn=%s pci=%s band=%s current=1 result=%s\t%s\n' "${current_freq:--}" "${current_pci:--}" "${current_band:-0}" "$current_result" "$meter"
	cell_data_fault && { echo 'Драйвер LTE остановил передачу во время проверки текущего подключения.'; exit 1; }
	cell_progress 'phase=scan'
	if [ "$rank_original" != lock=none ]; then
		rank_changed=1
		cell_change_lock lock=none && cell_wait_operator "$rank_own" 24 && cell_refresh_address 9 &&
			cell_wait_stable "$rank_own" 3 '' '' >/dev/null ||
			{ echo 'Не удалось снять исходную привязку для полного поиска.'; exit 1; }
	fi
	if ! b5_scan > "$rank_dir/scan"; then
		cp "$B5_CACHE/scan" "$rank_dir/scan" 2>/dev/null ||
			{ echo 'Поиск сот не завершился и сохранённого списка нет.'; exit 1; }
		scan_source=cached
	fi
	cell_candidates "$rank_own" "$rank_dir/scan" > "$rank_dir/candidates" || exit 1
	if [ -n "$current_key" ]; then
		awk -v key="$current_key" '($1 " " $2) != key' "$rank_dir/candidates" > "$rank_dir/remaining" &&
			mv "$rank_dir/remaining" "$rank_dir/candidates" || exit 1
	fi
	total=$(wc -l < "$rank_dir/candidates" | tr -d ' ')
	if [ "$total" -eq 0 ] && [ -z "$current_key" ]; then
		echo 'Других однозначно определённых сот своего оператора не найдено.'
		exit 0
	fi
	if [ "$scan_source" = fresh ]; then
		cp "$rank_dir/scan" "$B5_CACHE/scan.new" && mv -f "$B5_CACHE/scan.new" "$B5_CACHE/scan" || exit 1
	fi
	printf 'scan=%s\n' "$scan_source"
	awk '{print "candidate=1 earfcn=" $1 " pci=" $2 " band=" $3}' "$rank_dir/candidates"

	while read -r freq pci band; do
		cell_data_fault && exit 1
		index=$((index + 1))
		cell_progress "phase=cell step=return index=$index total=$total earfcn=$freq pci=$pci"
		rank_changed=1
		if ! cell_change_lock lock=none || ! cell_wait_operator "$rank_own" 18 ||
		   ! cell_refresh_address 9 || ! cell_wait_stable "$rank_own" 3 '' '' >/dev/null; then
			echo 'Исходное подключение не стабилизировалось между сотами. Сравнение остановлено.'
			exit 1
		fi
		wanted="lock=cell earfcn=$freq pci=$pci"
		result=unavailable
		cell_progress "phase=cell step=settle index=$index total=$total earfcn=$freq pci=$pci"
		if cell_change_lock "$wanted" && cell_wait_operator "$rank_own" 18 &&
		   cell_refresh_address 9 && proof=$(cell_wait_stable "$rank_own" 4 "$freq" "$pci"); then
			result=measured
		fi
		cell_data_fault && { echo 'Драйвер LTE остановил передачу при смене соты.'; exit 1; }
		if [ "$result" = measured ]; then
			cell_progress "phase=cell step=measure index=$index total=$total earfcn=$freq pci=$pci"
			meter=$(B535_CELL_PROBES="$rank_probes" /usr/libexec/b535-lte-speed --cell-check)
			cell_data_fault && { echo 'Драйвер LTE остановил передачу во время замера.'; exit 1; }
			if final_proof=$(cell_confirmation "$freq" "$pci" "$rank_own") && [ "$final_proof" = "$proof" ]; then
				[ -n "$meter" ] || meter='{}'
				printf 'earfcn=%s pci=%s band=%s result=%s proof=%s\t%s\n' "$freq" "$pci" "$band" "$result" "$proof" "$meter"
			else
				printf 'earfcn=%s pci=%s band=%s result=unavailable\t{"error":"cell_changed"}\n' "$freq" "$pci" "$band"
			fi
		else
			printf 'earfcn=%s pci=%s band=%s result=unavailable\t{"error":"unstable_cell"}\n' "$freq" "$pci" "$band"
		fi
	done < "$rank_dir/candidates"
	exit 0
}
