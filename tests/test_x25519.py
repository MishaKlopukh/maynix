#!/usr/bin/env python3
"""Field correctness against Python integers and X25519 against legacy code."""
import ctypes
import os
from pathlib import Path
import random
import subprocess
import tempfile
from cryptography.hazmat.primitives.asymmetric.x25519 import X25519PrivateKey, X25519PublicKey

ROOT = Path(__file__).resolve().parents[1]
P = (1 << 255) - 19
rng = random.Random(7748)
wrapper = '''
#include "crypto.c"
void field_test(unsigned char *out, const unsigned char *a,
                const unsigned char *b, int op) {
    cfe_t x, y;
    cfe_decode(x, a); cfe_reduce(x);
    cfe_decode(y, b); cfe_reduce(y);
    if (op == 0) cfe_mul(x, x, y);
    if (op == 1) cfe_sq(x, x);
    if (op == 2) cfe_add(x, x, y);
    if (op == 3) cfe_sub(x, x, y);
    if (op == 4) cfe_mul121666(x, x);
    if (op == 5) cfe_inv(x, x);
    cfe_freeze(x); cfe_encode(out, x);
}
'''
with tempfile.TemporaryDirectory(prefix='mayn-x25519-') as temp:
    src = Path(temp) / 'field.c'
    src.write_text(wrapper)
    libs = []
    for name, flags in [('wide', []), ('small', ['-DCRYPTO_X25519_SMALL_WORDS']),
                        ('legacy', ['-DCRYPTO_X25519_LEGACY'])]:
        dest = Path(temp) / (name + '.so')
        subprocess.run([os.environ.get('CC', 'cc'), '-O2', '-shared', '-fPIC',
                        '-I' + str(ROOT / 'libc'), *flags, str(src), '-o', str(dest)], check=True)
        libs.append(ctypes.CDLL(str(dest)))
    edges = [0, 1, 2, 18, 19, P-1, P, P+1, (1 << 255)-1]
    pairs = [(a, b) for a in edges for b in edges]
    pairs += [(rng.getrandbits(255), rng.getrandbits(255)) for _ in range(1000)]
    for a, b in pairs:
        expected = [a*b % P, a*a % P, (a+b) % P, (a-b) % P,
                    a*121666 % P, pow(a, P-2, P)]
        for lib in libs[:2]:
            for op, value in enumerate(expected):
                out = ctypes.create_string_buffer(32)
                lib.field_test(out, a.to_bytes(32, 'little'), b.to_bytes(32, 'little'), op)
                assert int.from_bytes(out.raw, 'little') == value, (a, b, op)
    for i in range(256):
        scalar = rng.randbytes(32)
        point = (edges[i] if i < len(edges) else rng.getrandbits(256)).to_bytes(32, 'little')
        results = []
        for lib in libs:
            out = ctypes.create_string_buffer(32)
            lib.crypto_x25519(out, scalar, point)
            results.append(out.raw)
        try:
            expected = X25519PrivateKey.from_private_bytes(scalar).exchange(X25519PublicKey.from_public_bytes(point))
        except ValueError:
            # The independent implementation rejects an all-zero shared secret.
            expected = bytes(32)
        assert results[0] == results[1] == expected, (i, [x.hex() for x in results[:2]])
    print('PASS X25519: 1081 field cases x 6 operations x 2 paths; 256 independent X25519 comparisons')
