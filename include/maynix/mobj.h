#ifndef MAYNIX_MOBJ_H
#define MAYNIX_MOBJ_H

/* ============================================================================
 * MOBJ v2 — MAYNIX Relocatable Object Format (.mo)
 *   Enables separate compilation (`maynix_cc -c` -> `maynix_as -c`) and
 *   multi-object linking (`maynix_ld crt0.mo a.mo b.mo -o prog.bin`).
 *
 *   Binary Layout (big-endian 64-bit or 32-bit words):
 *     Header (6 words):
 *       0: MOBJ_MAGIC (0x4D4F424A = "MOBJ")
 *       1: arch       (64 or 32)
 *       2: n_code     (code/data words)
 *       3: n_syms     (exported global symbols)
 *       4: n_relocs   (relocation entries)
 *       5: flags      (version = 2)
 *     Code section:   n_code words
 *     Symbol table:   n_syms entries x 9 words:
 *                       name_words[8] (32 ASCII chars, 4 chars/word), offset
 *     Reloc table:    n_relocs entries x 11 words:
 *                       name_words[8] (32 ASCII chars; ".text" = section-rel),
 *                       patch_idx, reloc_type, addend
 *
 *   Relocation Types:
 *     RELOC_ABS_WORD (1): code[patch_idx] = sym_addr + addend
 *     RELOC_DWI_DST  (2): low dst field of DWI Word 0 = sym_addr + addend
 * ============================================================================ */

#define MOBJ_MAGIC      0x4D4F424A
#define MOBJ_HDR_WORDS  6
#define MOBJ_NAME_WORDS 8

#define MOBJ_F_RES      0x100 /* Optional resource table after reloc table:
                               * 1 word n_reqs + n_reqs * 7 words
                               * (class, min, pref, max, win, flags, caps) */

#define RELOC_ABS_WORD  1
#define RELOC_DWI_DST   2

#endif
