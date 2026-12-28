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
 *   Format 1R: Resource-aware MEXE ("MXR2")
 *     Words 0..3: magic, arch, entry_off, code_words
 *     Word 4: header_words; Word 5: requirement count
 *     Word 6: requirement stride (7); Word 7: flags
 *     Word 8..: requirement records, then native code
 *     Requirement: class, minimum, preferred, maximum, first window
 *                  (255=automatic), flags, required capabilities.
 *
 *   Format 2: MEXT (system /bin/* executable entry installed on MFS2)
 *     Word 0: MEXT_MAGIC (0x4D455854 = "MEXT")
 *     Word 1: arch       (64 or 32)
 *     Word 2: entry_addr (userspace main(int argc, char **argv) address)
 *     Word 3: flags      (0=standard userspace tool)
 */

#define MEXE_MAGIC      0x4D455845
#define MEXE_MAGIC_SH   0x4D455832 /* "MEX2": SHRAM USER_WIN_A executable */
#define MEXE_MAGIC_RES  0x4D585232 /* "MXR2": resource-aware executable */
#define MEXT_MAGIC      0x4D455854
#define MEXE_HDR_WORDS  4
#define MEXE_RES_HDR_WORDS 8
#define MEXE_RES_REQ_WORDS 7
#define MEXE_RES_MAX_REQS  4
#define MEXE_RES_AUTO_WIN  255
#define MEXE_RES_F_SHRAM   1
#define MEXE_RES_F_PORTAL  2
#define MEXE_MAX_WORDS  508

typedef struct {
    int class_id, minimum, preferred, maximum;
    int first_window, flags, capabilities;
} mexe_resource_req_t;
#ifdef __MAYN64__
#define MEXE_SHRAM_BASE 0x6000000000000
#define MEXE_SHRAM_MAX  0x100000   /* up to 1Mw (8 MB) per MEX2 binary */
#else
#define MEXE_SHRAM_BASE 0x600000
#define MEXE_SHRAM_MAX  0x80000    /* up to 512Kw (2 MB) per MEX2 binary */
#endif

#endif
