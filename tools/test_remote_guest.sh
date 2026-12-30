#!/bin/sh
# Full native guest checks. Uses C tools, POSIX shell, OpenSSL and OpenSSH.
set -eu
cd "$(dirname "$0")/.."
MAYN_ROOT=${MAYN_ROOT:-..}
task_tmp=$(mktemp -d "${TMPDIR:-/tmp}/maynix-remote-guest.XXXXXX")
emu_pid=
server_pid=
cleanup() {
    for pid in "$emu_pid" "$server_pid"; do
        if [ -n "$pid" ]; then kill "$pid" 2>/dev/null || :; wait "$pid" 2>/dev/null || :; fi
    done
    rm -rf "$task_tmp"
}
trap cleanup EXIT HUP INT TERM
build/ssh_provision "$task_tmp/keys"
make SSH_DIR="$task_tmp/keys" build/remote64.img build/remote32.img
pin=$(cat "$task_tmp/keys/ssh.pin")
port=$((32000 + $$ % 10000))
wait_for() {
    tries=0
    while ! grep -q "$1" "$2"; do
        tries=$((tries + 1))
        if [ "$tries" -gt 300 ]; then cat "$2"; exit 1; fi
        sleep 0.1
    done
}
for bits in 64 32; do
    if [ "$bits" = 64 ]; then emu="$MAYN_ROOT/build/mayn_soc_emu"; else emu="$MAYN_ROOT/build/mayn32_soc_emu"; fi
    cp "build/remote$bits.img" "$task_tmp/guest.img"
    printf 'remotecheck; nettest; halt\n' | "$emu" --cfg "emu$bits.conf" --max-cycles 500000000 \
        -B "$task_tmp/guest.img" -c "0:build/stage1_$bits.bin" > "$task_tmp/smoke.log" 2>&1
    grep -q 'remotecheck: ALL PASS' "$task_tmp/smoke.log"
    grep -q 'nettest: ALL PASS' "$task_tmp/smoke.log"
    cat "emu$bits.conf" > "$task_tmp/no-rng.conf"
    printf '\nMOD_rng=0\n' >> "$task_tmp/no-rng.conf"
    printf 'remotecheck no-rng; sshd -1; halt\n' | "$emu" --cfg "$task_tmp/no-rng.conf" --max-cycles 500000000 \
        -B "$task_tmp/guest.img" -c "0:build/stage1_$bits.bin" > "$task_tmp/no-rng.log" 2>&1
    grep -q 'remotecheck: ALL PASS' "$task_tmp/no-rng.log"
    grep -q 'sshd: no healthy cryptographic RNG' "$task_tmp/no-rng.log"
    printf 'sshd -1; halt\n' | "$emu" --cfg "emu$bits.conf" --max-cycles 40000000000 \
        -N "nat:$port:22" -B "$task_tmp/guest.img" -c "0:build/stage1_$bits.bin" > "$task_tmp/server.log" 2>&1 &
    emu_pid=$!
    wait_for 'sshd: listening' "$task_tmp/server.log"
    set +e
    ssh -F /dev/null -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null \
        -o BatchMode=yes -o IdentitiesOnly=yes -o IdentityAgent=none \
        -i "$task_tmp/keys/identity.pem" -p "$port" root@127.0.0.1 \
        'echo guest-server-ok; exit 7' > "$task_tmp/client.log" 2>&1
    result=$?
    set -e
    if [ "$result" != 7 ]; then cat "$task_tmp/client.log" "$task_tmp/server.log"; exit 1; fi
    wait "$emu_pid"; emu_pid=
    grep -q 'guest-server-ok' "$task_tmp/client.log"
    build/sshd_host -1 -p "$port" -h "$task_tmp/keys/ssh.key" -a "$task_tmp/keys/ssh.auth" > "$task_tmp/host.log" 2>&1 &
    server_pid=$!
    wait_for 'sshd: listening' "$task_tmp/host.log"
    printf "ssh -F %s -i /etc/identity.key -p %s 10.0.2.2 'echo guest-client-ok; exit 9'; echo status=\$?; halt\n" "$pin" "$port" | \
        "$emu" --cfg "emu$bits.conf" --max-cycles 40000000000 -B "$task_tmp/guest.img" \
        -c "0:build/stage1_$bits.bin" > "$task_tmp/guest-client.log" 2>&1
    if ! grep -q 'status=9' "$task_tmp/guest-client.log"; then cat "$task_tmp/guest-client.log" "$task_tmp/host.log"; exit 1; fi
    wait "$server_pid"; server_pid=
    grep -q 'guest-client-ok' "$task_tmp/guest-client.log"
    printf 'MAYN%s: native socket/RNG/PTY checks, RNG absence, SSH client and server PASS\n' "$bits"
done
