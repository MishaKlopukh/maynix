#!/usr/bin/env bash
# Run deterministic single-core measurements and exercise write-back on a
# private image. A restarted shell can hide a fault, so count its greetings.
set -euo pipefail
mode=$1
shift
work=$(mktemp -d build/mfs-test.XXXXXX)
trap 'rm -rf "$work"' EXIT

run_guest() {
    local name=$1 image=$2 commands=$3
    log="build/mfs$arch-$name.log"
    printf '%bhalt\n' "$commands" |
        "$emu" --cfg "$cfg" -j 1 -n "${4:-1}" -d --max-cycles 2000000000 \
            -B "$image" -c "0:build/stage1_$arch.bin" > "$log" 2>&1
    if ! grep -q 'MAYNIX halted' "$log" || grep -Eq 'fault|FAIL|not found' "$log" ||
       [[ $(grep -c 'Welcome to MAYNIX' "$log") != 1 ]]; then
        cat "$log" >&2
        exit 1
    fi
    printf 'MAYN%s %s ' "$arch" "$name"
    grep '^Total ticks:' "$log"
}

for arch in 64 32; do
    emu=$1 cfg=$2
    shift 2
    image="$work/test.img"
    if [[ $mode == test-mfs ]]; then
        cp "build/maynix$arch.img" "$image"
        run_guest boot "$image" ''
        cp "build/maynix$arch.img" "$image"
        run_guest commands "$image" 'uname\nstat /etc/hostname\ncat /etc/hostname\n'
        grep -q "mayn$arch smp=1" "$log"
        grep -q 'path=/etc/hostname .*type=file' "$log"
        grep -Fq "# $(cat rootfs/etc/hostname)" "$log"
    fi

    root="$work/root$arch"
    cp -R "build/rootfs_mayn$arch" "$root"
    cp "build/test_mfs$arch.mexe" "$root/bin/mfstest"
    chmod 755 "$root/bin/mfstest"
    build/mkdisk "-$arch" -s2 "build/stage2_$arch.bin" -k "build/maynix$arch.bin" \
        -rootfs "$root" -o "$image"
    if [[ $mode == test-dma ]]; then
        original=$cfg
        cfg="$work/dma.conf"
        for n in 0 1 2 3 8; do
            sed "s/^MOD_dma=.*/MOD_dma=$n/" "$original" > "$cfg"
            cp "$image" "$work/boot.img"
            run_guest "dma-$n" "$work/boot.img" 'mfstest dma\ncores\nfsck\n' 4
            grep -q "dma: PASS controllers=$n" "$log"
            [[ $(grep -c 'AP *IDLE' "$log") == 3 ]]
            grep -q 'fsck: clean' "$log"
        done
        continue
    fi
    run_guest eviction "$image" 'mfstest\nfsck\n'
    grep -q 'mfs-cache: PASS' "$log"
    grep -q 'fsck: clean' "$log"
done
