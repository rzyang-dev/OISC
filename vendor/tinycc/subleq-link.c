#ifdef TARGET_DEFS_ONLY

#define EM_TCC_TARGET EM_NONE

#define R_SUBLEQ_32 1
#define R_SUBLEQ_JUMP_SLOT 2

#define R_DATA_32   R_SUBLEQ_32
#define R_DATA_PTR  R_SUBLEQ_32
#define R_JMP_SLOT  R_SUBLEQ_JUMP_SLOT
#define R_GLOB_DAT  R_SUBLEQ_32
#define R_COPY      R_SUBLEQ_32
#define R_RELATIVE  R_SUBLEQ_32

#define R_NUM       3

#define ELF_START_ADDR 0
#define ELF_PAGE_SIZE  4096

#define PCRELATIVE_DLLPLT 0
#define RELOCATE_DLLPLT 0

#else

#include "tcc.h"

#ifdef NEED_RELOC_TYPE
ST_FUNC int code_reloc(int reloc_type)
{
    if (reloc_type == R_SUBLEQ_32)
        return 0;
    if (reloc_type == R_SUBLEQ_JUMP_SLOT)
        return 1;
    return -1;
}

ST_FUNC int gotplt_entry_type(int reloc_type)
{
    if (reloc_type == R_SUBLEQ_32 ||
        reloc_type == R_SUBLEQ_JUMP_SLOT)
        return NO_GOTPLT_ENTRY;
    return -1;
}
#endif

#ifdef NEED_BUILD_GOT
ST_FUNC unsigned create_plt_entry(TCCState *s1, unsigned got_offset,
                                  struct sym_attr *attr)
{
    (void)s1;
    (void)got_offset;
    (void)attr;
    tcc_error_noabort("SUBLEQ: PLT entries are not supported");
    return 0;
}

ST_FUNC void relocate_plt(TCCState *s1)
{
    (void)s1;
}
#endif

ST_FUNC void relocate(TCCState *s1, ElfW_Rel *rel, int type,
                      unsigned char *ptr, addr_t addr, addr_t val)
{
    (void)s1;
    (void)rel;
    (void)addr;
    switch (type) {
    case R_SUBLEQ_32:
        add32le(ptr, (uint32_t)val);
        return;
    case R_SUBLEQ_JUMP_SLOT:
        write32le(ptr, (uint32_t)val);
        return;
    default:
        tcc_error_noabort("unsupported SUBLEQ relocation type %d", type);
    }
}

#endif
