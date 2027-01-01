# Init and services

The kernel starts `/sbin/init` as PID 0. Init reads `/etc/init.conf` and
`/etc/services.conf`, runs `/bin/sh /etc/rc` once, starts the selected services,
and maintains an interactive console shell. Exiting the console shell starts
a fresh one. Services are independent of that shell.

## Boot profiles

`/etc/init.conf` contains one setting:

```text
profile auto
```

`auto` selects `gui` when both display and input hardware are discovered, and
`console` otherwise. Explicit choices are `console`, `gui`, and `rescue`.
An explicit `gui` falls back to `console` if the hardware is absent. `rescue`
starts only the console, skips `/etc/rc`, and starts no automatic services.
`svc profile` prints the selected profile. Configuration is read at boot;
edit it and reboot to change the boot policy.

The shipped `wm` service starts the desktop on GUI boots. SSH and Telnet
are disabled in every boot profile until explicitly enabled.

## Service definitions

Each non-comment line in `/etc/services.conf` contains:

```text
name  profiles  restart-policy  [priority=high|normal|low]  /absolute/executable  arguments...
```

For example:

```text
wm       gui          always   priority=high /bin/mde
sshd     off          failure  /bin/sshd
telnetd  off          failure  /bin/telnetd -U
```

Profiles are `off`, `all`, `console`, `gui`, or `console,gui`. `all` includes
console and GUI, but excludes rescue. To enable SSH at boot, change its `off`
to `all` (or a particular profile), and provision its credentials as described
in [REMOTE.md](REMOTE.md). Telnet's `-U` explicitly enables an unauthenticated
shell; enable that service only when intended. Use one network daemon at a
time with the current network stack.

Restart policies:

- `never`: start once; do not restart after an exit or launch failure.
- `failure`: restart on a nonzero exit status, signal, or launch failure.
- `always`: restart after any exit or launch failure.

Commands run directly, in the foreground. Do not use `&`, shell redirections,
quoting, or shell expansions. Use `/bin/sh /path/to/script` when a script is
needed. There are at most 16 definitions, with names of up to 23 lowercase
letters, digits, underscores or hyphens, and at most 11 command arguments
including the executable. Lines must be shorter than 224 characters. Invalid
or duplicate definitions are reported and skipped.

Services receive `/dev/null` as stdin and append stdout/stderr to
`/tmp/NAME.log`. The supervisor's lifecycle messages go to the console.
Logs are ordinary files; there is no automatic log rotation.

## Runtime control

```sh
svc                       # same as svc status
svc status wm
svc start sshd
svc stop sshd
svc restart wm
svc priority wm high
svc profile
cat /tmp/wm.log
```

Control requires root. Start/stop/restart acknowledge the requested state;
startup and termination complete asynchronously. Use `svc status NAME` to
check progress. Starting an already running service is a no-op. Starting a
stopped or backing-off service retries immediately; restart stops the old
group before launching a replacement. Stop cancels automatic restarts.
These commands do not change the persistent boot policy.

Priority defaults to `normal` when omitted; the shipped desktop uses `high`.
`svc priority NAME high|normal|low` updates all current members of the service
group and the priority used on subsequent starts. New child processes inherit
their parent's priority. Status shows the selected priority. To persist it,
edit `priority=...` in the service definition. Scheduler aging lets even a
low-priority process eventually compete at high priority, so CPU-bound desktop
apps cannot permanently starve init or the console.

Status reports `running`, `stopping`, `backoff`, or `stopped`, the leader PID
(`-1` when absent), successful start count, last raw wait status (exit code
shifted left by 8, or signal number), configured boot profiles, and priority. A failed
spawn reports its negative syscall error in STATUS.

Restart delays use the kernel's cycle clock: 1, 2, 4, 8, 16, then 32 million
cycles, capped at 32 million. A run lasting at least 60 million cycles resets
the delay. These are emulated cycles, not wall-clock seconds.

Service children inherit their service group, including after orphaning.
Stop sends SIGTERM, lets stopped tasks continue, waits up to 5 million
cycles, then sends SIGKILL. A crashed leader's remaining descendants are
stopped before a replacement starts. Service leaders stay on Core 0, but
children launched with `SPAWN_PREEMPT` may use idle secondary cores. The
service group and priority travel with the SMP context, survive orphaning,
and are retained when an AP launch falls back to Core 0. Group stop/count
includes queued and running AP children. Once stopping begins, new children
cannot enter that group until init starts the service again.

Legacy synchronous commands and explicit `SPAWN_CORE0` launches still use
Core 0's scheduler. In particular, the browser keeps its network loader on
Core 0 because TCP state is per-core; its GUI may run on an AP. AP processes
currently observe termination at cooperative syscall boundaries, rather than
receiving Core 0's preemptive signal delivery. Priority affects AP queue
selection, not time slicing of a running AP process. The kernel's existing
concurrent-process limits still apply; a configured service may back off
when all process slots are occupied.

## Shutdown

`halt` and `poweroff` request shutdown from init. Init disables restarts,
sends SIGTERM to services and remaining processes, allows 5 million cycles
for cleanup, kills stragglers, reaps children, syncs the filesystem, and
halts the machine. Closing the emulator or reaching `--max-cycles` stops
the emulator directly; it does not request this guest shutdown sequence.

## Emulator graphics

Graphics can be configured in the same `--cfg` file as other modules:

```text
MOD_fb=1
MOD_ps2=1
EMU_GUI=1
```

`MOD_fb=1` exposes the framebuffer; `MOD_fb=0` removes its resource descriptor
and bus mapping. `MOD_ps2` independently controls the input tile; when omitted,
it follows the framebuffer. `EMU_GUI=1` opens the SDL window without `-G`.

When `MOD_fb` is omitted, graphics are absent unless `-G`, `EMU_GUI=1`, or
`--fb-out` requests them. An explicit `MOD_fb=0` wins over those requests
and prints a diagnostic. `-G` overrides `EMU_GUI=0` regardless of argument
order, but does not override `MOD_fb=0`. Headless graphics are supported
with `MOD_fb=1` and no SDL request; auto profile still selects GUI when input
is present. Use `profile console` if you want framebuffer access without
automatically starting the desktop.

`make run-gui` / `make run-gui32` now only launch the emulator with `-G`;
init starts the desktop. The run targets no longer inject `wm` or `halt`
commands into the console.

The desktop owns hardware input while it is running and routes events into
bounded per-window queues. Clients do not race the desktop to consume keyboard
and mouse events. Without a desktop, standalone clients continue to read input
themselves. Kernel input waits sleep through the scheduler rather than stalling
the entire core. Desktop child exits are reaped, and a supervised desktop
restart resets stale window state.
The service starts `/bin/mde` directly because it initializes the window
manager itself; this saves the otherwise idle `wm -i` launcher process and
one scarce process slot. `wm -i` remains available for manual desktop startup.
If the process budget is exhausted, the desktop reports a launch failure
instead of silently ignoring the action.

## Building and testing

Edit the source files under `rootfs/etc/` and run `make`. Rootfs file changes
are build dependencies and cause image repacking. Repacking replaces the
image, so preserve guest data first. Alternatively edit the files in a
running guest and run `sync` before rebooting that same disk.

`make test-supervisor` runs the POSIX shell integration runner against both
architectures with disposable images. `make test-init` checks console
respawning and orphan reaping. Build the parent repository's emulators first
with `make build/mayn_soc_emu build/mayn32_soc_emu`.

The control channel is a bounded, root-only kernel mailbox with copied
messages, tickets, and a lease for abandoned clients. It uses PID 0's unused
reserved SHRAM stack region, requiring the existing large-memory layout
(at least 0x140000 words). On smaller layouts, init falls back to its basic
boot-script and console recovery loop. There is no dependency graph, readiness protocol,
socket activation, or runtime configuration reload.
