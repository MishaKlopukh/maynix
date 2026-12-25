#ifndef MAYNIX_MOBJ_H
#define MAYNIX_MOBJ_H

/* ============================================================================
 * MOBJ — MAYNIX Relocatable Object Format (.mo)
 *   Enables separate compilation (`cc` -> `as -c`) and multi-file linking
 *   (`maynix_ld a.mo b.mo -o prog.mexe`).
 *
 *   Binary Layout (big-endian 64-bit or 32-bit words):
 *     Header (6 words):
 *       0: MOBJ_MAGIC (0x4D4F424A = "MOBJ")
 *       1: arch       (64 or 32)
 *       2: n_code     (code/data words)
 *       3: n_syms     (defined exported symbols)
 *       4: n_relocs   (relocation entries)
 *       5: flags
 *     Code section:   n_code words
 *     Symbol table:   n_syms entries x 5 words: [name_words[4] (16 chars), offset]
 *     Reloc table:    n_relocs entries x 5 words: [name_words[4] (16 chars), patch_word_idx]
 * ============================================================================ */

#define MOBJ_MAGIC      0x4D4F424A
#define MOBJ_HDR_WORDS  6

#endif
