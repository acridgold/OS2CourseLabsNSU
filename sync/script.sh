#!/usr/bin/env bash
# bench.sh - прогоняет ./queue-threads с параметрами из п. 2.ii и складывает таблицу в CSV.
#
# Каждый запуск передаёт ровно TOTAL (=1 000 000) элементов от писателя к читателю и замеряет время.
# Варьируется:
#   1) вместимость очереди: 1000 / 10000 / 100000 / 1000000
#   2) привязка к CPU: читатель и писатель на одном CPU (1/1) или на разных ядрах (1/0)
#   3) sched_yield() перед созданием второго потока: есть (Да) / убран (Нет)
#   4) задержка писателя: нет / usleep(1) после каждых 1000 записей
#
# Переменные окружения (все необязательные):
#   TOTAL=1000000     сколько элементов передавать за один запуск
#   REPEATS=1         сколько раз повторять каждую строку таблицы
#   READER_CPU=1      CPU читателя; писатель на «разных» берёт CPU другого физического ядра (обычно 0)
#   MECH=Спинлок      значение колонки «Механизм»
#   OUT=results.csv   итоговый файл (дописывается; удали его для чистого прогона)
#   LOGDIR=logs       сырой вывод каждого запуска
#   TIMEOUT=900       максимум секунд на один запуск
#   SEP=";" DEC=","   разделитель полей и десятичный знак (по умолчанию как в русском Excel/LibreOffice);
#                     для обычного CSV: SEP=, DEC=.
#
# Внимание: запуск «1000, один CPU» длится около минуты - это нормально (см. A и G в таблице).

set -u
cd "$(dirname "$0")"

TOTAL=${TOTAL:-1000000}
REPEATS=${REPEATS:-1}
READER_CPU=${READER_CPU:-1}
MECH=${MECH:-Спинлок}
OUT=${OUT:-results.csv}
LOGDIR=${LOGDIR:-logs}
TIMEOUT=${TIMEOUT:-900}
SEP=${SEP:-";"}
DEC=${DEC:-","}
BIN=./queue-threads-run

# ---------- сборка ----------
echo ">> make"
make || { echo "make failed" >&2; exit 1; }
[[ -x $BIN ]] || { echo "$BIN не найден после make" >&2; exit 1; }
mkdir -p "$LOGDIR"

# ---------- топология: CPU «на другом физическом ядре» ----------
CPUS=()
declare -A CORE_OF
if command -v lscpu >/dev/null 2>&1; then
	while IFS=, read -r cpu core sock; do
		[[ $cpu =~ ^[0-9]+$ ]] || continue
		CPUS+=("$cpu")
		CORE_OF[$cpu]="$sock:$core"
	done < <(lscpu -p=CPU,CORE,SOCKET 2>/dev/null)
fi
if [[ ${#CPUS[@]} -eq 0 ]]; then
	n=$(nproc --all)
	for ((i = 0; i < n; i++)); do CPUS+=("$i"); CORE_OF[$i]="0:$i"; done
fi

A=$READER_CPU
[[ -n ${CORE_OF[$A]:-} ]] || A=${CPUS[0]}
OTHER=""
for c in "${CPUS[@]}"; do
	if [[ $c != "$A" && ${CORE_OF[$c]} != "${CORE_OF[$A]}" ]]; then OTHER=$c; break; fi
done
echo ">> читатель на CPU $A, «другое ядро» для писателя: ${OTHER:-нет (строки 1/0 будут пропущены)}"

# ---------- CSV ----------
fmt() { if [[ $DEC == "," ]]; then echo "${1//./,}"; else echo "$1"; fi; }
row() { local IFS="$SEP"; echo "$*"; }

if [[ ! -s $OUT ]]; then
	row "Механизм" "Вместимость" "CPU чит./пис." "Yield" "Задержка писателя" \
		"user" "system" "elapsed" "CPU" "A" "G" "W" "R" "Очередь во время работы" "OK" \
		"Запуск" "Среднее заполнение, %" "Доля времени пустой, %" "Доля времени полной, %" "Ошибок порядка" > "$OUT"
fi

run_one() {
	local size=$1 cpumode=$2 yield=$3 delay=$4 rep=$5
	local wcpu=$A
	if [[ $cpumode == diff ]]; then
		[[ -n $OTHER ]] || { echo "   (нет второго физического ядра - строка пропущена)"; return 0; }
		wcpu=$OTHER
	fi

	local log="$LOGDIR/q${size}_${A}-${wcpu}_y${yield}_d${delay}_run${rep}.log"
	timeout "$TIMEOUT" "$BIN" -q "$size" -r "$A" -w "$wcpu" -y "$yield" -d "$delay" -n "$TOTAL" > "$log" 2>&1

	local line
	line=$(grep '^RESULT ' "$log" | tail -n1)
	if [[ -z $line ]]; then
		echo "   !! нет строки RESULT в $log (таймаут или падение) - строка пропущена" >&2
		return 1
	fi

	local -A r=()
	local kv
	for kv in $line; do
		[[ $kv == *=* ]] && r[${kv%%=*}]=${kv#*=}
	done

	# CPU% как у утилиты time: (user+sys)/elapsed*100;
	# метка «очередь во время работы»: 0 / N (полная) / «0 или N» / «-» (промежуточные значения)
	local derived cpu_pct qstate fill empty_pct full_pct
	derived=$(awk -v w="${r[wall]}" -v u="${r[user]}" -v s="${r[sys]}" \
		-v sm="${r[samples]}" -v ne="${r[q_empty]}" -v nf="${r[q_full]}" -v n="$size" -v af="${r[avg_fill]}" 'BEGIN {
		cpu = (u + s) / w * 100
		mid = sm - ne - nf
		if (sm == 0) st = "-"
		else if (mid * 100 / sm <= 10) {
			if (ne > 0 && nf > 0) st = "0 или " n
			else if (ne > 0) st = "0"
			else st = n
		} else st = "-"
		printf "%.0f|%s|%.1f|%.1f|%.1f\n", cpu, st, (sm ? af / n * 100 : 0), (sm ? ne * 100 / sm : 0), (sm ? nf * 100 / sm : 0)
	}')
	IFS='|' read -r cpu_pct qstate fill empty_pct full_pct <<< "$derived"

	local delay_txt="Нет" yield_txt="Да" ok_txt="да"
	[[ $delay != 0 ]] && delay_txt="каждые $delay записей 1мкс"
	[[ $yield == 0 ]] && yield_txt="Нет"
	[[ ${r[ok]} == 1 ]] || ok_txt="НЕТ"

	row "$MECH" "$size" "$A/$wcpu" "$yield_txt" "$delay_txt" \
		"$(fmt "${r[user]}")" "$(fmt "${r[sys]}")" "$(fmt "${r[wall]}")" "$cpu_pct" \
		"${r[add_attempts]}" "${r[get_attempts]}" "${r[add_count]}" "${r[get_count]}" "$qstate" "$ok_txt" \
		"$rep" "$(fmt "$fill")" "$(fmt "$empty_pct")" "$(fmt "$full_pct")" "${r[errors]}" >> "$OUT"

	printf "   elapsed=%ss user=%s sys=%s CPU=%s%% A=%s G=%s W=%s R=%s очередь: %s OK=%s\n" \
		"${r[wall]}" "${r[user]}" "${r[sys]}" "$cpu_pct" "${r[add_attempts]}" "${r[get_attempts]}" \
		"${r[add_count]}" "${r[get_count]}" "$qstate" "$ok_txt"
}

# ---------- таблица: те же строки, что в отчёте ----------
# формат: "вместимость режим_CPU yield"
SPECS=(
	"1000 same 1"
	"10000 same 1"
	"100000 same 1"
	"1000000 same 1"
	"1000 diff 1"
	"1000 same 0"
)
DELAYS=(0 1000)   # без задержки писателя / usleep(1) после каждых 1000 записей

total_runs=$(( ${#SPECS[@]} * ${#DELAYS[@]} * REPEATS ))
n=0
for delay in "${DELAYS[@]}"; do
	for spec in "${SPECS[@]}"; do
		read -r size cpumode yield <<< "$spec"
		for ((rep = 1; rep <= REPEATS; rep++)); do
			n=$((n + 1))
			echo "[$n/$total_runs] вместимость=$size cpu=$cpumode yield=$yield задержка_писателя=$delay повтор=$rep"
			run_one "$size" "$cpumode" "$yield" "$delay" "$rep"
		done
	done
done

echo ">> готово: $OUT ($(($(wc -l < "$OUT") - 1)) строк), сырые логи в $LOGDIR/"