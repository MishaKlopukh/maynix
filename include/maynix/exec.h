#ifndef MAYNIX_EXEC_H
#define MAYNIX_EXEC_H

/*
 * MEXE — MAYNIX Native Executable Binary Format
 *   Format 1: Relocated MEXE (user-compiled binaries on MFS2)
 *     Word 0: MEXE_MAGIC (0x4D455845 = "MEXE")
 *     Word 1: arch       (64 or 32)
 *     Word 2: entry_off  (word offset from Word 4 to entry point)
 *     Word 3: code_words (number of machine words following header)
 *     Word 4..: native MAYN machine code linked for g_exec_buf[] in LRAM
 *
 *   Format 2: MEXT (system /bin/* executable entry installed on MFS2)
 *     Word 0: MEXT_MAGIC (0x4D455854 = "MEXT")
 *     Word 1: arch       (64 or 32)
 *     Word 2: entry_addr (userspace main(int argc, char **argv) address)
 *     Word 3: flags      (0=standard userspace tool)
 */

#define MEXE_MAGIC      0x4D455845
#define MEXE_MAGIC_SH   0x4D455832 /* "MEX2": SHRAM 0x60000 executable (up to 32Kw) */
#define MEXT_MAGIC      0x4D455854
#define MEXE_HDR_WORDS  4
#define MEXE_MAX_WORDS  1020
#define MEXE_SHRAM_BASE 0x60000
#define MEXE_SHRAM_MAX  32768

#endif
