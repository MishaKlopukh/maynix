#!/bin/sh
# Service descendants must use idle cores and remain tracked after orphaning.
set -eu
cd "$(dirname "$0")/.."
task_tmp=$(mktemp -d "${TMPDIR:-/tmp}/maynix-service-smp.XXXXXX")
trap 'rm -rf "$task_tmp"' EXIT HUP INT TERM
for bits in 64 32; do
    mkdir -p "$task_tmp/root"
    cp -R "build/rootfs_mayn$bits/" "$task_tmp/root/"
    cp "build/bin_svcfixture$bits.mexe" "$task_tmp/root/bin/svcfixture"
    chmod 755 "$task_tmp/root/bin/svcfixture"
    printf '\nsmptree off never /bin/svcfixture smptree\nsmpbrowser off never /bin/svcfixture smp-browser\n' >> "$task_tmp/root/etc/services.conf"
    printf 'profile console\n' > "$task_tmp/root/etc/init.conf"
    for cores in 4 2 1; do
        build/mkdisk "-$bits" -s2 "build/stage2_$bits.bin" -k "build/maynix$bits.bin" \
            -rootfs "$task_tmp/root" -o "$task_tmp/guest.img" > /dev/null
        cat "emu$bits.conf" > "$task_tmp/emu.conf"
        printf '\nN_CORES=%s\nMOD_fb=0\nMOD_ps2=0\nEMU_THREADS=1\n' "$cores" >> "$task_tmp/emu.conf"
        cat > "$task_tmp/commands" <<'COMMANDS'
svc start smptree
svcfixture short
cat /tmp/smp-placement
svc priority smptree low
svcfixture smp-priority-check
svc stop smptree
svcfixture short
svcfixture smp-check
svc status smptree
COMMANDS
        if [ "$cores" = 4 ]; then
            printf 'svc start smpbrowser\nsvcfixture wait\ncat /tmp/smpbrowser.log\nsvc status smpbrowser\n' >> "$task_tmp/commands"
        fi
        printf 'halt\n' >> "$task_tmp/commands"
        if [ "$bits" = 64 ]; then emu=../build/mayn_soc_emu; else emu=../build/mayn32_soc_emu; fi
        log="build/service-smp-$bits-$cores.log"
        "$emu" --cfg "$task_tmp/emu.conf" --max-cycles 200000000 \
            -B "$task_tmp/guest.img" -c "0:build/stage1_$bits.bin" \
            < "$task_tmp/commands" > "$log" 2>&1
        if [ "$cores" = 4 ]; then placement='# 20[0-9][0-9] [1-3]'; else placement='# [1-9][0-9]* 0'; fi
        for expected in "$placement" 'fixture: SMP orphan stop PASS' 'fixture: SMP priority PASS' 'smptree stopped' 'MAYNIX halted'; do
            if ! grep -Eq "$expected" "$log"; then cat "$log"; exit 1; fi
        done
        if [ "$cores" = 4 ] && ! grep -q 'fixture: SMP browser PASS' "$log"; then cat "$log"; exit 1; fi
        if grep -Eq '\[fault\]|survived stop|command not found' "$log"; then cat "$log"; exit 1; fi
        printf 'MAYN%s cores=%s: service placement, AP grandchild inheritance, orphan stop PASS\n' "$bits" "$cores"
    done
done
