#!/bin/bash
# Stress test: compare ./code against ./oracle on generated inputs.
cd "$(dirname "$0")/.." || exit 1
mkdir -p test/tmp
fail=0

run_case() {
  local seed=$1 n=$2 mode=$3
  python3 test/gen.py "$seed" "$n" "$mode" > test/tmp/in.txt
  rm -f data.db
  ./code < test/tmp/in.txt > test/tmp/out_code.txt
  ./test/oracle < test/tmp/in.txt > test/tmp/out_oracle.txt
  if ! cmp -s test/tmp/out_code.txt test/tmp/out_oracle.txt; then
    echo "FAIL seed=$seed n=$n mode=$mode"
    diff test/tmp/out_code.txt test/tmp/out_oracle.txt | head -10
    fail=1
  else
    echo "ok   seed=$seed n=$n mode=$mode"
  fi
}

run_multirun() {
  local seed=$1 n=$2 mode=$3
  python3 test/gen.py "$seed" "$n" "$mode" > test/tmp/in_full.txt
  local total
  total=$(wc -l < test/tmp/in_full.txt)
  local split=$(( (total - 1) / 2 ))
  { head -1 test/tmp/in_full.txt; head -n $((split + 1)) test/tmp/in_full.txt | tail -n "$split"; } > test/tmp/in_a.txt
  { head -1 test/tmp/in_full.txt; tail -n $((total - split - 1)) test/tmp/in_full.txt; } > test/tmp/in_b.txt
  # fix counts in the split files
  echo "$split" | cat - <(tail -n +2 test/tmp/in_a.txt) > test/tmp/in_a2.txt
  echo "$((total - split - 1))" | cat - <(tail -n +2 test/tmp/in_b.txt) > test/tmp/in_b2.txt
  rm -f data.db
  ./code < test/tmp/in_a2.txt > test/tmp/out_code.txt
  ./code < test/tmp/in_b2.txt >> test/tmp/out_code.txt
  ./test/oracle < test/tmp/in_full.txt > test/tmp/out_oracle.txt
  if ! cmp -s test/tmp/out_code.txt test/tmp/out_oracle.txt; then
    echo "FAIL multirun seed=$seed n=$n mode=$mode"
    diff test/tmp/out_code.txt test/tmp/out_oracle.txt | head -10
    fail=1
  else
    echo "ok   multirun seed=$seed n=$n mode=$mode"
  fi
}

run_case 1 2000 mixed
run_case 2 5000 mixed
run_case 3 2000 seq
run_case 4 2000 dup
run_case 5 2000 prefix
run_case 6 2000 long
run_case 7 20000 mixed
run_case 8 20000 seq
run_case 9 20000 dup
run_case 10 20000 prefix
run_multirun 11 6000 mixed
run_multirun 12 6000 seq

rm -f data.db
exit $fail
