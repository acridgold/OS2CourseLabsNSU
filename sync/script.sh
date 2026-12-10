#!/usr/bin/env bash
# bench.sh — автоматический запуск экспериментов и запись результатов в CSV.
#
# Механизм синхронизации определяется самой программой (поле mech= в RESULT),
# т.е. зависит от того, как собран queue-threads-run:
#   ./bench.sh                                   # как собирает ваш Makefile
#   MAKE_ARGS="CFLAGS+=-DUSE_MUTEX" OUT=mutex.csv ./bench.sh
# Если программа mech не вывела, берётся переменная MECH.

set -u
cd "$(dirname "$0")"

TOTAL=${TOTAL:-1000000}
REPEATS=${REPEATS:-1}
READER_CPU=${READER_CPU:-1}
MECH=${MECH:-Спинлок}
MAKE_ARGS=${MAKE_ARGS:-}
OUT=${OUT:-results.csv}
LOGDIR=${LOGDIR:-logs}
TIMEOUT=${TIMEOUT:-900}
SEP=${SEP:-";"}
DEC=${DEC:-","}

BIN=./queue-threads-run

# ---------- Сборка ----------
echo ">> make $MAKE_ARGS"
# shellcheck disable=SC2086
make $MAKE_ARGS || { echo "make failed" >&2; exit 1; }
[[ -x $BIN ]] || { echo "$BIN не найден после make" >&2; exit 1; }
mkdir -p "$LOGDIR"

# ---------- Определение CPU ----------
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
    for ((i=0; i<n; i++)); do
        CPUS+=("$i")
        CORE_OF[$i]="0:$i"
    done
fi

A=$READER_CPU
[[ -n ${CORE_OF[$A]:-} ]] || A=${CPUS[0]}

OTHER=""
for c in "${CPUS[@]}"; do
    if [[ $c != "$A" && ${CORE_OF[$c]} != "${CORE_OF[$A]}" ]]; then
        OTHER=$c
        break
    fi
done

echo ">> CPU читателя: $A"
echo ">> CPU писателя на другом физическом ядре: ${OTHER:-нет}"

# ---------- Форматирование CSV ----------
fmt() {
    if [[ $DEC == "," ]]; then
        echo "${1//./,}"
    else
        echo "$1"
    fi
}

row() {
    local IFS="$SEP"
    echo "$*"
}

if [[ ! -s $OUT ]]; then
    row "Механизм" "Вместимость" "CPU чит./пис." \
        "Yield" "Задержка писателя" \
        "user" "system" "elapsed" "CPU" \
        "A" "G" "W" "R" \
        "Очередь во время работы" "OK" > "$OUT"
fi

# ---------- Один эксперимент ----------
run_one() {
    local size=$1
    local cpumode=$2
    local yield=$3
    local delay=$4
    local rep=$5

    local wcpu=$A

    if [[ $cpumode == diff ]]; then
        if [[ -z $OTHER ]]; then
            echo "   (нет второго физического ядра — пропуск)"
            return 0
        fi
        wcpu=$OTHER
    fi

    local log="$LOGDIR/q${size}_${A}-${wcpu}_y${yield}_d${delay}_run${rep}.log"

    timeout "$TIMEOUT" "$BIN" \
        -q "$size" \
        -r "$A" \
        -w "$wcpu" \
        -y "$yield" \
        -d "$delay" \
        -n "$TOTAL" > "$log" 2>&1

    local line
    line=$(grep '^RESULT ' "$log" | tail -n1)

    if [[ -z $line ]]; then
        echo "   !! нет RESULT в $log (таймаут или ошибка)" >&2
        return 1
    fi

    # Разбираем RESULT
    local -A r=()
    local kv

    for kv in $line; do
        [[ $kv == *=* ]] && r[${kv%%=*}]=${kv#*=}
    done

    # Проверяем обязательные поля
    local key
    for key in wall user sys add_attempts get_attempts \
               add_count get_count ok; do
        if [[ -z ${r[$key]:-} ]]; then
            echo "   !! отсутствует поле $key в RESULT: $log" >&2
            return 1
        fi
    done

    local mech=${r[mech]:-$MECH}

    # ---------- CPU ----------
    local cpu_pct
    cpu_pct=$(awk \
        -v w="${r[wall]}" \
        -v u="${r[user]}" \
        -v s="${r[sys]}" \
        'BEGIN {
            if (w > 0)
                printf "%.0f", (u+s)/w*100
            else
                print 0
        }')

    # ---------- Заполненность очереди ----------
    # Берётся из полей samples, q_empty, q_full, avg_fill (их печатает qmonitor).
    # Если мониторинг выключен (-s 0), в таблице будет "—".

    local qstate="—"

    if [[ ${r[samples]:-0} -gt 0 ]]; then
        local sm=${r[samples]}
        local ne=${r[q_empty]:-0}
        local nf=${r[q_full]:-0}
        local af=${r[avg_fill]:-0}

        local mid=$((sm - ne - nf))

        if (( mid == 0 )); then
            if (( ne > 0 && nf > 0 )); then
                qstate="0 или $size"
            elif (( ne > 0 )); then
                qstate="0"
            elif (( nf > 0 )); then
                qstate="$size"
            fi
        else
            local fill_pct
            fill_pct=$(awk -v a="$af" -v n="$size" \
                'BEGIN { printf "%.1f", a/n*100 }')
            qstate="частично (${fill_pct}%)"
        fi
    fi

    # ---------- Текстовые параметры ----------
    local delay_txt="Нет"
    local yield_txt="Да"
    local ok_txt="да"

    if (( delay > 0 )); then
        delay_txt="каждые $delay записей 1мкс"
    fi

    if (( yield == 0 )); then
        yield_txt="Нет"
    fi

    if [[ ${r[ok]} != 1 ]]; then
        ok_txt="НЕТ"
    fi

    # ---------- Запись ровно 15 столбцов ----------
    row "$mech" "$size" "$A/$wcpu" \
        "$yield_txt" "$delay_txt" \
        "$(fmt "${r[user]}")" \
        "$(fmt "${r[sys]}")" \
        "$(fmt "${r[wall]}")" \
        "$cpu_pct" \
        "${r[add_attempts]}" \
        "${r[get_attempts]}" \
        "${r[add_count]}" \
        "${r[get_count]}" \
        "$qstate" \
        "$ok_txt" >> "$OUT"

    printf "   [%s] elapsed=%s user=%s sys=%s CPU=%s%% " \
        "$mech" "${r[wall]}" "${r[user]}" "${r[sys]}" "$cpu_pct"

    printf "A=%s G=%s W=%s R=%s queue=%s OK=%s\n" \
        "${r[add_attempts]}" \
        "${r[get_attempts]}" \
        "${r[add_count]}" \
        "${r[get_count]}" \
        "$qstate" "$ok_txt"
}

# ---------- Наборы экспериментов ----------
SPECS=(
    "1000 same 1"
    "10000 same 1"
    "100000 same 1"
    "1000000 same 1"
    "1000 diff 1"
    "1000 same 0"
)

# 0 — без задержки
# 1000 — usleep(1) после каждых 1000 записей
DELAYS=(0 1000)

total_runs=$(( ${#SPECS[@]} * ${#DELAYS[@]} * REPEATS ))
n=0

for delay in "${DELAYS[@]}"; do
    for spec in "${SPECS[@]}"; do
        read -r size cpumode yield <<< "$spec"

        for ((rep=1; rep<=REPEATS; rep++)); do
            n=$((n+1))

            echo "[$n/$total_runs] size=$size CPU=$cpumode yield=$yield delay=$delay"

            run_one "$size" "$cpumode" "$yield" "$delay" "$rep"
        done
    done
done

echo ">> Готово: $OUT"
echo ">> Строк в таблице: $(($(wc -l < "$OUT") - 1))"
echo ">> Логи: $LOGDIR/"