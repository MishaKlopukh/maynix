#!/usr/bin/env bash
# Boot both architectures and exercise browser loads on disposable disks.
set -euo pipefail

cd "$(dirname "$0")/.."
test_dir=$(mktemp -d "${TMPDIR:-/tmp}/maynix-browser.XXXXXX")
trap 'rm -rf "$test_dir"' EXIT

cat > "$test_dir/commands" <<'EOF'
browser --test-loader
browser -d
browser -d file:///etc/browser.html
browser -d http://10.0.2.3/
browser -d file:///etc/hostname
browser -d https://example.test/
echo unsupported:$?
browser -d file:///no-such-browser-page
echo missing:$?
halt
EOF

for bits in 64 32; do
    if [ "$bits" = 64 ]; then
        emu=../build/mayn_soc_emu
        ram=16777216
    else
        emu=../build/mayn32_soc_emu
        ram=2097152
    fi
    cp "build/maynix${bits}.img" "$test_dir/disk.img"
    log="build/browser${bits}-test.log"
    "$emu" -n 4 --max-cycles 500000000 -s "$ram" \
        -B "$test_dir/disk.img" -c "0:build/stage1_${bits}.bin" \
        < "$test_dir/commands" > "$log" 2>&1

    for expected in \
        'browser: loader cancellation PASS' 'Welcome to Maynix Web' 'Keyboard' 'Hello from MAYN Virtual Network!' \
        'unsupported:1' 'missing:1' 'Cannot open local file' 'MAYNIX halted'; do
        if ! grep -Fq "$expected" "$log"; then
            cat "$log"
            echo "browser MAYN${bits}: missing expected output: $expected" >&2
            exit 1
        fi
    done
    if [ "$(grep -Fc 'browser: Done' "$log")" -ne 3 ] ||
        grep -Eq '\[fault\]|command not found|exec:' "$log"; then
        cat "$log"
        echo "browser MAYN${bits}: unexpected load result" >&2
        exit 1
    fi
    echo "browser MAYN${bits}: PASS (home, HTML, HTTP, text, load errors)"
done
