#!/usr/bin/env bash
# Both CPUs, both frontends, real local Gopher and TLS Gemini servers.
set -euo pipefail
cd "$(dirname "$0")/.."
test_dir=$(mktemp -d "${TMPDIR:-/tmp}/maynix-smallweb.XXXXXX")
server_pid=
emu_pid=
trap 'if [ -n "$emu_pid" ]; then kill "$emu_pid" 2>/dev/null || true; fi; if [ -n "$server_pid" ]; then kill "$server_pid" 2>/dev/null || true; fi; rm -rf "$test_dir"' EXIT
cc -O2 -Wall -Wextra -Werror $(pkg-config --cflags openssl) -o "$test_dir/server" tests/smallweb_server.c $(pkg-config --libs openssl)
openssl req -x509 -newkey rsa:2048 -nodes -keyout "$test_dir/key.pem" -out "$test_dir/cert.pem" -days 1 -subj /CN=localhost > "$test_dir/cert.log" 2>&1
"$test_dir/server" "$test_dir/cert.pem" "$test_dir/key.pem" "$test_dir/ports" > "$test_dir/server.log" 2>&1 &
server_pid=$!
for ((i=0; i<50; i++)); do
    if [ -s "$test_dir/ports" ]; then break; fi
    sleep 0.1
done
read -r gp gm < "$test_dir/ports"
for app in smallweb smallweb-tui; do
    cat <<CMDS
$app -d
$app -d file:///etc/hostname
$app -d gopher://10.0.2.2:$gp/1
$app -d gopher://10.0.2.2:$gp/0text
$app -d gopher://10.0.2.2:$gp/7find?maynix
$app -d gemini://10.0.2.2:$gm/
$app -d gemini://10.0.2.2:$gm/redirect
$app -d gemini://10.0.2.2:$gm/input
$app -d gemini://10.0.2.2:$gm/failure
$app -d gopher://10.0.2.2:$gp/0bad%0D%0Ainject
echo injection:\$?
$app -d http://10.0.2.3/
echo unsupported:\$?
CMDS
done > "$test_dir/commands"
printf 'smallweb-tui\nq\necho tui-exited:$?\n' >> "$test_dir/commands"
for bits in ${SMALLWEB_TEST_BITS:-64 32}; do
    if [ "$bits" = 64 ]; then emu=../build/mayn_soc_emu; ram=16777216;
    else emu=../build/mayn32_soc_emu; ram=2097152; fi
    cp "build/maynix${bits}.img" "$test_dir/disk.img"
    log="build/smallweb${bits}-test.log"
    "$emu" -n 2 -s "$ram" --max-cycles 4000000000 -B "$test_dir/disk.img" -c "0:build/stage1_${bits}.bin" < "$test_dir/commands" > "$log" 2>&1 &
    emu_pid=$!
    # Stop after application completion; OS shutdown is a separate concern.
    for ((poll=0; poll<1800; poll++)); do
        if ! kill -0 "$emu_pid" 2>/dev/null || grep -Fq 'tui-exited:0' "$log"; then break; fi
        sleep 0.1
    done
    kill "$emu_pid" 2>/dev/null || true
    wait "$emu_pid" 2>/dev/null || true
    emu_pid=
    for expected in 'Gopher fixture' 'Gopher text fixture' 'Search fixture' 'Gemini fixture' 'Next capsule' 'Redirect: follow link' 'Search prompt' 'Not found fixture' 'injection:1' 'unsupported:1'; do
        if [ "$(grep -Fc "$expected" "$log")" -lt 2 ]; then
            tail -80 "$log"; cat "$test_dir/server.log"; echo "MAYN$bits missing: $expected" >&2; exit 1
        fi
    done
    grep -Fq 'tui-exited:0' "$log"
    if grep -Eq '\[fault\]|command not found|exec:' "$log"; then tail -80 "$log"; exit 1; fi
    if grep -q 'Assertion' "$test_dir/server.log"; then cat "$test_dir/server.log"; exit 1; fi
    echo "smallweb MAYN$bits: PASS (GUI, TUI, Gopher, Gemini/TLS, redirects, input, errors)"
done
