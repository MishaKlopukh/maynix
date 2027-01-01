#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
make build/maynix64.img build/maynix32.img

{
  i=0
  while [ "$i" -lt 24 ]; do
    printf '/sbin/proccheck\nexit\n'
    sleep 0.05
    i=$((i + 1))
  done
  printf 'echo INIT-RESPAWN-64\nhalt\n'
} | ../build/mayn_soc_emu --cfg emu64.conf --max-cycles 500000000 \
      -B build/maynix64.img -c 0:build/stage1_64.bin > build/init64-test.log 2>&1
grep -q 'non-child wait rejected' build/init64-test.log
grep -q 'orphan child survived parent' build/init64-test.log
grep -q 'INIT-RESPAWN-64' build/init64-test.log
grep -q 'init: /etc/rc completed' build/init64-test.log
[ "$(grep -c 'orphan child survived parent' build/init64-test.log)" -eq 24 ]
[ "$(grep -c 'init: /etc/rc completed' build/init64-test.log)" -eq 1 ]
[ "$(grep -c 'init-rc-once' build/init64-test.log)" -eq 1 ]

printf '/sbin/proccheck\nexit\necho INIT-RESPAWN-32\nhalt\n' \
  | ../build/mayn32_soc_emu --cfg emu32.conf --max-cycles 100000000 \
      -B build/maynix32.img -c 0:build/stage1_32.bin > build/init32-test.log 2>&1
grep -q 'non-child wait rejected' build/init32-test.log
grep -q 'INIT-RESPAWN-32' build/init32-test.log

sed 's/N_CORES=4/N_CORES=1/' emu32.conf > build/emu32-1core.conf
printf '/sbin/proccheck\nexit\necho ORPHAN-RESPAWN-32\nhalt\n' \
  | ../build/mayn32_soc_emu --cfg build/emu32-1core.conf --max-cycles 100000000 \
      -B build/maynix32.img -c 0:build/stage1_32.bin > build/init32-1core-test.log 2>&1
grep -q 'non-child wait rejected' build/init32-1core-test.log
grep -q 'orphan child survived parent' build/init32-1core-test.log
grep -q 'ORPHAN-RESPAWN-32' build/init32-1core-test.log

printf 'init tests passed (64-bit SMP orphan stress, 32-bit SMP, 32-bit single-core)\n'
