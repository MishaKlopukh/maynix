#ifndef MAYNIX_BANK_LAYOUT_H
#define MAYNIX_BANK_LAYOUT_H

/* Offsets are in shared-RAM words. A negative result means unavailable. */
static int bank_layout_offset(int words, int bank_words, int index) {
    if (index < 0) return -1;
    if (words >= 0xF000 && words < 0x40000) {
        int off = 0x8000 + index * 4096;
        return off < 0xF000 && off <= words - 4096 ? off : -1;
    }
    if (words >= 0x40000 && words < 0x140000) {
        int off = index * 4096;
        return off < 0x10000 ? words - 0x18000 + off : -1;
    }
    if (words >= 0x140000 && words < 0x1000000) {
        int off = index * bank_words;
        return off < 0x20000 ? words - 0x40000 + off : -1;
    }
    if (words >= 0x1000000) {
        int off = 0xE20000 + index * bank_words;
        return off <= words - bank_words ? off : -1;
    }
    return -1;
}
#endif
