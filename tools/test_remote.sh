#!/bin/sh
# Optional host interoperability tests; no Python or Python packages.
set -eu
cd "$(dirname "$0")/.."
task_tmp=$(mktemp -d "${TMPDIR:-/tmp}/maynix-remote.XXXXXX")
server_pid=
cleanup() {
    if [ -n "$server_pid" ]; then kill "$server_pid" 2>/dev/null || :; wait "$server_pid" 2>/dev/null || :; fi
    rm -rf "$task_tmp"
}
trap cleanup EXIT HUP INT TERM
build/ssh_provision "$task_tmp/keys"
build/test_ssh_crypto "$task_tmp/keys/ssh.key" > "$task_tmp/rsa.hex"
port=$((22000 + $$ % 10000))
start_server() {
    build/sshd_host -1 -p "$port" -h "$task_tmp/keys/ssh.key" -a "$task_tmp/keys/ssh.auth" > "$task_tmp/server.log" 2>&1 &
    server_pid=$!
    tries=0
    while ! grep -q 'listening on' "$task_tmp/server.log"; do
        tries=$((tries + 1))
        if [ "$tries" -gt 100 ] || ! kill -0 "$server_pid" 2>/dev/null; then cat "$task_tmp/server.log"; exit 1; fi
        sleep 0.05
    done
}
start_server
set +e
ssh -F /dev/null -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null \
    -o BatchMode=yes -o IdentitiesOnly=yes -o IdentityAgent=none -o ConnectTimeout=5 \
    -i "$task_tmp/keys/identity.pem" -p "$port" root@127.0.0.1 \
    'echo openssh-to-native; exit 7' > "$task_tmp/client.log" 2>&1
result=$?
set -e
if [ "$result" != 7 ]; then cat "$task_tmp/client.log" "$task_tmp/server.log"; exit 1; fi
wait "$server_pid"; server_pid=
grep -q 'openssh-to-native' "$task_tmp/client.log"
start_server
pin=$(cat "$task_tmp/keys/ssh.pin")
set +e
build/ssh_host -F "$pin" -i "$task_tmp/keys/identity.key" -p "$port" 127.0.0.1 \
    'echo native-to-native; exit 9' < /dev/null > "$task_tmp/client.log" 2>&1
result=$?
set -e
if [ "$result" != 9 ]; then cat "$task_tmp/client.log" "$task_tmp/server.log"; exit 1; fi
wait "$server_pid"; server_pid=
grep -q 'native-to-native' "$task_tmp/client.log"
start_server
set +e
build/ssh_host -F 0000000000000000000000000000000000000000000000000000000000000000 \
    -i "$task_tmp/keys/identity.key" -p "$port" 127.0.0.1 'echo MUST-NOT-RUN' \
    < /dev/null > "$task_tmp/client.log" 2>&1
result=$?
wait "$server_pid"
set -e
server_pid=
[ "$result" = 255 ]
grep -q 'host key verification' "$task_tmp/client.log"
! grep -q 'MUST-NOT-RUN' "$task_tmp/client.log"
printf '%s\n' 'remote host: OpenSSH authentication, command I/O, exit status and host pin rejection PASS'
start_server
dd if=/dev/zero of="$task_tmp/input" bs=1024 count=16 2>/dev/null
build/ssh_host -F "$pin" -i "$task_tmp/keys/identity.key" -p "$port" 127.0.0.1 cat \
    < "$task_tmp/input" > "$task_tmp/output"
wait "$server_pid"; server_pid=
cmp "$task_tmp/input" "$task_tmp/output"
printf '%s\n' 'remote host: binary channel flow control and input EOF PASS'
