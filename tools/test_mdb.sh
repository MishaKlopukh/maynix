#!/bin/bash
# Real disk-boot tests: native syscalls, software breakpoints and CPU stepping.
set -euo pipefail
cd "$(dirname "$0")/.."
cat > build/mdb-commands.txt <<'COMMANDS'
printf '%s\n' '#include <unistd.h>' '#include <stdio.h>' 'int fib(int n) { if (n < 2) return n; return fib(n-1)+fib(n-2); }' 'int main(void) {' ' int fd = open("/tmp/native-proof", 13);' ' if (fd < 0) return 90;' ' write(fd, "native-file-ok\n", 15); close(fd);' ' puts("mdb-program-ok\n"); return fib(10)-13;' '}' > /tmp/mdbtest.c
cc /tmp/mdbtest.c -o /tmp/mdbtest
mdb /tmp/mdbtest
b +68
bl
c
r
s 4
x sp 2
u +64 3
c
cat /tmp/native-proof
mdb /tmp/mdbtest
s 10000
cat /tmp/native-proof
printf '%s\n' 'main:' '    JMP main' > /tmp/loop.s
as /tmp/loop.s -o /tmp/loop
mdb /tmp/loop
s 10
b +0
c
c
q
printf '%s\n' 'main:' '    1 ~> 0x10' '    1 ~> 0x11' '    #0x15 ~> RC' '    #0x12 ~> RA' '    RET' > /tmp/status.s
as /tmp/status.s -o /tmp/status
mdb /tmp/status
s 20
printf '%s\n' 'main:' '    5 ~> 0xE' '    0x86000000 ~> 0xF' '    85 ~> 0xEA0' '    2 ~> 0xEA1' '    #0xEA6 ~> RA' '    0 ~> 0xF' '    RET' > /tmp/portal.s
as /tmp/portal.s -o /tmp/portal
mdb /tmp/portal
s 20
printf '%s\n' 'main:' '    #-1 ~> RA' '    RET' > /tmp/fault.s
as /tmp/fault.s -o /tmp/fault
mdb /tmp/fault
s
q
mdb /tmp/missing
mdb /etc/hostname
echo mdb-shell-returned
halt
COMMANDS
for bits in 32 64; do
    emulator=../build/mayn_soc_emu
    memory=16777216
    if [ "$bits" = 32 ]; then emulator=../build/mayn32_soc_emu; memory=2097152; fi
    cp "build/maynix${bits}.img" "build/mdb${bits}-test.img"
    "$emulator" -n 4 --max-cycles 500000000 -s "$memory" \
        -B "build/mdb${bits}-test.img" -c "0:build/stage1_${bits}.bin" \
        < build/mdb-commands.txt > "build/mdb${bits}-test.log" 2>&1
    log="build/mdb${bits}-test.log"
    for expected in "mdb: native MAYN${bits}" 'hit breakpoint' 'mdb-program-ok' \
        'native-file-ok' 'exited: 42' 'exited: 130' 'exited: 2' \
        'stopped on fault' 'mdb: launch failed' 'mdb-shell-returned' 'MAYNIX halted'; do
        if ! grep -q "$expected" "$log"; then
            echo "mdb: MAYN${bits} missing: $expected (see $log)" >&2
            exit 1
        fi
    done
    test "$(grep -c 'mdb-program-ok' "$log")" -eq 2
    test "$(grep -c 'exited: 42' "$log")" -eq 3
    test "$(grep -c 'native-file-ok' "$log")" -eq 2
    if grep -Eq 'command not found|\[fault\]|exited: 90|unsupported syscall' "$log"; then
        echo "mdb: MAYN${bits} unexpected failure (see $log)" >&2
        exit 1
    fi
    echo "mdb: MAYN${bits} native PASS"
done
