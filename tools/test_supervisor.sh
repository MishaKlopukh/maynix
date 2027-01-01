#!/bin/sh
# Emulator integration checks on disposable images; no network listeners.
set -eu
cd "$(dirname "$0")/.."
task_tmp=$(mktemp -d "${TMPDIR:-/tmp}/maynix-supervisor.XXXXXX")
trap 'rm -rf "$task_tmp"' EXIT HUP INT TERM

require() {
    if ! grep -Eq "$1" "$task_tmp/last.log"; then
        printf 'Missing: %s\n' "$1" >&2
        cat "$task_tmp/last.log" >&2
        exit 1
    fi
}
run_guest() {
    build/mkdisk "-$bits" -s2 "build/stage2_$bits.bin" -k "build/maynix$bits.bin" \
        -rootfs "$task_tmp/root" -o "$task_tmp/guest.img" > "$task_tmp/pack.log" 2>&1
    cat "emu$bits.conf" > "$task_tmp/emu.conf"
    printf '\nEMU_THREADS=1\n%s\n' "$settings" >> "$task_tmp/emu.conf"
    "$emu" --cfg "$task_tmp/emu.conf" -N none "$@" --max-cycles 400000000 \
        -B "$task_tmp/guest.img" -c "0:build/stage1_$bits.bin" \
        < "$task_tmp/commands" > "$task_tmp/last.log" 2>&1
    require 'init: shutdown complete'
    require 'MAYNIX halted\.'
}

for bits in 64 32; do
    if [ "$bits" = 64 ]; then emu=../build/mayn_soc_emu; else emu=../build/mayn32_soc_emu; fi
    mkdir -p "$task_tmp/root"
    cp -R "build/rootfs_mayn$bits/" "$task_tmp/root/"
    cp "build/bin_svcfixture$bits.mexe" "$task_tmp/root/bin/svcfixture"
    chmod 755 "$task_tmp/root/bin/svcfixture"
    cat >> "$task_tmp/root/etc/services.conf" <<'SERVICES'
crash off failure /bin/svcfixture crash
clean off failure /bin/svcfixture clean
tree off never /bin/svcfixture tree
orphan off failure /bin/svcfixture orphan
graceful off never /bin/svcfixture graceful
missing off failure /bin/no-such-service
input off never /bin/svcfixture input
hog off never priority=high /bin/svcfixture hog
denied off never /bin/svcfixture denied
SERVICES
    cat > "$task_tmp/commands" <<'COMMANDS'
svc status
svcfixture clients
svc start denied
svcfixture short
cat /tmp/denied.log
svc start hog
svcfixture short
svc status hog
svc priority hog low
svc status hog
svc priority hog high
svc stop hog
svcfixture short
svc start wm
svc start no-such-service
svc start clean
svcfixture short
svc status clean
svc start crash
svcfixture wait
svc stop crash
svcfixture short
svc status crash
svc restart clean
svcfixture short
svc status clean
svc start tree
svcfixture short
svc priority tree low
svc status tree
ps
svc priority tree high
svc stop tree
svcfixture short
svc status tree
ps
svc start orphan
svcfixture short
svc stop orphan
svcfixture short
svc status orphan
svc start missing
svcfixture short
svc stop missing
svc start graceful
svcfixture short
svc stop graceful
svcfixture short
cat /tmp/graceful.log
svc start tree
svcfixture short
exit
svc profile
halt
COMMANDS
    settings=
    run_guest
    require 'profile console'
    require 'fixture: parallel RPC PASS'
    require 'fixture: unprivileged control denied'
    require 'hog running [1-9][0-9]* 1 0 off high'
    require 'hog running [1-9][0-9]* 1 0 off low'
    require 'tree running [1-9][0-9]* 1 0 off low'
    [ "$(grep -Ec ' +0 +2 +0 +.*svcfixture' "$task_tmp/last.log")" -eq 2 ]
    require 'wm stopped -1 0 0 gui'
    require 'sshd stopped -1 0 0 off'
    require 'telnetd stopped -1 0 0 off'
    require 'svc: graphics/input unavailable'
    require 'svc: unknown service'
    require 'clean stopped -1 1 0 off'
    require 'clean stopped -1 2 0 off'
    for delay in 1000000 2000000 4000000 8000000 16000000 32000000; do
        require "crash backoff $delay cycles"
    done
    require 'crash stopped -1 [2-9][0-9]* 1792 off'
    require 'killing tree after grace period'
    require 'tree stopped -1 1 9 off'
    require 'orphan stopped -1 [1-9][0-9]* 1792 off'
    require 'cannot start missing'
    require 'fixture: graceful TERM'
    require 'init: shutdown grace expired'
    [ "$(grep -c 'init: /etc/rc completed' "$task_tmp/last.log")" -eq 1 ]
    printf 'MAYN%s: control, backoff cap, descendants, graceful/forced shutdown PASS\n' "$bits"

    printf 'svcfixture short\nsvcfixture route\nsvcfixture desktop\nsvc restart wm\nsvcfixture short\nsvcfixture route\nsvcfixture desktop\nsvc priority wm low\nsvc status\nlshw\nhalt\n' > "$task_tmp/commands"
    settings='MOD_fb=1
MOD_ps2=1
EMU_THREADS=0'
    run_guest
    require 'profile gui'
    require 'wm running [1-9][0-9]* 2 15 gui low'
    require 'Display=yes .*PS/2=yes'
    require 'fixture: desktop input routing PASS'
    require 'fixture: repeated desktop launch/close PASS'
    [ "$(grep -c 'fixture: desktop input routing PASS' "$task_tmp/last.log")" -eq 2 ]
    [ "$(grep -c 'fixture: repeated desktop launch/close PASS' "$task_tmp/last.log")" -eq 2 ]
    printf 'svc status\nlshw\nhalt\n' > "$task_tmp/commands"
    settings='MOD_fb=0'
    run_guest -G
    require 'profile console'
    require 'wm stopped -1 0 0 gui'
    require 'graphics disabled by MOD_fb=0'
    require 'Display=no .*PS/2=no'
    settings='MOD_fb=1
MOD_ps2=0'
    run_guest
    require 'profile console'
    require 'wm stopped -1 0 0 gui'
    require 'Display=yes .*PS/2=no'
    printf 'profile rescue\n' > "$task_tmp/root/etc/init.conf"
    settings='MOD_fb=1'
    run_guest
    require 'profile rescue'
    if grep -q 'init-rc-once' "$task_tmp/last.log"; then exit 1; fi
    require 'wm stopped -1 0 0 gui'
    printf 'profile console\n' > "$task_tmp/root/etc/init.conf"
    settings='MOD_fb=1
N_CORES=1'
    run_guest
    require 'profile console'
    require 'wm stopped -1 0 0 gui'
    printf 'MAYN%s: GUI/config precedence, rescue, console override, single core PASS\n' "$bits"
    cat > "$task_tmp/commands" <<'INPUT'
svc start input
svcfixture short
svc status input
svc stop input
svcfixture short
svc status input
halt
INPUT
    run_guest
    require 'input running [1-9][0-9]* 1 0 off normal'
    require 'input stopped -1 1 15 off normal'
    printf 'MAYN%s: priority inheritance/live changes, starvation prevention, idle input PASS\n' "$bits"
done
