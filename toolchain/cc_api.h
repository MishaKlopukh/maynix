#ifndef MAYNIX_CC_API_H
#define MAYNIX_CC_API_H

int maynix_cc_compile_obj(const char *src_text, int out_ino, int opt_lvl);
int maynix_cc_compile_mobj(const char *src_text, int out_ino, int opt_lvl);
int maynix_as_assemble_obj(const char *src_text, int out_ino);
int maynix_as_assemble_mobj(const char *src_text, int out_ino);
int maynix_ld_link_mexe(int *in_inos, int n_in, int out_ino);

#endif
