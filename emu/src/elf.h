/* SPDX-License-Identifier: MIT */
#ifndef EMU_ELF_H
#define EMU_ELF_H
#include <stdint.h>
typedef struct { char *name; uint32_t addr, size; int func; } sym_t;
extern sym_t *syms;
extern int nsyms;
int elf_load(const char *path, uint32_t *entry);
extern int elf_symbols_only;                 /* elf_load: the symbols, not the sections */
const sym_t *sym_find(const char *name);
uint32_t sym_addr(const char *name);       /* exits when missing */
int sym_func_at(uint32_t a);
const char *sym_func_name(int i);
uint32_t sym_func_addr(int i);
int sym_nfuncs(void);
#endif
