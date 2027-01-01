# X25519 and TLS performance

The dominant CPU cost of the TLS 1.3 client handshake is its two X25519
operations. Each performs 255 Montgomery ladder steps, followed by field
inversion. In the current ladder, one X25519 operation executes 1,287 general
field multiplications, 1,274 squares, and 255 multiplications by 121666, plus
field additions, subtractions, carry propagation and conditional swaps.

The previous field representation used 32 byte-sized limbs, with temporary
pair packing for MAYN64 multiplication. The default implementation now uses:

- MAYN64: ten alternating 26/25-bit limbs, with bounded 64-bit accumulators.
  Multiplication uses 100 native products; specialized squaring uses 55.
- MAYN32: twenty 13-bit limbs, with an 8-bit top limb. Raw convolution columns
  fit within 32 bits. Normalizing before modular folding avoids emulated
  double-width arithmetic. A fixed 20-term inline-assembly row retains
  pointers and the multiplier in registers. Portable C remains available via
  `CRYPTO_X25519_PORTABLE`.

The ladder, scalar clamping, wire encoding and protocol remain unchanged.
Loop bounds and field-memory accesses depend only on public indices. The old
byte implementation is available only via `CRYPTO_X25519_LEGACY` for baseline
benchmarking; it is not the correctness oracle for the replacement.

## Measured results

Measurements below used the same kernel and emulator configuration for each
before/after comparison: four cores, 16,777,216 SHRAM words on MAYN64 and
2,097,152 on MAYN32, with crypto hardware acquired. Values are elapsed emulated
cycles, including scheduling overhead. These runs preceded the independent
service-SMP scheduling change.

| Operation | MAYN32 before | MAYN32 after | MAYN64 before | MAYN64 after |
|---|---:|---:|---:|---:|
| X25519 public key | 144,395,150 | 61,041,053 | 337,604,093 | 93,260,609 |
| Client TLS replay handshake | 292,310,404 | 125,574,315 | 689,973,060 | 201,901,084 |

That is approximately 2.4x / 3.6x faster X25519 and 2.3x / 3.4x faster client
handshake computation on MAYN32 / MAYN64. Replay validates the ClientHello,
client Finished, server Finished and an application record. It excludes DNS,
TCP, remote-server delay and certificate-processing costs absent from the
fixture; it is not an Internet page-load measurement.

Run `cryptobench` in the guest, or `cryptobench --handshake` for replay alone.
`cryptobench --fields` checks the actual native field path, including assembly.
The host benchmark remains `make bench-crypto`.

## Hardware, cores and assembly

The existing BITOP tile provides multiply-high, carry, rotations, SHA helpers
and AES primitives. It does not provide a complete p25519 field multiply.
The CPU ALU already performs native word multiplication. Requesting another
BITOP lease therefore does not accelerate the current X25519 path. Additional
leases primarily help concurrent users avoid falling back to software for
record encryption and hashing.

The next hardware candidate is a fixed-schedule p25519 multiply/square unit
with local operand RAM and a bulk-load interface. Keeping ladder operands on
the tile would avoid paying multiple MMIO transfers for every limb product.
A scalar-multiplication engine could go further, but needs RTL/emulator parity,
resource cleanup, input/output-vector tests, and measured transfer/compute
latency before adopting it. No new hardware module is required for the gains
above, and no projected hardware speedup is claimed.

Extra cores are useful for independent connections and GUI work. A single
ladder has sequential dependencies, so splitting each small field operation
between cores introduces synchronization costs. The generic SMP user-function
API also needs cancellation and code/data lifetime protection before it can
safely accept cancellable TLS jobs using a parent's address space.

Service-aware GUI launches can now use idle AP cores without losing their
supervisor group. Service leaders, legacy synchronous commands, and explicit
Core 0 jobs remain there. The browser network loader remains on Core 0 while
TCP state is per-core. See [INIT.md](INIT.md) for lifecycle and AP signal limits.

## Validation

- `make test-tls`: protocol/vector tests, both field representations, record
  boundaries, reject-before-decrypt checks and streaming tests.
- `python3 tests/test_x25519.py`: 1,081 field-input pairs against Python integer
  arithmetic for six operations on both representations, plus 256 X25519
  cases against the installed `cryptography` implementation. Includes
  noncanonical inputs and low-order inputs yielding all-zero output.
- Address/undefined-behavior sanitizers on both host field paths.
- Native field vectors and full handshake replay on both emulators.
- `make test-supervisor`: existing lifecycle/GUI tests plus service-SMP tests
  for four-core placement, two-core AP-to-Core-0 relay, single-core fallback,
  orphan cleanup, and an AP browser using its Core 0 HTTP loader.

Regenerate the integer field fixtures with
`python3 tests/test_x25519.py --write-vectors`. The TLS replay fixture generator
is `tests/gen_tls_bench_fixture.c` and documents its build command.
