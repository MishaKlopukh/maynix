#ifndef MAYNIX_EXEC_H
#define MAYNIX_EXEC_H

/* ============================================================================
 * MEXE — MAYNIX Native Executable Binary Format
 *   Word 0: MEXE_MAGIC (0x4D455845 = "MEXE")
 *   Word 1: arch (64 or 32)
 *   Word 2: entry_offset (word offset from start of code section)
 *   Word 3: code_words (number of machine-code words following header)
 *   Word 4..4+code_words-1: native MAYN machine code (position-independent or
 *                           linked for MEXE_LOAD_ADDR)
 * ============================================================================ */

#define MEXE_MAGIC      0x4D455845
#define MEXE_HDR_WORDS  4
#define MEXE_MAX_WORDS  240

#endif
