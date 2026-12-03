#!/bin/bash
# Использование: ./run_stats.sh [секунд_на_прогон]   (по умолчанию 10)
SECS=${1:-10}
OUT=stats.csv

make || exit 1

echo "Механизм;Длина списка;User;System;Elapsed;CPU;Итер. возр.;Итер. убыв.;Итер. равн.;Перест. 1;Перест. 2;Перест. 3;OK" > $OUT

for bin in list-stats-spin list-stats-mutex list-stats-rw; do
	for len in 100 1000 10000 100000; do
		echo "run $bin len=$len ..." >&2
		./$bin $len $SECS | sed 's/\./,/g' | tee -a $OUT
	done
done

echo "готово: $OUT" >&2