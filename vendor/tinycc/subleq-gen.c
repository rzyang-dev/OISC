#ifdef TARGET_DEFS_ONLY

#define NB_REGS 8

#define RC_INT   0x0001
#define RC_FLOAT 0x0000
#define RC_R(n)  (1u << (1 + (n)))
#define RC_IRET  RC_R(0)
#define RC_IRE2  RC_R(1)
#define RC_FRET  RC_R(0)
#define RC_FRE2  RC_R(1)

#define REG_IRET 0
#define REG_IRE2 1
#define REG_FRET 0
#define REG_FRE2 1

#define PTR_SIZE 4
#define LDOUBLE_SIZE 8
#define LDOUBLE_ALIGN 4
#define MAX_ALIGN 4

#else

#define USING_GLOBALS
#include "tcc.h"
#include <assert.h>

#define SQ_WORD_SIZE 4
#define SQ_INSN_SIZE 12
#define SQ_IO_INPUT  0xffffffffu
#define SQ_IO_OUTPUT 0xffffffffu
#define SQ_IO_EXIT   0xfffffffeu
#define SQ_STREAM_ID 0xfffffff0u
#define SQ_SHARED_BASE 0xffffffd0u
#define SQ_SHARED_SIZE 0xffffffd1u
#define SQ_MP_BASE   0xff000000u
#define SQ_MEMORY_SIZE 0x01000000u
#define SQ_DATA_LIMIT  0x00300000u
#define SQ_ARG_BASE    0x00800000u
#define SQ_RET_SLOT    0x00810000u
#define SQ_CMP_VALUE   0x00810004u
#define SQ_FP          0x00810008u
#define SQ_SP          0x0081000cu
#define SQ_VARARG_COUNT 0x00810010u
#define SQ_VARARG_BASE  0x00a00000u
#define SQ_INCOMING_BASE 0x00a80000u
#define SQ_STACK_TOP   0x00f00000u
#define SQ_STACK_BASE  0x00d00000u
#define SQ_FRAME_SIZE  0x00001000u
#define SQ_FRAME_OLD_FP 0u
#define SQ_FRAME_RET    4u
#define SQ_FRAME_ARGS   8u
#define SQ_REG_BASE    0x00c00000u
#define SQ_TMP0        0x00c10000u
#define SQ_TMP1        0x00c10004u
#define SQ_TMP2        0x00c10008u
#define SQ_TMP3        0x00c1000cu
#define SQ_TMP4        0x00c10010u
#define SQ_TMP5        0x00c10014u
#define SQ_TMP6        0x00c10018u
#define SQ_TMP7        0x00c1001cu
#define SQ_TMP8        0x00c10020u
#define SQ_TMP9        0x00c10024u
#define SQ_TMP10       0x00c10028u
#define SQ_TMP11       0x00c1002cu
#define SQ_TMP12       0x00c10030u
#define SQ_TMP13       0x00c10034u
#define SQ_TMP14       0x00c10038u
#define SQ_TMP15       0x00c1003cu
#define SQ_TMP16       0x00c10040u
#define SQ_TMP17       0x00c10044u
#define SQ_TMP18       0x00c10048u
#define SQ_TMP19       0x00c1004cu
#define SQ_TMP20       0x00c10050u
#define SQ_DIV_ARG     0x00c10054u
#define SQ_DIV_RET     0x00c10058u
#define SQ_DIV_CARRY   0x00c1005cu
#define SQ_DIV_DIVIDEND 0x00c10064u
#define SQ_DIV_QUOT    0x00c10068u
#define SQ_DIV_REM     0x00c1006cu
#define SQ_DIV_DIVISOR 0x00c10070u
#define SQ_DIV_LHS     0x00c10074u
#define SQ_DIV_CALL_RET 0x00c10078u
#define SQ_DIV_SIGN_A  0x00c1007cu
#define SQ_DIV_SIGN_B  0x00c10080u
#define SQ_REG(r)      (SQ_REG_BASE + (uint32_t)(r) * SQ_WORD_SIZE)

ST_DATA const char * const target_machine_defs =
    "__SUBLEQ__\0"
    "__OISC__\0"
    ;

ST_DATA const int reg_classes[NB_REGS] = {
    RC_INT | RC_R(0),
    RC_INT | RC_R(1),
    RC_INT | RC_R(2),
    RC_INT | RC_R(3),
    RC_INT | RC_R(4),
    RC_INT | RC_R(5),
    RC_INT | RC_R(6),
    RC_INT | RC_R(7),
};

struct SqRef {
    uint32_t value;
    Sym *sym;
    int addend;
};

struct SqHeader {
    char magic[8];
    uint32_t version;
    uint32_t model;
    uint32_t entry;
    uint32_t image_size;
    uint32_t memory_size;
    uint32_t flags;
    uint32_t reserved[2];
};

static Sym *sq_frame_size_sym;
static Sym *sq_frame_half_sym;
static unsigned long sq_frame_size_offset;
static unsigned long sq_frame_half_offset;
static uint32_t sq_frame_param_end;
static Sym sq_pow_syms[32];
static int sq_pow_indices[32];
static Section *sq_pow_symtab;

static int sq_define_if_undefined(const char *name, int offset);
static int sq_helper_needed(const char *name);
static int sq_find_symbol(const char *name);
static Sym *sq_get_pow(int bit);
static void sq_emit_signed_compare_body(int op, int diff_reg);
static void sq_emit_unsigned_compare_body(int op, int diff_reg);
static void sq_emit_eq_helper_body(int invert);
static void sq_emit_sign_bit(int reg, int bit_reg);

enum {
    SQ_NAMED_MASK8,
    SQ_NAMED_MASK16,
    SQ_NAMED_MASK8_HI,
    SQ_NAMED_MASK16_HI,
    SQ_NAMED_VARARG_BASE,
    SQ_NAMED_COUNT
};

struct SqNamedConst {
    const char *name;
    uint32_t value;
    int index;
    Sym sym;
};

static struct SqNamedConst sq_named_consts[SQ_NAMED_COUNT] = {
    { "__sq_mask8", 0x000000ffu, 0, {0} },
    { "__sq_mask16", 0x0000ffffu, 0, {0} },
    { "__sq_mask8_hi", 0xffffff00u, 0, {0} },
    { "__sq_mask16_hi", 0xffff0000u, 0, {0} },
    { "__sq_vararg_base", 0x00a00000u, 0, {0} },
};
static Section *sq_named_symtab;
static Sym sq_text_base_sym;
static int sq_text_base_index;
static Section *sq_text_base_symtab;

static struct SqRef sq_imm(uint32_t value)
{
    struct SqRef r;
    r.value = value;
    r.sym = NULL;
    r.addend = 0;
    return r;
}

static struct SqRef sq_sym(Sym *sym, int addend)
{
    struct SqRef r;
    r.value = 0;
    r.sym = sym;
    r.addend = addend;
    return r;
}

static Sym *sq_get_text_base(void)
{
    if (sq_text_base_symtab != symtab_section) {
        sq_text_base_symtab = symtab_section;
        sq_text_base_index = 0;
    }
    if (!sq_text_base_index) {
        sq_text_base_index =
            set_elf_sym(symtab_section, 0, 0,
                        ELFW(ST_INFO)(STB_LOCAL, STT_NOTYPE), 0,
                        text_section->sh_num, "__sq_text_base");
    }
    memset(&sq_text_base_sym, 0, sizeof(sq_text_base_sym));
    sq_text_base_sym.c = sq_text_base_index;
    sq_text_base_sym.type.t = VT_INT;
    return &sq_text_base_sym;
}

static struct SqRef sq_code(uint32_t addr)
{
    if (tcc_state && tcc_state->output_type == TCC_OUTPUT_OBJ)
        return sq_sym(sq_get_text_base(), (int)addr);
    return sq_imm(addr);
}

static void sq_write_code_word(unsigned long offset, uint32_t value)
{
    Sym *base;

    if (tcc_state && tcc_state->output_type == TCC_OUTPUT_OBJ) {
        base = sq_get_text_base();
        if (!base->c)
            put_extern_sym(base, NULL, 0, 0);
        put_elf_reloc(symtab_section, cur_text_section, offset,
                      R_SUBLEQ_32, base->c);
    }
    write32le(cur_text_section->data + offset, value);
}

static void sq_emit32(uint32_t value)
{
    if (nocode_wanted)
        return;
    if (ind + SQ_WORD_SIZE > cur_text_section->data_allocated)
        section_realloc(cur_text_section, ind + SQ_WORD_SIZE);
    write32le(cur_text_section->data + ind, value);
    ind += SQ_WORD_SIZE;
}

static void sq_emit_ref(struct SqRef r)
{
    if (nocode_wanted)
        return;
    if (r.sym)
        greloc(cur_text_section, r.sym, ind, R_SUBLEQ_32);
    sq_emit32(r.sym ? (uint32_t)r.addend : r.value);
}

static int sq_ins(struct SqRef a, struct SqRef b, struct SqRef c)
{
    int pos = ind;
    sq_emit_ref(a);
    sq_emit_ref(b);
    sq_emit_ref(c);
    return pos;
}

static void sq_zero(uint32_t cell)
{
    sq_ins(sq_imm(cell), sq_imm(cell), sq_code(ind + SQ_INSN_SIZE));
}

static void sq_zero_code(uint32_t cell)
{
    sq_ins(sq_code(cell), sq_code(cell), sq_code(ind + SQ_INSN_SIZE));
}

static void sq_zero_sym(Sym *sym, int addend)
{
    struct SqRef ref = sq_sym(sym, addend);
    sq_ins(ref, ref, sq_code(ind + SQ_INSN_SIZE));
}

static void sq_sub(uint32_t dst, uint32_t src)
{
    sq_ins(sq_imm(src), sq_imm(dst), sq_code(ind + SQ_INSN_SIZE));
}

static void sq_sub_code_dst(uint32_t dst, uint32_t src)
{
    sq_ins(sq_imm(src), sq_code(dst), sq_code(ind + SQ_INSN_SIZE));
}

static void sq_add_raw(uint32_t dst, uint32_t src)
{
    sq_zero(SQ_TMP5);
    sq_sub(SQ_TMP5, src);
    sq_sub(dst, SQ_TMP5);
}

static void sq_copy_raw(uint32_t dst, uint32_t src)
{
    sq_zero(dst);
    sq_add_raw(dst, src);
}

static void sq_copy_sym(uint32_t dst, Sym *sym, int addend)
{
    sq_zero(dst);
    sq_zero(SQ_TMP5);
    sq_ins(sq_sym(sym, addend), sq_imm(SQ_TMP5),
           sq_code(ind + SQ_INSN_SIZE));
    sq_sub(dst, SQ_TMP5);
}

static void sq_load_sym(uint32_t dst, Sym *sym, int addend)
{
    unsigned long off = data_section->data_offset;
    uint8_t *p = section_ptr_add(data_section, SQ_WORD_SIZE);
    CType type;
    Sym *ref;

    write32le(p, (uint32_t)addend);
    greloc(data_section, sym, off, R_SUBLEQ_32);
    type.t = VT_INT;
    type.ref = NULL;
    ref = get_sym_ref(&type, data_section, off, SQ_WORD_SIZE);
    sq_copy_sym(dst, ref, 0);
}

static void sq_store_raw(uint32_t dst, uint32_t src)
{
    sq_zero(dst);
    sq_zero(SQ_TMP5);
    sq_ins(sq_imm(src), sq_imm(SQ_TMP5), sq_code(ind + SQ_INSN_SIZE));
    sq_sub(dst, SQ_TMP5);
}

static void sq_store_sym(Sym *sym, int addend, uint32_t src)
{
    struct SqRef ref = sq_sym(sym, addend);
    sq_zero_sym(sym, addend);
    sq_zero(SQ_TMP5);
    sq_ins(sq_imm(src), sq_imm(SQ_TMP5), sq_code(ind + SQ_INSN_SIZE));
    sq_ins(sq_imm(SQ_TMP5), ref, sq_code(ind + SQ_INSN_SIZE));
}

static int sq_jmp_chain(int link)
{
    int pos = ind + 8;
    if (nocode_wanted)
        return link;
    sq_ins(sq_imm(SQ_TMP7), sq_imm(SQ_TMP7), sq_imm((uint32_t)link));
    return pos;
}

static int sq_jmp_code(uint32_t target)
{
    int pos = ind + 8;
    if (nocode_wanted)
        return 0;
    sq_ins(sq_imm(SQ_TMP7), sq_imm(SQ_TMP7), sq_code(target));
    return pos;
}

static int sq_branch_le_cell(uint32_t cell, int link)
{
    int pos;
    if (nocode_wanted)
        return link;
    sq_zero(SQ_TMP8);
    sq_copy_raw(SQ_TMP9, cell);
    pos = ind + 8;
    sq_ins(sq_imm(SQ_TMP8), sq_imm(SQ_TMP9), sq_imm((uint32_t)link));
    return pos;
}

static Sym *sq_make_const(uint32_t value)
{
    unsigned long off = rodata_section->data_offset;
    uint8_t *p = section_ptr_add(rodata_section, SQ_WORD_SIZE);
    CType type;
    write32le(p, value);
    type.t = VT_INT;
    type.ref = NULL;
    return get_sym_ref(&type, rodata_section, off, SQ_WORD_SIZE);
}

static Sym *sq_make_data_const(uint32_t value, unsigned long *offset)
{
    CType type;

    *offset = data_section->data_offset;
    {
        uint8_t *p = section_ptr_add(data_section, SQ_WORD_SIZE);
        write32le(p, value);
    }
    type.t = VT_INT;
    type.ref = NULL;
    return get_sym_ref(&type, data_section, *offset, SQ_WORD_SIZE);
}

static int sq_set_local_data_sym(const char *name, unsigned long offset)
{
    return set_elf_sym(symtab_section, offset, SQ_WORD_SIZE,
                       ELFW(ST_INFO)(STB_LOCAL, STT_OBJECT), 0,
                       data_section->sh_num, name);
}

static Sym *sq_get_one(void)
{
    static Sym one_sym;
    static Section *one_symtab;
    static int one_index;

    if (one_symtab != symtab_section) {
        one_symtab = symtab_section;
        one_index = 0;
    }
    if (!one_index) {
        unsigned long off = data_section->data_offset;
        uint8_t *p = section_ptr_add(data_section, SQ_WORD_SIZE);
        write32le(p, 1);
        one_index = sq_set_local_data_sym("__sq_one", off);
    }
    memset(&one_sym, 0, sizeof(one_sym));
    one_sym.c = one_index;
    one_sym.type.t = VT_INT;
    return &one_sym;
}

static Sym *sq_get_internal_shr(void)
{
    static Sym sym;
    static Section *symtab;
    static int index;

    if (symtab != symtab_section) {
        symtab = symtab_section;
        index = 0;
    }
    if (!index) {
        index = sq_find_symbol("__sq_internal_shr_v1");
        if (!index)
            index = set_elf_sym(symtab_section, 0, 0,
                                ELFW(ST_INFO)(STB_GLOBAL, STT_NOTYPE),
                                SHN_UNDEF, SHN_UNDEF,
                                "__sq_internal_shr_v1");
    }
    memset(&sym, 0, sizeof(sym));
    sym.c = index;
    sym.type.t = VT_FUNC;
    return &sym;
}

static Sym *sq_get_mp_base(void)
{
    static Sym sym;
    static Section *symtab;
    static int index;

    if (symtab != symtab_section) {
        symtab = symtab_section;
        index = 0;
    }
    if (!index) {
        unsigned long off = data_section->data_offset;
        uint8_t *p = section_ptr_add(data_section, SQ_WORD_SIZE);
        write32le(p, SQ_MP_BASE);
        index = sq_set_local_data_sym("__sq_mp_base", off);
    }
    memset(&sym, 0, sizeof(sym));
    sym.c = index;
    sym.type.t = VT_INT;
    return &sym;
}

enum {
    SQ_MB_SEND,
    SQ_MB_RECV,
    SQ_MB_SEND_CHANNEL,
    SQ_MB_RECV_CHANNEL,
    SQ_MB_COUNT
};

static Sym *sq_get_mailbox_patch(int kind, uint32_t value)
{
    static Sym syms[SQ_MB_COUNT];
    static Section *symtab;
    static int indices[SQ_MB_COUNT];
    static unsigned long offsets[SQ_MB_COUNT];
    static const char *const names[SQ_MB_COUNT] = {
        "__sq_send_patch",
        "__sq_recv_patch",
        "__sq_send_channel_patch",
        "__sq_recv_channel_patch",
    };
    unsigned index = (unsigned)kind;

    if (symtab != symtab_section) {
        symtab = symtab_section;
        memset(indices, 0, sizeof(indices));
    }
    if (!indices[index]) {
        unsigned long off = data_section->data_offset;
        section_ptr_add(data_section, SQ_WORD_SIZE);
        offsets[index] = off;
        indices[index] = sq_set_local_data_sym(names[index], off);
    }
    write32le(data_section->data + offsets[index], value);
    memset(&syms[index], 0, sizeof(syms[index]));
    syms[index].c = indices[index];
    syms[index].type.t = VT_INT;
    return &syms[index];
}

static void sq_validate_stream_index(uint32_t port_cell, int limit_bit,
                                     int invalid_bit)
{
    int invalid_low;
    int invalid_high;
    int valid;

    sq_copy_raw(SQ_TMP4, port_cell);
    sq_copy_sym(SQ_TMP6, sq_get_one(), 0);
    sq_add_raw(SQ_TMP4, SQ_TMP6);
    invalid_low = sq_branch_le_cell(SQ_TMP4, 0);

    sq_copy_sym(SQ_TMP4, sq_get_pow(limit_bit), 0);
    sq_sub(SQ_TMP4, port_cell);
    invalid_high = sq_branch_le_cell(SQ_TMP4, 0);
    valid = sq_jmp_chain(0);

    gsym(invalid_low);
    gsym(invalid_high);
    sq_copy_sym(port_cell, sq_get_pow(invalid_bit), 0);
    gsym(valid);
}

static Sym *sq_get_internal_udivmod(void)
{
    static Sym sym;
    static Section *symtab;
    static int index;

    if (symtab != symtab_section) {
        symtab = symtab_section;
        index = 0;
    }
    if (!index) {
        index = sq_find_symbol("__sq_internal_udivmod_v1");
        if (!index)
            index = set_elf_sym(symtab_section, 0, 0,
                                ELFW(ST_INFO)(STB_GLOBAL, STT_NOTYPE),
                                SHN_UNDEF, SHN_UNDEF,
                                "__sq_internal_udivmod_v1");
    }
    memset(&sym, 0, sizeof(sym));
    sym.c = index;
    sym.type.t = VT_FUNC;
    return &sym;
}

static Sym *sq_get_internal_uge(void)
{
    static Sym sym;
    static Section *symtab;
    static int index;

    if (symtab != symtab_section) {
        symtab = symtab_section;
        index = 0;
    }
    if (!index) {
        index = sq_find_symbol("__sq_internal_uge_v1");
        if (!index)
            index = set_elf_sym(symtab_section, 0, 0,
                                ELFW(ST_INFO)(STB_GLOBAL, STT_NOTYPE),
                                SHN_UNDEF, SHN_UNDEF,
                                "__sq_internal_uge_v1");
    }
    memset(&sym, 0, sizeof(sym));
    sym.c = index;
    sym.type.t = VT_FUNC;
    return &sym;
}

static Sym *sq_get_stack_top(void)
{
    static Sym top_sym;
    static Section *top_symtab;
    static int top_index;

    if (top_symtab != symtab_section) {
        top_symtab = symtab_section;
        top_index = 0;
    }
    if (!top_index) {
        unsigned long off = data_section->data_offset;
        uint8_t *p = section_ptr_add(data_section, SQ_WORD_SIZE);
        write32le(p, SQ_STACK_TOP);
        top_index = sq_set_local_data_sym("__sq_stack_top", off);
    }
    memset(&top_sym, 0, sizeof(top_sym));
    top_sym.c = top_index;
    top_sym.type.t = VT_INT;
    return &top_sym;
}

static Sym *sq_get_pow(int bit)
{
    char name[32];

    if (bit < 0 || bit >= 32)
        tcc_error("SUBLEQ: invalid bit index");
    if (sq_pow_symtab != symtab_section) {
        sq_pow_symtab = symtab_section;
        memset(sq_pow_indices, 0, sizeof(sq_pow_indices));
    }
    if (!sq_pow_indices[bit]) {
        unsigned long off = data_section->data_offset;
        uint8_t *p = section_ptr_add(data_section, SQ_WORD_SIZE);
        snprintf(name, sizeof(name), "__sq_pow2_%d", bit);
        write32le(p, (uint32_t)1u << bit);
        sq_pow_indices[bit] = sq_set_local_data_sym(name, off);
    }
    memset(&sq_pow_syms[bit], 0, sizeof(sq_pow_syms[bit]));
    sq_pow_syms[bit].c = sq_pow_indices[bit];
    sq_pow_syms[bit].type.t = VT_INT;
    return &sq_pow_syms[bit];
}

static Sym *sq_get_named_const(int which)
{
    struct SqNamedConst *c;

    if (which < 0 || which >= SQ_NAMED_COUNT)
        tcc_error("SUBLEQ: invalid named constant");
    if (sq_named_symtab != symtab_section) {
        int i;
        sq_named_symtab = symtab_section;
        for (i = 0; i < SQ_NAMED_COUNT; i++)
            sq_named_consts[i].index = 0;
    }
    c = &sq_named_consts[which];
    if (!c->index) {
        unsigned long off = data_section->data_offset;
        uint8_t *p = section_ptr_add(data_section, SQ_WORD_SIZE);
        write32le(p, c->value);
        c->index = sq_set_local_data_sym(c->name, off);
    }
    memset(&c->sym, 0, sizeof(c->sym));
    c->sym.c = c->index;
    c->sym.type.t = VT_INT;
    return &c->sym;
}

static void sq_load_imm(int reg, uint32_t value)
{
    if (value == 0) {
        sq_zero(SQ_REG(reg));
    } else if (value == 1) {
        sq_copy_sym(SQ_REG(reg), sq_get_one(), 0);
    } else {
        sq_copy_sym(SQ_REG(reg), sq_make_const(value), 0);
    }
}

static void sq_set_one(void)
{
    sq_copy_sym(SQ_CMP_VALUE, sq_get_one(), 0);
}

static void sq_add_constant(uint32_t cell, int value)
{
    if (value == 0)
        return;
    sq_copy_sym(SQ_TMP0, sq_make_const((uint32_t)(value < 0 ? -value : value)), 0);
    if (value < 0)
        sq_sub(cell, SQ_TMP0);
    else
        sq_add_raw(cell, SQ_TMP0);
}

static void sq_set_cell_imm(uint32_t cell, uint32_t value)
{
    sq_zero(cell);
    if (value) {
        sq_copy_sym(SQ_TMP0, sq_make_const(value), 0);
        sq_add_raw(cell, SQ_TMP0);
    }
}

static void sq_frame_address(int offset, uint32_t out_cell)
{
    if (offset < -(int)(SQ_FRAME_SIZE / 2) ||
        offset >= (int)(SQ_FRAME_SIZE / 2))
        tcc_error("SUBLEQ: function frame exceeds %u bytes",
                  (unsigned)SQ_FRAME_SIZE);
    sq_copy_raw(out_cell, SQ_FP);
    sq_add_constant(out_cell, offset);
}

static void sq_load_indirect_to(uint32_t dst, uint32_t addr_cell)
{
    int start = ind;
    uint32_t patch_a = (uint32_t)start + 5 * SQ_INSN_SIZE;

    sq_zero(dst);
    sq_zero(SQ_TMP0);
    sq_sub(SQ_TMP0, addr_cell);
    sq_zero_code(patch_a);
    sq_sub_code_dst(patch_a, SQ_TMP0);
    sq_ins(sq_code(patch_a), sq_imm(dst), sq_code(ind + SQ_INSN_SIZE));

    sq_zero(SQ_TMP1);
    sq_sub(SQ_TMP1, dst);
    sq_copy_raw(dst, SQ_TMP1);
}

static void sq_load_indirect(int dst_reg, uint32_t addr_cell)
{
    sq_load_indirect_to(SQ_REG(dst_reg), addr_cell);
}

static void sq_store_indirect_from(uint32_t addr_cell, uint32_t src)
{
    int start = ind;
    uint32_t patch_a = (uint32_t)start + 8 * SQ_INSN_SIZE;
    uint32_t patch_b = patch_a + SQ_WORD_SIZE;
    uint32_t patch_b2 = (uint32_t)start + 11 * SQ_INSN_SIZE + SQ_WORD_SIZE;

    sq_zero(SQ_TMP0);
    sq_sub(SQ_TMP0, addr_cell);
    sq_zero_code(patch_a);
    sq_sub_code_dst(patch_a, SQ_TMP0);
    sq_zero_code(patch_b);
    sq_sub_code_dst(patch_b, SQ_TMP0);
    sq_zero_code(patch_b2);
    sq_sub_code_dst(patch_b2, SQ_TMP0);
    sq_ins(sq_code(patch_a), sq_code(patch_b), sq_code(ind + SQ_INSN_SIZE));

    sq_zero(SQ_TMP1);
    sq_sub(SQ_TMP1, src);
    sq_ins(sq_imm(SQ_TMP1), sq_code(patch_b2), sq_code(ind + SQ_INSN_SIZE));
}

static void sq_store_indirect(uint32_t addr_cell, int src_reg)
{
    sq_store_indirect_from(addr_cell, SQ_REG(src_reg));
}

static void sq_jump_dynamic(uint32_t target_cell)
{
    int start = ind;
    uint32_t patch_c = (uint32_t)start + 4 * SQ_INSN_SIZE + 8;

    sq_zero_code(patch_c);
    sq_zero(SQ_TMP0);
    sq_sub(SQ_TMP0, target_cell);
    sq_sub_code_dst(patch_c, SQ_TMP0);
    sq_ins(sq_imm(SQ_TMP7), sq_imm(SQ_TMP7), sq_code(patch_c));
}

static uint32_t sq_emit_call_common(struct SqRef target, int dynamic)
{
    int start = ind;
    int a_operand = start + SQ_INSN_SIZE;
    uint32_t k_word;
    uint32_t ret_pc;

    sq_zero(SQ_TMP0);
    sq_ins(sq_imm(0), sq_imm(SQ_TMP0), sq_code(ind + SQ_INSN_SIZE));
    sq_zero(SQ_RET_SLOT);
    sq_sub(SQ_RET_SLOT, SQ_TMP0);

    if (dynamic)
        sq_jump_dynamic(target.value);
    else
        sq_ins(sq_imm(SQ_TMP7), sq_imm(SQ_TMP7), target);

    k_word = (uint32_t)ind;
    sq_emit32(0);
    ret_pc = (uint32_t)ind;
    sq_write_code_word((unsigned long)a_operand, k_word);
    sq_write_code_word((unsigned long)k_word, ret_pc);
    return ret_pc;
}

static uint32_t sq_emit_call_sym(Sym *sym, int addend)
{
    return sq_emit_call_common(sq_sym(sym, addend), 0);
}

static uint32_t sq_emit_call_reg(int reg)
{
    return sq_emit_call_common(sq_imm(SQ_REG(reg)), 1);
}

static void sq_call_binary_helper(const char *name)
{
    Sym *helper;

    save_regs(2);
    sq_store_raw(SQ_ARG_BASE, SQ_REG(vtop[-1].r));
    sq_store_raw(SQ_ARG_BASE + SQ_WORD_SIZE, SQ_REG(vtop[0].r));
    helper = external_global_sym(tok_alloc_const(name), &func_old_type);
    sq_emit_call_sym(helper, 0);
    vtop--;
    vtop->r = REG_IRET;
    vtop->r2 = VT_CONST;
    vtop->sym = NULL;
}

static void sq_call_compare_helper(const char *name, int op)
{
    Sym *helper;

    sq_store_raw(SQ_ARG_BASE, SQ_REG(vtop[-1].r));
    sq_store_raw(SQ_ARG_BASE + SQ_WORD_SIZE, SQ_REG(vtop[0].r));
    helper = external_global_sym(tok_alloc_const(name), &func_old_type);
    sq_emit_call_sym(helper, 0);
    vtop--;
    vset_VT_CMP(op);
    vtop->cmp_r = (unsigned short)op;
}

static int sq_cond_complement(int op)
{
    switch (op) {
    case TOK_EQ: return TOK_NE;
    case TOK_NE: return TOK_EQ;
    case TOK_LT: return TOK_GE;
    case TOK_GE: return TOK_LT;
    case TOK_LE: return TOK_GT;
    case TOK_GT: return TOK_LE;
    case TOK_ULT: return TOK_UGE;
    case TOK_UGE: return TOK_ULT;
    case TOK_ULE: return TOK_UGT;
    case TOK_UGT: return TOK_ULE;
    default: return -1;
    }
}

static int sq_cmp_op(int op)
{
    switch (op) {
    case TOK_ULT: return TOK_LT;
    case TOK_ULE: return TOK_LE;
    case TOK_UGT: return TOK_GT;
    case TOK_UGE: return TOK_GE;
    default: return op;
    }
}

static void sq_emit_eq(int left, int right)
{
    int nonpositive;
    int not_equal;
    int done;

    sq_zero(SQ_CMP_VALUE);
    sq_copy_raw(SQ_TMP4, SQ_REG(left));
    sq_sub(SQ_TMP4, SQ_REG(right));
    nonpositive = sq_branch_le_cell(SQ_TMP4, 0);
    done = sq_jmp_chain(0);
    gsym(nonpositive);
    sq_copy_sym(SQ_TMP0, sq_get_one(), 0);
    sq_add_raw(SQ_TMP4, SQ_TMP0);
    not_equal = sq_branch_le_cell(SQ_TMP4, 0);
    sq_set_one();
    gsym(not_equal);
    gsym(done);
}

static void sq_emit_compare(int op, int left, int right)
{
    int le, done;

    sq_zero(SQ_CMP_VALUE);
    op = sq_cmp_op(op);
    switch (op) {
    case TOK_EQ:
        sq_emit_eq(left, right);
        return;
    case TOK_NE:
        sq_emit_eq(left, right);
        sq_copy_raw(SQ_TMP6, SQ_CMP_VALUE);
        sq_set_one();
        sq_sub(SQ_CMP_VALUE, SQ_TMP6);
        return;
    case TOK_LE:
        sq_copy_raw(SQ_TMP0, SQ_REG(left));
        sq_copy_raw(SQ_TMP1, SQ_REG(right));
        sq_sub(SQ_TMP0, SQ_TMP1);
        le = sq_branch_le_cell(SQ_TMP0, 0);
        done = sq_jmp_chain(0);
        gsym(le);
        sq_set_one();
        gsym(done);
        return;
    case TOK_LT:
        sq_copy_raw(SQ_TMP0, SQ_REG(left));
        sq_copy_raw(SQ_TMP1, SQ_REG(right));
        sq_sub(SQ_TMP1, SQ_TMP0);
        le = sq_branch_le_cell(SQ_TMP1, 0);
        sq_set_one();
        done = sq_jmp_chain(0);
        gsym(le);
        gsym(done);
        return;
    case TOK_GT:
        sq_emit_compare(TOK_LT, right, left);
        return;
    case TOK_GE:
        sq_emit_compare(TOK_LE, right, left);
        return;
    default:
        tcc_error("SUBLEQ: unsupported comparison");
    }
}

static void sq_emit_bit_from_cmp(int reg)
{
    int skip;

    sq_zero(SQ_REG(reg));
    skip = sq_branch_le_cell(SQ_CMP_VALUE, 0);
    sq_copy_sym(SQ_REG(reg), sq_get_one(), 0);
    gsym(skip);
}

static void sq_emit_sign_bit(int reg, int bit_reg)
{
    Sym *one = sq_get_one();
    int negative;
    int ambiguous;
    int ordinary_negative;
    int positive;
    int done;

    sq_zero(SQ_REG(bit_reg));

    sq_copy_raw(SQ_TMP6, SQ_REG(reg));
    sq_copy_sym(SQ_TMP7, one, 0);
    sq_add_raw(SQ_TMP6, SQ_TMP7);
    negative = sq_branch_le_cell(SQ_TMP6, 0);
    done = sq_jmp_chain(0);

    /*
     * x+1 <= 0 identifies negative values, but also INT_MAX after wrap.
     * x-1 <= 0 separates ordinary negatives from INT_MIN and INT_MAX.
     */
    gsym(negative);
    sq_copy_raw(SQ_TMP6, SQ_REG(reg));
    sq_copy_sym(SQ_TMP7, one, 0);
    sq_sub(SQ_TMP6, SQ_TMP7);
    ordinary_negative = sq_branch_le_cell(SQ_TMP6, 0);
    ambiguous = sq_jmp_chain(0);

    gsym(ordinary_negative);
    sq_copy_sym(SQ_REG(bit_reg), one, 0);
    done = sq_jmp_chain(done);

    /*
     * Only INT_MIN and INT_MAX reach this path.  2*INT_MIN+1 is positive,
     * while 2*INT_MAX+1 is negative after wrap.
     */
    gsym(ambiguous);
    sq_copy_raw(SQ_TMP6, SQ_REG(reg));
    sq_add_raw(SQ_TMP6, SQ_TMP6);
    sq_copy_sym(SQ_TMP7, one, 0);
    sq_add_raw(SQ_TMP6, SQ_TMP7);
    positive = sq_branch_le_cell(SQ_TMP6, 0);
    sq_copy_sym(SQ_REG(bit_reg), one, 0);
    done = sq_jmp_chain(done);

    gsym(positive);
    gsym(done);
}

static void sq_emit_extract_bit(int reg, int bit, int bit_reg)
{
    Sym *pow = sq_get_pow(bit);
    int present;
    int skip;

    if (bit == 31) {
        sq_emit_sign_bit(reg, bit_reg);
        return;
    }
    sq_zero(SQ_REG(bit_reg));
    sq_copy_sym(SQ_TMP0, pow, 0);
    sq_sub(SQ_TMP0, SQ_REG(reg));
    present = sq_branch_le_cell(SQ_TMP0, 0);
    skip = sq_jmp_chain(0);

    gsym(present);
    sq_copy_sym(SQ_REG(bit_reg), sq_get_one(), 0);
    sq_ins(sq_sym(pow, 0), sq_imm(SQ_REG(reg)),
           sq_code(ind + SQ_INSN_SIZE));
    gsym(skip);
}

static void sq_emit_sub_pow_if_reg(int bit_reg, int value_reg, int bit,
                                   int zero_reg)
{
    Sym *pow = sq_get_pow(bit);
    int skip;

    sq_emit_compare(TOK_NE, bit_reg, zero_reg);
    skip = sq_branch_le_cell(SQ_CMP_VALUE, 0);
    sq_ins(sq_sym(pow, 0), sq_imm(SQ_REG(value_reg)),
           sq_code(ind + SQ_INSN_SIZE));
    gsym(skip);
}

static void sq_emit_logic_predicate(int op)
{
    sq_copy_raw(SQ_REG(5), SQ_REG(2));
    sq_add_raw(SQ_REG(5), SQ_REG(3));

    if (op == '&') {
        sq_copy_sym(SQ_REG(6), sq_get_pow(1), 0);
        sq_emit_compare(TOK_EQ, 5, 6);
    } else if (op == '|') {
        sq_emit_compare(TOK_NE, 5, 4);
    } else {
        sq_emit_compare(TOK_NE, 2, 3);
    }
}

static void sq_emit_add_pow_if_cmp(int result_reg, int bit)
{
    Sym *pow = sq_get_pow(bit);
    int skip = sq_branch_le_cell(SQ_CMP_VALUE, 0);

    sq_zero(SQ_TMP0);
    sq_ins(sq_sym(pow, 0), sq_imm(SQ_TMP0),
           sq_code(ind + SQ_INSN_SIZE));
    sq_sub(SQ_REG(result_reg), SQ_TMP0);
    gsym(skip);
}

static void sq_emit_bitwise_body(int op)
{
    int bit;

    sq_zero(SQ_REG(4));
    sq_zero(SQ_REG(7));

    sq_emit_sign_bit(0, 2);
    sq_emit_sign_bit(1, 3);

    sq_emit_logic_predicate(op);
    sq_emit_add_pow_if_cmp(7, 31);

    sq_emit_sub_pow_if_reg(2, 0, 31, 4);
    sq_emit_sub_pow_if_reg(3, 1, 31, 4);

    for (bit = 30; bit >= 0; bit--) {
        sq_emit_extract_bit(0, bit, 2);
        sq_emit_extract_bit(1, bit, 3);
        sq_emit_logic_predicate(op);
        sq_emit_add_pow_if_cmp(7, bit);
    }

    sq_copy_raw(SQ_REG(0), SQ_REG(7));
}

static void sq_emit_bitwise_helper(const char *name, int op)
{
    int start = ind;

    if (!sq_helper_needed(name))
        return;
    sq_copy_raw(SQ_REG(0), SQ_ARG_BASE);
    sq_copy_raw(SQ_REG(1), SQ_ARG_BASE + SQ_WORD_SIZE);
    sq_emit_bitwise_body(op);
    sq_jump_dynamic(SQ_RET_SLOT);
    sq_define_if_undefined(name, start);
}

static void sq_emit_add_pow_if_reg(int bit_reg, int result_reg, int bit,
                                   int zero_reg)
{
    sq_emit_compare(TOK_NE, bit_reg, zero_reg);
    sq_emit_add_pow_if_cmp(result_reg, bit);
}

static void sq_emit_shift_right_step(int arithmetic)
{
    int bit;

    sq_zero(SQ_REG(1));
    sq_zero(SQ_REG(4));
    sq_emit_sign_bit(0, 2);

    if (arithmetic)
        sq_emit_add_pow_if_reg(2, 1, 31, 4);
    sq_emit_add_pow_if_reg(2, 1, 30, 4);
    sq_emit_sub_pow_if_reg(2, 0, 31, 4);

    for (bit = 30; bit >= 1; bit--) {
        sq_emit_extract_bit(0, bit, 2);
        sq_emit_add_pow_if_reg(2, 1, bit - 1, 4);
    }
    sq_copy_raw(SQ_REG(0), SQ_REG(1));
}

static void sq_emit_shift_helper(const char *name, int op)
{
    int start = ind;
    int loop;
    int done;

    if (!sq_helper_needed(name))
        return;
    sq_copy_raw(SQ_REG(0), SQ_ARG_BASE);
    sq_copy_raw(SQ_REG(5), SQ_ARG_BASE + SQ_WORD_SIZE);

    loop = ind;
    done = sq_branch_le_cell(SQ_REG(5), 0);
    if (op == TOK_SHL) {
        sq_add_raw(SQ_REG(0), SQ_REG(0));
    } else {
        sq_emit_shift_right_step(op == TOK_SAR);
    }
    sq_copy_sym(SQ_TMP0, sq_get_one(), 0);
    sq_sub(SQ_REG(5), SQ_TMP0);
    sq_jmp_code(loop);
    gsym(done);

    sq_jump_dynamic(SQ_RET_SLOT);
    sq_define_if_undefined(name, start);
}

static void sq_emit_save_regs(void)
{
    int r;
    for (r = 0; r < NB_REGS; r++)
        sq_copy_raw(SQ_TMP12 + (uint32_t)r * SQ_WORD_SIZE, SQ_REG(r));
}

static void sq_emit_restore_regs(void)
{
    int r;
    for (r = 0; r < NB_REGS; r++)
        sq_copy_raw(SQ_REG(r), SQ_TMP12 + (uint32_t)r * SQ_WORD_SIZE);
}

static void sq_emit_narrow_load_body(int bits, int is_signed)
{
    Sym *mask = sq_get_named_const(bits == 8 ? SQ_NAMED_MASK8
                                             : SQ_NAMED_MASK16);

    sq_copy_raw(SQ_TMP11, SQ_ARG_BASE);
    sq_load_indirect_to(SQ_REG(0), SQ_TMP11);
    sq_copy_sym(SQ_REG(1), mask, 0);
    sq_emit_bitwise_body('&');

    if (is_signed) {
        int skip;
        sq_copy_sym(SQ_REG(1), sq_get_pow(bits - 1), 0);
        sq_emit_compare(TOK_GE, 0, 1);
        skip = sq_branch_le_cell(SQ_CMP_VALUE, 0);
        sq_ins(sq_sym(sq_get_pow(bits), 0), sq_imm(SQ_REG(0)),
               sq_code(ind + SQ_INSN_SIZE));
        gsym(skip);
    }
    sq_copy_raw(SQ_TMP20, SQ_REG(0));
}

static void sq_emit_narrow_load_helper(const char *name, int bits, int is_signed)
{
    int start = ind;
    if (!sq_helper_needed(name))
        return;
    sq_emit_save_regs();
    sq_emit_narrow_load_body(bits, is_signed);
    sq_emit_restore_regs();
    sq_jump_dynamic(SQ_RET_SLOT);
    sq_define_if_undefined(name, start);
}

static void sq_emit_narrow_store_helper(const char *name, int bits)
{
    int start = ind;
    Sym *mask_lo;
    Sym *mask_hi;

    if (!sq_helper_needed(name))
        return;
    mask_lo = sq_get_named_const(bits == 8 ? SQ_NAMED_MASK8
                                           : SQ_NAMED_MASK16);
    mask_hi = sq_get_named_const(bits == 8 ? SQ_NAMED_MASK8_HI
                                           : SQ_NAMED_MASK16_HI);
    sq_emit_save_regs();
    sq_copy_raw(SQ_TMP11, SQ_ARG_BASE);
    sq_load_indirect_to(SQ_REG(0), SQ_TMP11);
    sq_copy_sym(SQ_REG(1), mask_hi, 0);
    sq_emit_bitwise_body('&');
    sq_copy_raw(SQ_TMP20, SQ_REG(0));

    sq_copy_raw(SQ_REG(0), SQ_ARG_BASE + SQ_WORD_SIZE);
    sq_copy_sym(SQ_REG(1), mask_lo, 0);
    sq_emit_bitwise_body('&');
    sq_copy_raw(SQ_REG(1), SQ_REG(0));
    sq_copy_raw(SQ_REG(0), SQ_TMP20);
    sq_emit_bitwise_body('|');
    sq_store_indirect_from(SQ_TMP11, SQ_REG(0));

    sq_emit_restore_regs();
    sq_jump_dynamic(SQ_RET_SLOT);
    sq_define_if_undefined(name, start);
}

static void sq_emit_unsigned_compare_body(int op, int diff_reg)
{
    sq_copy_raw(SQ_REG(5), SQ_REG(0));
    sq_emit_extract_bit(5, 31, 2);
    sq_copy_raw(SQ_REG(6), SQ_REG(1));
    sq_emit_extract_bit(6, 31, 3);
    sq_emit_compare(TOK_NE, 2, 3);

    {
        int same = sq_branch_le_cell(SQ_CMP_VALUE, 0);
        int diff = sq_jmp_chain(0);
        int done;

        gsym(same);
        sq_emit_compare(op, 0, 1);
        done = sq_jmp_chain(0);

        gsym(diff);
        sq_copy_raw(SQ_CMP_VALUE, SQ_REG(diff_reg));
        gsym(done);
    }
}

static void sq_emit_signed_compare_body(int op, int diff_reg)
{
    sq_copy_raw(SQ_REG(5), SQ_REG(0));
    sq_emit_extract_bit(5, 31, 2);
    sq_copy_raw(SQ_REG(6), SQ_REG(1));
    sq_emit_extract_bit(6, 31, 3);
    sq_emit_compare(TOK_NE, 2, 3);

    {
        int same = sq_branch_le_cell(SQ_CMP_VALUE, 0);
        int diff = sq_jmp_chain(0);
        int done;

        gsym(same);
        sq_emit_compare(op, 0, 1);
        done = sq_jmp_chain(0);

        gsym(diff);
        sq_copy_raw(SQ_CMP_VALUE, SQ_REG(diff_reg));
        gsym(done);
    }
}

static void sq_emit_signed_cmp_helper(const char *name, int op, int diff_reg)
{
    int start = ind;

    if (!sq_helper_needed(name))
        return;
    sq_emit_save_regs();
    sq_copy_raw(SQ_REG(0), SQ_ARG_BASE);
    sq_copy_raw(SQ_REG(1), SQ_ARG_BASE + SQ_WORD_SIZE);
    sq_emit_signed_compare_body(op, diff_reg);
    sq_emit_restore_regs();
    sq_jump_dynamic(SQ_RET_SLOT);
    sq_define_if_undefined(name, start);
}

static void sq_emit_unsigned_cmp_helper(const char *name, int op, int diff_reg)
{
    int start = ind;

    if (!sq_helper_needed(name))
        return;
    sq_emit_save_regs();
    sq_copy_raw(SQ_REG(0), SQ_ARG_BASE);
    sq_copy_raw(SQ_REG(1), SQ_ARG_BASE + SQ_WORD_SIZE);
    sq_emit_unsigned_compare_body(op, diff_reg);
    sq_emit_restore_regs();
    sq_jump_dynamic(SQ_RET_SLOT);
    sq_define_if_undefined(name, start);
}

static void sq_emit_eq_helper_body(int invert)
{
    int same;
    int diff;
    int done;

    sq_copy_raw(SQ_REG(5), SQ_REG(0));
    sq_emit_extract_bit(5, 31, 2);
    sq_copy_raw(SQ_REG(6), SQ_REG(1));
    sq_emit_extract_bit(6, 31, 3);
    sq_emit_compare(TOK_NE, 2, 3);
    same = sq_branch_le_cell(SQ_CMP_VALUE, 0);
    diff = sq_jmp_chain(0);

    gsym(same);
    sq_emit_eq(0, 1);
    done = sq_jmp_chain(0);

    gsym(diff);
    sq_zero(SQ_CMP_VALUE);
    gsym(done);

    if (invert) {
        sq_copy_raw(SQ_TMP6, SQ_CMP_VALUE);
        sq_set_one();
        sq_sub(SQ_CMP_VALUE, SQ_TMP6);
    }
}

static void sq_emit_eq_helper(const char *name, int invert)
{
    int start = ind;

    if (!sq_helper_needed(name))
        return;
    sq_emit_save_regs();
    sq_copy_raw(SQ_REG(0), SQ_ARG_BASE);
    sq_copy_raw(SQ_REG(1), SQ_ARG_BASE + SQ_WORD_SIZE);
    sq_emit_eq_helper_body(invert);
    sq_emit_restore_regs();
    sq_jump_dynamic(SQ_RET_SLOT);
    sq_define_if_undefined(name, start);
}

ST_FUNC void gsym_addr(int t, int a)
{
    while (t) {
        unsigned char *p = cur_text_section->data + t;
        int next = (int)read32le(p);
        sq_write_code_word((unsigned long)t, (uint32_t)a);
        t = next;
    }
}

ST_FUNC int gjmp(int t)
{
    return sq_jmp_chain(t);
}

ST_FUNC void gjmp_addr(int a)
{
    sq_ins(sq_imm(SQ_TMP7), sq_imm(SQ_TMP7), sq_code((uint32_t)a));
}

ST_FUNC int gjmp_append(int n, int t)
{
    unsigned char *p;
    uint32_t n1 = (uint32_t)n;
    uint32_t n2;

    if (!n)
        return t;
    while ((n2 = read32le(p = cur_text_section->data + n1)) != 0)
        n1 = n2;
    write32le(p, (uint32_t)t);
    return n;
}

ST_FUNC int gjmp_cond(int op, int t)
{
    int want_true;
    int skip;
    int base = vtop->cmp_r;

    if (op == base)
        want_true = 1;
    else if (sq_cond_complement(op) == base)
        want_true = 0;
    else
        tcc_error("SUBLEQ: incompatible condition; "
                  "64-bit integer comparisons are unsupported");

    sq_copy_raw(SQ_TMP6, SQ_CMP_VALUE);
    if (!want_true)
        return sq_branch_le_cell(SQ_TMP6, t);

    skip = sq_branch_le_cell(SQ_TMP6, 0);
    t = sq_jmp_chain(t);
    gsym(skip);
    return t;
}

static void sq_load_cmp(int r, SValue *sv)
{
    int op = sv->cmp_op;
    int base = sv->cmp_r;
    uint32_t dst = SQ_REG(r);

    sq_copy_raw(dst, SQ_CMP_VALUE);
    if (op == base)
        return;
    if (sq_cond_complement(op) != base)
        tcc_error("SUBLEQ: incompatible comparison value");

    /* CMP_VALUE is 0/1, so 1 - value is the complement. */
    sq_zero(dst);
    sq_sub(dst, SQ_CMP_VALUE);
    sq_add_constant(dst, 1);
}

static const char *sq_narrow_load_name(CType *type)
{
    int bt = type->t & VT_BTYPE;

    if (bt == VT_BYTE || bt == VT_BOOL)
        return (type->t & VT_UNSIGNED) || bt == VT_BOOL
             ? "__sq_ld8u" : "__sq_ld8s";
    return type->t & VT_UNSIGNED ? "__sq_ld16u" : "__sq_ld16s";
}

static void sq_narrow_address(SValue *sv)
{
    int v = sv->r & VT_VALMASK;
    int fc = sv->c.i;

    if (v == VT_LLOCAL) {
        sq_frame_address(fc, SQ_TMP10);
        sq_load_indirect_to(SQ_TMP11, SQ_TMP10);
    } else if (v == VT_LOCAL) {
        sq_frame_address(fc, SQ_TMP11);
    } else if (v == VT_CONST && (sv->r & VT_SYM)) {
        sq_load_sym(SQ_TMP11, sv->sym, fc);
    } else if (v < VT_CONST) {
        sq_copy_raw(SQ_TMP11, SQ_REG(v));
    } else if (v == VT_CONST) {
        sq_copy_sym(SQ_TMP11, sq_make_const((uint32_t)fc), 0);
    } else {
        tcc_error("SUBLEQ: unsupported narrow-memory address");
    }
}

static void sq_narrow_call(const char *name)
{
    Sym *helper = external_global_sym(tok_alloc_const(name), &func_old_type);
    sq_emit_call_sym(helper, 0);
}

static void sq_emit_narrow_load(int r, SValue *sv)
{
    sq_narrow_address(sv);
    sq_store_raw(SQ_ARG_BASE, SQ_TMP11);
    sq_narrow_call(sq_narrow_load_name(&sv->type));
    sq_copy_raw(SQ_REG(r), SQ_TMP20);
}

static void sq_emit_narrow_store(int r, SValue *v)
{
    sq_narrow_address(v);
    sq_store_raw(SQ_ARG_BASE, SQ_TMP11);
    sq_store_raw(SQ_ARG_BASE + SQ_WORD_SIZE, SQ_REG(r));
    sq_narrow_call((v->type.t & VT_BTYPE) == VT_SHORT
                   ? "__sq_st16" : "__sq_st8");
}

ST_FUNC void load(int r, SValue *sv)
{
    int v = sv->r & VT_VALMASK;
    int bt = sv->type.t & VT_BTYPE;
    int fc = sv->c.i;
    uint32_t dst = SQ_REG(r);

    if ((sv->r & VT_LVAL) &&
        (bt == VT_BYTE || bt == VT_BOOL || bt == VT_SHORT)) {
        sq_emit_narrow_load(r, sv);
        return;
    }

    if (sv->r & VT_LVAL) {
        if (v == VT_LLOCAL) {
            sq_frame_address(fc, SQ_TMP4);
            sq_load_indirect_to(SQ_TMP10, SQ_TMP4);
            sq_load_indirect(r, SQ_TMP10);
        } else if (v == VT_LOCAL) {
            sq_frame_address(fc, SQ_TMP4);
            sq_load_indirect(r, SQ_TMP4);
        } else if (v == VT_CONST && (sv->r & VT_SYM)) {
            if (sv->type.t & VT_ARRAY)
                sq_load_sym(dst, sv->sym, fc);
            else
                sq_copy_sym(dst, sv->sym, fc);
        } else if (v < VT_CONST) {
            if (v == r) {
                sq_copy_raw(SQ_TMP4, dst);
                sq_load_indirect(r, SQ_TMP4);
            } else {
                sq_load_indirect(r, SQ_REG(v));
            }
        } else if (v == VT_CONST) {
            sq_load_indirect(r, SQ_TMP4);
        } else if (v == VT_CMP) {
            sq_load_cmp(r, sv);
        } else {
            tcc_error("SUBLEQ: unsupported lvalue load");
        }
        return;
    }

    switch (v) {
    case VT_CONST:
        if (sv->r & VT_SYM)
            sq_load_sym(dst, sv->sym, fc);
        else
            sq_load_imm(r, (uint32_t)fc);
        break;
    case VT_LOCAL:
        sq_frame_address(fc, dst);
        break;
    case VT_LLOCAL:
        sq_frame_address(fc, SQ_TMP4);
        sq_load_indirect(r, SQ_TMP4);
        break;
    case VT_CMP:
        sq_load_cmp(r, sv);
        break;
    case VT_JMP:
    case VT_JMPI: {
        int value = v & 1;
        int skip;
        sq_load_imm(r, (uint32_t)value);
        skip = sq_jmp_chain(0);
        gsym(fc);
        sq_load_imm(r, (uint32_t)(value ^ 1));
        gsym(skip);
        break;
    }
    default:
        if (v >= NB_REGS)
            tcc_error("SUBLEQ: bad source register");
        if (v != r)
            sq_copy_raw(dst, SQ_REG(v));
        break;
    }
}

ST_FUNC void store(int r, SValue *v)
{
    int loc = v->r & VT_VALMASK;
    int fc = v->c.i;
    int bt = v->type.t & VT_BTYPE;

    if ((v->r & VT_LVAL) &&
        (bt == VT_BYTE || bt == VT_SHORT || bt == VT_BOOL)) {
        sq_emit_narrow_store(r, v);
        return;
    }

    if (bt != VT_INT && bt != VT_PTR && bt != VT_BOOL &&
        bt != VT_FUNC)
        tcc_error("SUBLEQ: this target currently supports 32-bit scalars");

    if (v->r & VT_LVAL) {
        if (loc == VT_LLOCAL) {
            sq_frame_address(fc, SQ_TMP4);
            sq_load_indirect_to(SQ_TMP10, SQ_TMP4);
            sq_store_indirect(SQ_TMP10, r);
        } else if (loc == VT_LOCAL) {
            sq_frame_address(fc, SQ_TMP4);
            sq_store_indirect(SQ_TMP4, r);
        } else if (loc == VT_CONST && (v->r & VT_SYM)) {
            sq_store_sym(v->sym, fc, SQ_REG(r));
        } else if (loc < VT_CONST) {
            sq_store_indirect(SQ_REG(loc), r);
        } else {
            tcc_error("SUBLEQ: unsupported lvalue store");
        }
    } else if (loc < NB_REGS) {
        if (loc != r)
            sq_copy_raw(SQ_REG(loc), SQ_REG(r));
    } else {
        tcc_error("SUBLEQ: bad destination");
    }
}

ST_FUNC int gfunc_sret(CType *vt, int variadic, CType *ret,
                       int *align, int *regsize)
{
    (void)variadic;
    (void)ret;
    (void)align;
    (void)regsize;
    return (vt->t & VT_BTYPE) == VT_STRUCT ? 0 : -1;
}

static int sq_direct_helper_forbidden(const char *name)
{
    static const char *const names[] = {
        "__sq_eq", "__sq_ne", "__sq_slt", "__sq_sle",
        "__sq_sgt", "__sq_sge", "__sq_ult", "__sq_ule",
        "__sq_ugt", "__sq_uge", "__sq_ld8u", "__sq_ld8s",
        "__sq_ld16u", "__sq_ld16s", "__sq_st8", "__sq_st16",
        "__sq_internal_shr_v1", "__sq_internal_udivmod_v1",
        "__sq_internal_uge_v1",
    };
    unsigned i;

    for (i = 0; i < sizeof(names) / sizeof(names[0]); i++)
        if (strcmp(name, names[i]) == 0)
            return 1;
    return 0;
}

ST_FUNC void gfunc_call(int nb_args)
{
    int i;
    int direct;

    save_regs(nb_args);
    for (i = nb_args - 1; i >= 0; i--) {
        int align, size, r;
        int bt = vtop->type.t & VT_BTYPE;
        size = type_size(&vtop->type, &align);
        if (size > 4 && bt != VT_STRUCT &&
            !(vtop->type.t & VT_ARRAY))
            tcc_error("SUBLEQ: argument type 0x%x (%d bytes) is unsupported",
                      vtop->type.t, size);
        if (bt == VT_STRUCT || (vtop->type.t & VT_ARRAY)) {
            mk_pointer(&vtop->type);
            gaddrof();
        }
        r = gv(RC_INT);
        sq_store_raw(SQ_ARG_BASE + (uint32_t)i * SQ_WORD_SIZE, SQ_REG(r));
        vpop();
    }

    sq_set_cell_imm(SQ_VARARG_COUNT, (uint32_t)nb_args);
    direct = (vtop->r & (VT_VALMASK | VT_LVAL | VT_SYM))
             == (VT_CONST | VT_SYM);
    if (direct) {
        const char *name = get_tok_str(vtop->sym->v, NULL);
        if (sq_direct_helper_forbidden(name))
            tcc_error("SUBLEQ: helper '%s' has an internal calling convention",
                      name);
        sq_emit_call_sym(vtop->sym, vtop->c.i);
    } else {
        int r = gv(RC_INT);
        sq_emit_call_reg(r);
    }
    vpop();
}

ST_FUNC void gfunc_prolog(Sym *func_sym)
{
    CType *func_type = &func_sym->type;
    Sym *sym;
    uint32_t addr = SQ_FRAME_ARGS;
    int idx = 0;
    int hidden_ret;
    int has_struct_param = 0;
    int fixed_count;
    uint32_t arg_base;
    Sym *scan;

    if (is_float(func_vt.t) ||
        (func_vt.t & VT_BTYPE) == VT_LLONG)
        tcc_error("SUBLEQ: unsupported function return type");
    loc = 0;
    sq_frame_size_sym = sq_make_data_const(SQ_FRAME_SIZE,
                                           &sq_frame_size_offset);
    sq_frame_half_sym = sq_make_data_const(SQ_FRAME_SIZE / 2,
                                           &sq_frame_half_offset);

    sq_copy_raw(SQ_TMP11, SQ_FP);
    sq_copy_raw(SQ_TMP1, SQ_SP);
    sq_copy_sym(SQ_TMP2, sq_frame_size_sym, 0);
    sq_sub(SQ_TMP1, SQ_TMP2);
    sq_copy_sym(SQ_TMP3, sq_make_const(SQ_STACK_BASE), 0);
    sq_sub(SQ_TMP3, SQ_TMP1);
    {
        int stack_ok = sq_branch_le_cell(SQ_TMP3, 0);
        sq_ins(sq_imm(SQ_TMP7), sq_imm(SQ_TMP7), sq_imm(SQ_IO_INPUT));
        gsym(stack_ok);
    }
    sq_copy_raw(SQ_SP, SQ_TMP1);
    sq_copy_sym(SQ_TMP2, sq_frame_half_sym, 0);
    sq_add_raw(SQ_TMP1, SQ_TMP2);
    sq_copy_raw(SQ_FP, SQ_TMP1);

    sq_frame_address(SQ_FRAME_OLD_FP, SQ_TMP4);
    sq_store_indirect_from(SQ_TMP4, SQ_TMP11);
    sq_frame_address(SQ_FRAME_RET, SQ_TMP4);
    sq_store_indirect_from(SQ_TMP4, SQ_RET_SLOT);

    hidden_ret = (func_vt.t & VT_BTYPE) == VT_STRUCT;
    fixed_count = hidden_ret;
    for (scan = func_type->ref->next; scan; scan = scan->next) {
        if ((scan->type.t & VT_BTYPE) == VT_STRUCT)
            has_struct_param = 1;
        fixed_count++;
    }
    if (has_struct_param) {
        int i;
        for (i = 0; i < fixed_count; i++)
            sq_copy_raw(SQ_INCOMING_BASE + (uint32_t)i * SQ_WORD_SIZE,
                        SQ_ARG_BASE + (uint32_t)i * SQ_WORD_SIZE);
    }
    arg_base = has_struct_param ? SQ_INCOMING_BASE : SQ_ARG_BASE;

    if (func_var) {
        int loop;
        int done;
        sq_copy_raw(SQ_REG(7), SQ_VARARG_COUNT);
        sq_copy_sym(SQ_TMP10, sq_make_const(SQ_ARG_BASE), 0);
        sq_copy_sym(SQ_TMP11, sq_make_const(SQ_VARARG_BASE), 0);
        loop = ind;
        done = sq_branch_le_cell(SQ_REG(7), 0);
        sq_load_indirect_to(SQ_REG(0), SQ_TMP10);
        sq_store_indirect_from(SQ_TMP11, SQ_REG(0));
        sq_add_constant(SQ_TMP10, SQ_WORD_SIZE);
        sq_add_constant(SQ_TMP11, SQ_WORD_SIZE);
        sq_copy_sym(SQ_TMP0, sq_get_one(), 0);
        sq_sub(SQ_REG(7), SQ_TMP0);
        sq_jmp_code(loop);
        gsym(done);
    }

    if (hidden_ret) {
        loc = loc - PTR_SIZE;
        func_vc = loc;
        sq_frame_address(func_vc, SQ_TMP4);
        sq_store_indirect_from(SQ_TMP4, arg_base);
        idx = 1;
    }

    sym = func_type->ref;
    while ((sym = sym->next) != NULL) {
        int align, size = type_size(&sym->type, &align);
        int bt = sym->type.t & VT_BTYPE;
        if (size > 4 && bt != VT_STRUCT)
            tcc_error("SUBLEQ: parameters larger than 32 bits are unsupported");
        if (bt == VT_STRUCT) {
            Sym *helper;
            addr = (addr + (uint32_t)align - 1) & -(uint32_t)align;
            gfunc_set_param(sym, (int)addr, 0);
            sq_copy_raw(SQ_TMP10,
                        arg_base + (uint32_t)idx * SQ_WORD_SIZE);
            sq_frame_address((int)addr, SQ_TMP11);
            sq_copy_raw(SQ_ARG_BASE, SQ_TMP11);
            sq_copy_raw(SQ_ARG_BASE + SQ_WORD_SIZE, SQ_TMP10);
            sq_set_cell_imm(SQ_ARG_BASE + 2 * SQ_WORD_SIZE,
                            (uint32_t)size);
            helper = external_global_sym(tok_alloc_const("memmove"),
                                         &func_old_type);
            sq_emit_call_sym(helper, 0);
            addr += (uint32_t)size;
        } else {
            gfunc_set_param(sym, (int)addr, 0);
            sq_frame_address((int)addr, SQ_TMP4);
            sq_store_indirect_from(SQ_TMP4,
                                   arg_base +
                                   (uint32_t)idx * SQ_WORD_SIZE);
            addr += SQ_WORD_SIZE;
        }
        idx++;
    }
    sq_frame_param_end = addr;
}

ST_FUNC void gfunc_epilog(void)
{
    int need = -loc;
    int half;
    int size;

    if ((int)sq_frame_param_end > need)
        need = (int)sq_frame_param_end;
    half = (need + 32 + 15) & -16;
    if (half < 64)
        half = 64;
    if (half > (int)(SQ_FRAME_SIZE / 2))
        tcc_error("SUBLEQ: function frame exceeds %u bytes",
                  (unsigned)SQ_FRAME_SIZE);
    size = half * 2;
    write32le(data_section->data + sq_frame_size_offset, (uint32_t)size);
    write32le(data_section->data + sq_frame_half_offset, (uint32_t)half);

    sq_frame_address(SQ_FRAME_RET, SQ_TMP4);
    sq_load_indirect_to(SQ_TMP10, SQ_TMP4);
    sq_frame_address(SQ_FRAME_OLD_FP, SQ_TMP4);
    sq_load_indirect_to(SQ_TMP11, SQ_TMP4);

    sq_copy_raw(SQ_TMP2, SQ_FP);
    sq_copy_sym(SQ_TMP3, sq_frame_half_sym, 0);
    sq_add_raw(SQ_TMP2, SQ_TMP3);
    sq_copy_raw(SQ_SP, SQ_TMP2);

    sq_copy_raw(SQ_RET_SLOT, SQ_TMP10);
    sq_copy_raw(SQ_FP, SQ_TMP11);
    sq_jump_dynamic(SQ_RET_SLOT);
}

ST_FUNC void gen_fill_nops(int bytes)
{
    while (bytes-- > 0) {
        if (ind >= cur_text_section->data_allocated)
            section_realloc(cur_text_section, ind + 1);
        cur_text_section->data[ind++] = 0;
    }
}

ST_FUNC void gen_opi(int op)
{
    int left, right;

    if ((vtop[-1].type.t & VT_BTYPE) == VT_LLONG ||
        (vtop[0].type.t & VT_BTYPE) == VT_LLONG)
        tcc_error("SUBLEQ: 64-bit integer operations are not supported");

    gv2(RC_INT, RC_INT);
    left = vtop[-1].r;
    right = vtop[0].r;

    switch (op) {
    case '+':
        sq_add_raw(SQ_REG(left), SQ_REG(right));
        vtop--;
        return;
    case '-':
        sq_sub(SQ_REG(left), SQ_REG(right));
        vtop--;
        return;
    case TOK_EQ:
    case TOK_NE:
        sq_call_compare_helper(op == TOK_EQ ? "__sq_eq" : "__sq_ne", op);
        return;
    case TOK_LT:
        sq_call_compare_helper("__sq_slt", op);
        return;
    case TOK_LE:
        sq_call_compare_helper("__sq_sle", op);
        return;
    case TOK_GT:
        sq_call_compare_helper("__sq_sgt", op);
        return;
    case TOK_GE:
        sq_call_compare_helper("__sq_sge", op);
        return;
    case TOK_ULT:
        sq_call_compare_helper("__sq_ult", op);
        return;
    case TOK_ULE:
        sq_call_compare_helper("__sq_ule", op);
        return;
    case TOK_UGT:
        sq_call_compare_helper("__sq_ugt", op);
        return;
    case TOK_UGE:
        sq_call_compare_helper("__sq_uge", op);
        return;
    case '&':
        sq_call_binary_helper("__sq_and");
        return;
    case '|':
        sq_call_binary_helper("__sq_or");
        return;
    case '^':
        sq_call_binary_helper("__sq_xor");
        return;
    case '*':
        sq_call_binary_helper("__sq_mul");
        return;
    case '/':
        sq_call_binary_helper("__sq_div");
        return;
    case TOK_UDIV:
        sq_call_binary_helper("__sq_udiv");
        return;
    case '%':
        sq_call_binary_helper("__sq_mod");
        return;
    case TOK_UMOD:
        sq_call_binary_helper("__sq_umod");
        return;
    case TOK_PDIV:
        sq_call_binary_helper("__sq_div");
        return;
    case TOK_SHL:
        sq_call_binary_helper("__sq_shl");
        return;
    case TOK_SHR:
        sq_call_binary_helper("__sq_shr");
        return;
    case TOK_SAR:
        sq_call_binary_helper("__sq_sar");
        return;
    case TOK_ADDC1:
    case TOK_ADDC2:
    case TOK_SUBC1:
    case TOK_SUBC2:
    case TOK_UMULL:
        tcc_error("SUBLEQ: 64-bit integer operations are not supported");
    default:
        tcc_error("SUBLEQ: unsupported integer operator");
    }
}

ST_FUNC void gen_opf(int op)
{
    (void)op;
    tcc_error("SUBLEQ: floating point is not supported");
}

ST_FUNC void gen_cvt_ftoi(int t)
{
    (void)t;
    tcc_error("SUBLEQ: floating point is not supported");
}

ST_FUNC void gen_cvt_itof(int t)
{
    (void)t;
    tcc_error("SUBLEQ: floating point is not supported");
}

ST_FUNC void gen_cvt_ftof(int t)
{
    (void)t;
    tcc_error("SUBLEQ: floating point is not supported");
}

ST_FUNC void ggoto(void)
{
    int r = gv(RC_INT);
    sq_jump_dynamic(SQ_REG(r));
}

ST_FUNC void gen_vla_sp_save(int addr)
{
    (void)addr;
    tcc_error("SUBLEQ: variable length arrays are not supported yet");
}

ST_FUNC void gen_vla_sp_restore(int addr)
{
    (void)addr;
    tcc_error("SUBLEQ: variable length arrays are not supported yet");
}

ST_FUNC void gen_vla_alloc(CType *type, int align)
{
    (void)type;
    (void)align;
    tcc_error("SUBLEQ: variable length arrays are not supported yet");
}

static int sq_find_symbol(const char *name)
{
    return find_elf_sym(symtab_section, name);
}

static int sq_helper_needed(const char *name)
{
    int index = sq_find_symbol(name);
    ElfW(Sym) *sym;

    if (!index)
        return 0;
    sym = (ElfW(Sym) *)symtab_section->data + index;
    return sym->st_shndx == SHN_UNDEF;
}

static int sq_define_if_undefined(const char *name, int offset)
{
    int index = sq_find_symbol(name);
    ElfW(Sym) *sym;

    if (getenv("SUBLEQ_DEBUG"))
        fprintf(stderr, "subleq: define %s at %d\n", name, offset);
    if (!index)
        return set_global_sym(tcc_state, name, text_section, offset);
    sym = (ElfW(Sym) *)symtab_section->data + index;
    if (sym->st_shndx == SHN_UNDEF) {
        sym->st_value = offset;
        sym->st_size = 0;
        sym->st_shndx = text_section->sh_num;
        sym->st_info = ELFW(ST_INFO)(STB_GLOBAL, STT_NOTYPE);
    }
    return index;
}

static void sq_emit_builtin_putchar(void)
{
    int start = ind;
    if (!sq_helper_needed("putchar"))
        return;
    sq_ins(sq_imm(SQ_ARG_BASE), sq_imm(SQ_IO_OUTPUT),
           sq_code(ind + SQ_INSN_SIZE));
    sq_copy_raw(SQ_REG(REG_IRET), SQ_ARG_BASE);
    sq_jump_dynamic(SQ_RET_SLOT);
    sq_define_if_undefined("putchar", start);
}

static void sq_emit_stream_id_helper(void)
{
    int start = ind;

    if (!sq_helper_needed("oisc_stream_id"))
        return;
    sq_ins(sq_imm(SQ_STREAM_ID), sq_imm(SQ_TMP0),
           sq_code(ind + SQ_INSN_SIZE));
    sq_copy_raw(SQ_REG(REG_IRET), SQ_TMP0);
    sq_jump_dynamic(SQ_RET_SLOT);
    sq_define_if_undefined("oisc_stream_id", start);
}

static void sq_emit_stream_halt_helper(void)
{
    int start = ind;

    if (!sq_helper_needed("oisc_halt"))
        return;
    sq_zero(SQ_TMP0);
    sq_ins(sq_imm(SQ_TMP0), sq_imm(SQ_TMP0), sq_imm(0xffffffffu));
    sq_define_if_undefined("oisc_halt", start);
}

static void sq_emit_shared_value_helper(const char *name, uint32_t control)
{
    int start = ind;

    if (!sq_helper_needed(name))
        return;
    sq_ins(sq_imm(control), sq_imm(SQ_TMP0),
           sq_code(ind + SQ_INSN_SIZE));
    sq_copy_raw(SQ_REG(REG_IRET), SQ_TMP0);
    sq_jump_dynamic(SQ_RET_SLOT);
    sq_define_if_undefined(name, start);
}

static void sq_emit_shared_helpers(void)
{
    sq_emit_shared_value_helper("oisc_shared_base", SQ_SHARED_BASE);
    sq_emit_shared_value_helper("oisc_shared_size", SQ_SHARED_SIZE);
}

/*
 * The channel instruction sits after the return block. Its following jump
 * returns to that block after either immediate completion or a blocked wakeup,
 * so a nonblocking mailbox retry cannot re-enter the patching path.
 */
static void sq_emit_stream_mailbox_helper(const char *name, int send,
                                          int has_channel, int patch_kind)
{
    int start = ind;
    int jump_to_channel;
    int channel_ins;
    int success;
    int i;

    if (!sq_helper_needed(name))
        return;
    sq_copy_raw(SQ_TMP3, SQ_ARG_BASE + (send ? SQ_WORD_SIZE : 0));
    sq_validate_stream_index(SQ_TMP3, 6, 8);
    if (has_channel) {
        sq_copy_raw(SQ_TMP0, SQ_ARG_BASE +
                                (send ? 2u : 1u) * SQ_WORD_SIZE);
        sq_validate_stream_index(SQ_TMP0, 2, 2);
        for (i = 0; i < 6; i++)
            sq_add_raw(SQ_TMP0, SQ_TMP0);
        sq_add_raw(SQ_TMP3, SQ_TMP0);
    }
    sq_copy_sym(SQ_TMP1, sq_get_mp_base(), 0);
    sq_add_raw(SQ_TMP3, SQ_TMP1);
    sq_copy_sym(SQ_TMP2, sq_get_mailbox_patch(patch_kind, 0), 0);
    sq_store_indirect_from(SQ_TMP2, SQ_TMP3);
    jump_to_channel = sq_jmp_code(0);
    success = ind;
    sq_copy_raw(SQ_REG(REG_IRET), SQ_ARG_BASE);
    sq_jump_dynamic(SQ_RET_SLOT);
    channel_ins = ind;
    if (send)
        sq_ins(sq_imm(SQ_ARG_BASE), sq_imm(0), sq_imm(0));
    else
        sq_ins(sq_imm(0), sq_imm(SQ_ARG_BASE), sq_imm(0));
    sq_get_mailbox_patch(patch_kind,
                         (uint32_t)(channel_ins +
                                    (send ? SQ_WORD_SIZE : 0)));
    gsym_addr(jump_to_channel, channel_ins);
    sq_jmp_code((uint32_t)success);
    sq_define_if_undefined(name, start);
}

static void sq_emit_stream_send_helper(void)
{
    sq_emit_stream_mailbox_helper("oisc_send", 1, 0, SQ_MB_SEND);
}

static void sq_emit_stream_recv_helper(void)
{
    sq_emit_stream_mailbox_helper("oisc_recv", 0, 0, SQ_MB_RECV);
}

static void sq_emit_stream_send_channel_helper(void)
{
    sq_emit_stream_mailbox_helper("oisc_send_channel", 1, 1,
                                  SQ_MB_SEND_CHANNEL);
}

static void sq_emit_stream_recv_channel_helper(void)
{
    sq_emit_stream_mailbox_helper("oisc_recv_channel", 0, 1,
                                  SQ_MB_RECV_CHANNEL);
}

static void sq_emit_builtin_getchar(void)
{
    int start = ind;
    if (!sq_helper_needed("getchar"))
        return;
    sq_ins(sq_imm(SQ_IO_INPUT), sq_imm(SQ_REG(REG_IRET)),
           sq_code(ind + SQ_INSN_SIZE));
    sq_jump_dynamic(SQ_RET_SLOT);
    sq_define_if_undefined("getchar", start);
}

static void sq_emit_builtin_exit(void)
{
    int start = ind;
    if (!sq_helper_needed("exit"))
        return;
    sq_ins(sq_imm(SQ_ARG_BASE), sq_imm(SQ_IO_EXIT),
           sq_code(ind + SQ_INSN_SIZE));
    sq_jump_dynamic(SQ_RET_SLOT);
    sq_define_if_undefined("exit", start);
}

static void sq_emit_vararg_helper(void)
{
    int start = ind;

    if (!sq_helper_needed("__oisc_arg"))
        return;
    sq_copy_raw(SQ_REG(0), SQ_ARG_BASE);
    sq_add_raw(SQ_REG(0), SQ_REG(0));
    sq_add_raw(SQ_REG(0), SQ_REG(0));
    sq_copy_sym(SQ_TMP10,
                sq_get_named_const(SQ_NAMED_VARARG_BASE), 0);
    sq_add_raw(SQ_TMP10, SQ_REG(0));
    sq_load_indirect_to(SQ_REG(0), SQ_TMP10);
    sq_jump_dynamic(SQ_RET_SLOT);
    sq_define_if_undefined("__oisc_arg", start);
}

static void sq_emit_mul_helper(void)
{
    int start = ind;
    int loop;
    int done;

    if (!sq_helper_needed("__sq_mul"))
        return;
    sq_copy_raw(SQ_REG(0), SQ_ARG_BASE);
    sq_copy_raw(SQ_REG(1), SQ_ARG_BASE + SQ_WORD_SIZE);
    sq_zero(SQ_REG(2));
    sq_emit_compare(TOK_LT, 0, 2);
    sq_emit_bit_from_cmp(3);
    sq_emit_compare(TOK_LT, 1, 2);
    sq_emit_bit_from_cmp(4);
    sq_emit_compare(TOK_NE, 3, 2);
    {
        int skip = sq_branch_le_cell(SQ_CMP_VALUE, 0);
        sq_zero(SQ_TMP0);
        sq_sub(SQ_TMP0, SQ_REG(0));
        sq_copy_raw(SQ_REG(0), SQ_TMP0);
        gsym(skip);
    }
    sq_emit_compare(TOK_NE, 4, 2);
    {
        int skip = sq_branch_le_cell(SQ_CMP_VALUE, 0);
        sq_zero(SQ_TMP0);
        sq_sub(SQ_TMP0, SQ_REG(1));
        sq_copy_raw(SQ_REG(1), SQ_TMP0);
        gsym(skip);
    }
    sq_emit_compare(TOK_NE, 3, 4);
    sq_emit_bit_from_cmp(5);

    sq_zero(SQ_REG(6));
    sq_copy_raw(SQ_REG(7), SQ_REG(1));
    loop = ind;
    done = sq_branch_le_cell(SQ_REG(7), 0);
    sq_add_raw(SQ_REG(6), SQ_REG(0));
    sq_copy_sym(SQ_TMP0, sq_get_one(), 0);
    sq_sub(SQ_REG(7), SQ_TMP0);
    sq_jmp_code(loop);
    gsym(done);
    sq_emit_compare(TOK_NE, 5, 2);
    {
        int skip = sq_branch_le_cell(SQ_CMP_VALUE, 0);
        sq_zero(SQ_TMP0);
        sq_sub(SQ_TMP0, SQ_REG(6));
        sq_copy_raw(SQ_REG(6), SQ_TMP0);
        gsym(skip);
    }
    sq_copy_raw(SQ_REG(REG_IRET), SQ_REG(6));
    sq_jump_dynamic(SQ_RET_SLOT);
    sq_define_if_undefined("__sq_mul", start);
}

static void sq_emit_udiv_long_body(uint32_t dividend, uint32_t divisor,
                                   uint32_t quotient, uint32_t remainder)
{
    int bit;
    Sym *uge = sq_get_internal_uge();

    sq_zero(quotient);
    sq_zero(remainder);
    sq_copy_raw(SQ_DIV_DIVIDEND, dividend);
    sq_copy_raw(SQ_DIV_DIVISOR, divisor);
    for (bit = 31; bit >= 0; bit--) {
        int skip_subtract;

        sq_copy_raw(SQ_REG(5), remainder);
        sq_emit_extract_bit(5, 31, 2);
        sq_copy_raw(SQ_DIV_CARRY, SQ_REG(2));
        sq_add_raw(remainder, remainder);
        sq_copy_raw(SQ_REG(6), SQ_DIV_DIVIDEND);
        sq_emit_extract_bit(6, bit, 3);
        if (bit == 31) {
            sq_zero(SQ_REG(4));
            sq_emit_sub_pow_if_reg(3, 6, 31, 4);
        }
        sq_copy_raw(SQ_DIV_DIVIDEND, SQ_REG(6));
        sq_add_raw(remainder, SQ_REG(3));
        sq_copy_raw(SQ_DIV_LHS, remainder);
        sq_store_raw(SQ_ARG_BASE, SQ_DIV_LHS);
        sq_store_raw(SQ_ARG_BASE + SQ_WORD_SIZE, SQ_DIV_DIVISOR);
        sq_copy_raw(SQ_DIV_CALL_RET, SQ_RET_SLOT);
        sq_emit_call_sym(uge, 0);
        sq_copy_raw(SQ_RET_SLOT, SQ_DIV_CALL_RET);
        sq_copy_raw(SQ_REG(7), SQ_DIV_CARRY);
        sq_add_raw(SQ_REG(7), SQ_CMP_VALUE);
        skip_subtract = sq_branch_le_cell(SQ_REG(7), 0);
        sq_sub(remainder, SQ_DIV_DIVISOR);
        sq_copy_sym(SQ_TMP0, sq_get_pow(bit), 0);
        sq_add_raw(quotient, SQ_TMP0);
        gsym(skip_subtract);
    }
}

static void sq_emit_internal_udivmod_helper(void)
{
    int start = ind;

    if (!sq_helper_needed("__sq_internal_udivmod_v1"))
        return;
    sq_emit_udiv_long_body(SQ_ARG_BASE, SQ_ARG_BASE + SQ_WORD_SIZE,
                           SQ_DIV_QUOT, SQ_DIV_REM);
    sq_copy_raw(SQ_REG(0), SQ_DIV_QUOT);
    sq_copy_raw(SQ_REG(1), SQ_DIV_REM);
    sq_jump_dynamic(SQ_RET_SLOT);
    sq_define_if_undefined("__sq_internal_udivmod_v1", start);
}

static void sq_emit_udiv_repeat(uint32_t dividend, uint32_t divisor,
                                uint32_t quotient, uint32_t remainder)
{
    int fast_one;
    int fast_two;
    int end;
    Sym *shr = sq_get_internal_shr();
    Sym *udiv = sq_get_internal_udivmod();

    sq_zero(quotient);
    sq_copy_raw(remainder, dividend);
    sq_copy_raw(SQ_REG(0), divisor);
    sq_copy_sym(SQ_REG(1), sq_get_one(), 0);
    sq_emit_compare(TOK_NE, 0, 1);
    fast_one = sq_branch_le_cell(SQ_CMP_VALUE, 0);
    sq_copy_raw(SQ_REG(0), divisor);
    sq_copy_sym(SQ_REG(1), sq_get_pow(1), 0);
    sq_emit_compare(TOK_NE, 0, 1);
    fast_two = sq_branch_le_cell(SQ_CMP_VALUE, 0);

    sq_copy_raw(SQ_DIV_ARG, dividend);
    sq_copy_raw(SQ_DIV_DIVISOR, divisor);
    sq_copy_raw(SQ_DIV_RET, SQ_RET_SLOT);
    sq_store_raw(SQ_ARG_BASE, SQ_DIV_ARG);
    sq_store_raw(SQ_ARG_BASE + SQ_WORD_SIZE, SQ_DIV_DIVISOR);
    sq_emit_call_sym(udiv, 0);
    sq_copy_raw(SQ_RET_SLOT, SQ_DIV_RET);
    sq_copy_raw(quotient, SQ_DIV_QUOT);
    sq_copy_raw(remainder, SQ_DIV_REM);
    end = sq_jmp_chain(0);
    gsym(fast_one);
    sq_copy_raw(quotient, dividend);
    sq_zero(remainder);
    end = sq_jmp_chain(end);
    gsym(fast_two);
    sq_copy_raw(SQ_DIV_ARG, dividend);
    sq_copy_raw(SQ_DIV_RET, SQ_RET_SLOT);
    sq_store_raw(SQ_ARG_BASE, SQ_DIV_ARG);
    sq_copy_sym(SQ_TMP0, sq_get_one(), 0);
    sq_store_raw(SQ_ARG_BASE + SQ_WORD_SIZE, SQ_TMP0);
    sq_emit_call_sym(shr, 0);
    sq_copy_raw(quotient, SQ_REG(REG_IRET));
    sq_copy_raw(SQ_RET_SLOT, SQ_DIV_RET);
    sq_copy_raw(SQ_TMP14, SQ_DIV_ARG);
    sq_copy_raw(SQ_TMP0, quotient);
    sq_add_raw(SQ_TMP0, SQ_TMP0);
    sq_sub(SQ_TMP14, SQ_TMP0);
    sq_copy_raw(remainder, SQ_TMP14);
    gsym(end);
}

static void sq_emit_div_helper(const char *name, int return_remainder)
{
    int start = ind;
    int zero_divisor;

    if (!sq_helper_needed(name))
        return;
    sq_zero(SQ_TMP10);
    sq_copy_raw(SQ_TMP11, SQ_ARG_BASE);
    sq_copy_raw(SQ_REG(0), SQ_ARG_BASE + SQ_WORD_SIZE);
    sq_zero(SQ_REG(1));
    sq_emit_compare(TOK_NE, 0, 1);
    zero_divisor = sq_branch_le_cell(SQ_CMP_VALUE, 0);

    sq_emit_udiv_repeat(SQ_ARG_BASE, SQ_ARG_BASE + SQ_WORD_SIZE,
                        SQ_TMP10, SQ_TMP11);
    gsym(zero_divisor);
    sq_copy_raw(SQ_REG(REG_IRET),
                return_remainder ? SQ_TMP11 : SQ_TMP10);
    sq_jump_dynamic(SQ_RET_SLOT);
    sq_define_if_undefined(name, start);
}

static void sq_emit_signed_div_helper(const char *name, int return_remainder)
{
    int start = ind;
    int zero_divisor;
    int skip;

    if (!sq_helper_needed(name))
        return;
    sq_zero(SQ_TMP10);
    sq_copy_raw(SQ_TMP11, SQ_ARG_BASE);
    sq_copy_raw(SQ_REG(0), SQ_ARG_BASE + SQ_WORD_SIZE);
    sq_zero(SQ_REG(1));
    sq_emit_compare(TOK_NE, 0, 1);
    zero_divisor = sq_branch_le_cell(SQ_CMP_VALUE, 0);

    sq_copy_raw(SQ_REG(0), SQ_ARG_BASE);
    sq_emit_extract_bit(0, 31, 2);
    sq_copy_raw(SQ_DIV_SIGN_A, SQ_REG(2));
    sq_copy_raw(SQ_REG(1), SQ_ARG_BASE + SQ_WORD_SIZE);
    sq_emit_extract_bit(1, 31, 3);
    sq_copy_raw(SQ_DIV_SIGN_B, SQ_REG(3));

    sq_copy_raw(SQ_TMP13, SQ_ARG_BASE);
    sq_copy_raw(SQ_REG(0), SQ_DIV_SIGN_A);
    sq_zero(SQ_REG(1));
    sq_emit_compare(TOK_NE, 0, 1);
    skip = sq_branch_le_cell(SQ_CMP_VALUE, 0);
    sq_zero(SQ_TMP0);
    sq_sub(SQ_TMP0, SQ_TMP13);
    sq_copy_raw(SQ_TMP13, SQ_TMP0);
    gsym(skip);

    sq_copy_raw(SQ_TMP12, SQ_ARG_BASE + SQ_WORD_SIZE);
    sq_copy_raw(SQ_REG(0), SQ_DIV_SIGN_B);
    sq_zero(SQ_REG(1));
    sq_emit_compare(TOK_NE, 0, 1);
    skip = sq_branch_le_cell(SQ_CMP_VALUE, 0);
    sq_zero(SQ_TMP0);
    sq_sub(SQ_TMP0, SQ_TMP12);
    sq_copy_raw(SQ_TMP12, SQ_TMP0);
    gsym(skip);

    sq_emit_udiv_repeat(SQ_TMP13, SQ_TMP12, SQ_TMP10, SQ_TMP11);
    if (return_remainder) {
        sq_copy_raw(SQ_REG(0), SQ_DIV_SIGN_A);
        sq_zero(SQ_REG(1));
        sq_emit_compare(TOK_NE, 0, 1);
        skip = sq_branch_le_cell(SQ_CMP_VALUE, 0);
        sq_zero(SQ_TMP0);
        sq_sub(SQ_TMP0, SQ_TMP11);
        sq_copy_raw(SQ_TMP11, SQ_TMP0);
        gsym(skip);
    } else {
        sq_copy_raw(SQ_REG(0), SQ_DIV_SIGN_A);
        sq_copy_raw(SQ_REG(1), SQ_DIV_SIGN_B);
        sq_emit_compare(TOK_NE, 0, 1);
        skip = sq_branch_le_cell(SQ_CMP_VALUE, 0);
        sq_zero(SQ_TMP0);
        sq_sub(SQ_TMP0, SQ_TMP10);
        sq_copy_raw(SQ_TMP10, SQ_TMP0);
        gsym(skip);
    }

    gsym(zero_divisor);
    sq_copy_raw(SQ_REG(REG_IRET),
                return_remainder ? SQ_TMP11 : SQ_TMP10);
    sq_jump_dynamic(SQ_RET_SLOT);
    sq_define_if_undefined(name, start);
}

static void sq_emit_start(Sym *main_sym)
{
    int start = ind;
    sq_zero(SQ_FP);
    sq_copy_sym(SQ_SP, sq_get_stack_top(), 0);
    sq_emit_call_sym(main_sym, 0);
    sq_ins(sq_imm(SQ_REG(REG_IRET)), sq_imm(SQ_IO_EXIT),
           sq_code(ind + SQ_INSN_SIZE));
    sq_define_if_undefined("_start", start);
}

static int sq_section_order(const void *a, const void *b)
{
    const Section *sa = *(Section * const *)a;
    const Section *sb = *(Section * const *)b;
    if (sa == text_section)
        return -1;
    if (sb == text_section)
        return 1;
    return (int)sa->sh_num - (int)sb->sh_num;
}

static void sq_debug(const char *fmt, ...)
{
    va_list ap;
    if (!getenv("SUBLEQ_DEBUG"))
        return;
    va_start(ap, fmt);
    fprintf(stderr, "subleq: ");
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    va_end(ap);
}

static int sq_report_undefined(TCCState *s1)
{
    ElfW(Sym) *sym;
    int errors = 0;

    for_each_elem(symtab_section, 1, sym, ElfW(Sym)) {
        const char *name;
        if (sym->st_shndx != SHN_UNDEF)
            continue;
        if (ELFW(ST_BIND)(sym->st_info) == STB_WEAK)
            continue;
        name = (const char *)symtab_section->link->data + sym->st_name;
        if (!strcmp(name, "_fp_hw"))
            continue;
        fprintf(stderr, "tcc: error: unresolved reference to '%s'\n", name);
        errors = 1;
    }
    if (errors)
        s1->nb_errors = 1;
    return errors;
}

static int sq_reject_internal_overrides(TCCState *s1)
{
    static const char *const names[] = {
        "__sq_eq", "__sq_ne", "__sq_slt", "__sq_sle",
        "__sq_sgt", "__sq_sge", "__sq_ult", "__sq_ule",
        "__sq_ugt", "__sq_uge", "__sq_ld8u", "__sq_ld8s",
        "__sq_ld16u", "__sq_ld16s", "__sq_st8", "__sq_st16",
        "__sq_internal_shr_v1", "__sq_internal_udivmod_v1",
        "__sq_internal_uge_v1",
    };
    unsigned i;
    int errors = 0;

    for (i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        int index = sq_find_symbol(names[i]);
        ElfW(Sym) *sym;

        if (!index)
            continue;
        sym = (ElfW(Sym) *)symtab_section->data + index;
        if (sym->st_shndx == SHN_UNDEF)
            continue;
        fprintf(stderr, "tcc: error: SUBLEQ: helper '%s' cannot be overridden\n",
                names[i]);
        errors = 1;
    }
    if (errors)
        s1->nb_errors = 1;
    return errors;
}

static const char *const sq_runtime_symbols[] = {
    "memcpy", "memmove", "memset", "memcmp",
    "oisc_memcpy", "oisc_memset", "oisc_strlen", "oisc_strcmp",
    "oisc_shared_base_n", "oisc_shared_size_n",
    "oisc_strcpy", "strlen", "strcmp", "strncmp", "strcpy", "strncpy",
    "strcat", "strchr", "strrchr", "atoi", "puts", "putint", "putuint",
    "puthex", "printf", "malloc", "free", "calloc", "abort", "qsort",
};

static int sq_runtime_needed(TCCState *s1)
{
    Section *table = s1->symtab;
    ElfW(Sym) *sym;
    unsigned count;
    unsigned i;
    unsigned j;

    if (!table || !table->data || !table->link || !table->link->data)
        return 1;
    count = (unsigned)(table->data_offset / sizeof(ElfW(Sym)));
    for (i = 1; i < count; i++) {
        const char *name;
        sym = (ElfW(Sym) *)table->data + i;
        if (sym->st_shndx != SHN_UNDEF ||
            ELFW(ST_BIND)(sym->st_info) == STB_WEAK)
            continue;
        name = (const char *)table->link->data + sym->st_name;
        for (j = 0; j < sizeof(sq_runtime_symbols) /
                        sizeof(sq_runtime_symbols[0]); j++) {
            if (!strcmp(name, sq_runtime_symbols[j]))
                return 1;
        }
    }
    return 0;
}

ST_FUNC int tcc_output_subleq(TCCState *s1, const char *filename)
{
    Section **sections;
    int count = 0, i;
    uint32_t addr = 0;
    uint32_t image_size;
    uint8_t *image;
    struct SqHeader hdr;
    FILE *f;
    int main_index, entry_index;
    Sym main_sym;

    if (!s1->nostdlib && sq_runtime_needed(s1)) {
        char runtime[1024];
        if (!s1->tcc_lib_path)
            return tcc_error_noabort("SUBLEQ: library path is not configured");
        snprintf(runtime, sizeof(runtime), "%s/subleq/oisc.o", s1->tcc_lib_path);
        if (tcc_add_file(s1, runtime) < 0)
            return -1;
    }
    tcc_enter_state(s1);
    sq_debug("enter output");
    resolve_common_syms(s1);
    sq_debug("common symbols resolved");
    if (sq_reject_internal_overrides(s1)) {
        tcc_exit_state(s1);
        return -1;
    }

    main_index = sq_find_symbol("main");
    if (!main_index ||
        ((ElfW(Sym) *)symtab_section->data + main_index)->st_shndx == SHN_UNDEF) {
        int ret = tcc_error_noabort("SUBLEQ: missing main()");
        tcc_exit_state(s1);
        return ret;
    }

    cur_text_section = text_section;
    ind = text_section->data_offset;
    nocode_wanted = 0;

    sq_emit_builtin_putchar();
    sq_debug("putchar emitted");
    sq_emit_stream_id_helper();
    sq_debug("stream id emitted");
    sq_emit_stream_halt_helper();
    sq_debug("stream halt emitted");
    sq_emit_shared_helpers();
    sq_debug("shared helpers emitted");
    sq_emit_stream_send_helper();
    sq_emit_stream_recv_helper();
    sq_emit_stream_send_channel_helper();
    sq_emit_stream_recv_channel_helper();
    sq_debug("stream mailbox helpers emitted");
    sq_emit_builtin_getchar();
    sq_debug("getchar emitted");
    sq_emit_builtin_exit();
    sq_debug("exit emitted");
    sq_emit_vararg_helper();
    sq_debug("vararg helper emitted");
    sq_emit_mul_helper();
    sq_debug("mul helper emitted");
    sq_emit_signed_div_helper("__sq_div", 0);
    sq_emit_div_helper("__sq_udiv", 0);
    sq_emit_signed_div_helper("__sq_mod", 1);
    sq_emit_div_helper("__sq_umod", 1);
    sq_emit_internal_udivmod_helper();
    sq_emit_unsigned_cmp_helper("__sq_internal_uge_v1", TOK_GE, 2);
    sq_debug("division helpers emitted");
    sq_emit_bitwise_helper("__sq_and", '&');
    sq_emit_bitwise_helper("__sq_or", '|');
    sq_emit_bitwise_helper("__sq_xor", '^');
    sq_debug("bitwise helpers emitted");
    sq_emit_shift_helper("__sq_shl", TOK_SHL);
    sq_emit_shift_helper("__sq_shr", TOK_SHR);
    sq_emit_shift_helper("__sq_sar", TOK_SAR);
    sq_emit_shift_helper("__sq_internal_shr_v1", TOK_SHR);
    sq_debug("shift helpers emitted");
    sq_emit_narrow_load_helper("__sq_ld8u", 8, 0);
    sq_emit_narrow_load_helper("__sq_ld8s", 8, 1);
    sq_emit_narrow_load_helper("__sq_ld16u", 16, 0);
    sq_emit_narrow_load_helper("__sq_ld16s", 16, 1);
    sq_emit_narrow_store_helper("__sq_st8", 8);
    sq_emit_narrow_store_helper("__sq_st16", 16);
    sq_debug("narrow-memory helpers emitted");
    sq_emit_signed_cmp_helper("__sq_slt", TOK_LT, 2);
    sq_emit_signed_cmp_helper("__sq_sle", TOK_LE, 2);
    sq_emit_signed_cmp_helper("__sq_sgt", TOK_GT, 3);
    sq_emit_signed_cmp_helper("__sq_sge", TOK_GE, 3);
    sq_emit_unsigned_cmp_helper("__sq_ult", TOK_LT, 3);
    sq_emit_unsigned_cmp_helper("__sq_ule", TOK_LE, 3);
    sq_emit_unsigned_cmp_helper("__sq_ugt", TOK_GT, 2);
    sq_emit_unsigned_cmp_helper("__sq_uge", TOK_GE, 2);
    sq_emit_eq_helper("__sq_eq", 0);
    sq_emit_eq_helper("__sq_ne", 1);
    sq_debug("comparison helpers emitted");
    memset(&main_sym, 0, sizeof(main_sym));
    main_sym.c = main_index;
    main_sym.type.t = VT_FUNC;
    sq_debug("emit start");
    sq_emit_start(&main_sym);
    sq_debug("start emitted at text=%lu", (unsigned long)text_section->data_offset);
    text_section->data_offset = ind;

    sections = tcc_malloc(sizeof(*sections) * s1->nb_sections);
    for (i = 1; i < s1->nb_sections; i++) {
        Section *sec = s1->sections[i];
        if (sec->sh_flags & SHF_ALLOC)
            sections[count++] = sec;
    }
    qsort(sections, count, sizeof(*sections), sq_section_order);
    sq_debug("layout %d sections", count);

    for (i = 0; i < count; i++) {
        Section *sec = sections[i];
        sec->sh_size = sec->data_offset;
        if (sec == text_section)
            addr = 0;
        addr = (addr + 3u) & ~3u;
        sec->sh_addr = addr;
        addr += sec->sh_size;
    }
    if (addr > SQ_DATA_LIMIT)
        tcc_error_noabort("SUBLEQ: image exceeds target data limit");
    if (s1->nb_errors) {
        tcc_free(sections);
        tcc_exit_state(s1);
        return -1;
    }

    sq_debug("relocate symbols");
    if (sq_report_undefined(s1)) {
        tcc_free(sections);
        tcc_exit_state(s1);
        return -1;
    }
    relocate_syms(s1, symtab_section, 0);
    if (s1->nb_errors) {
        tcc_free(sections);
        tcc_exit_state(s1);
        return -1;
    }
    sq_debug("relocate sections");
    relocate_sections(s1);
    if (getenv("SUBLEQ_DEBUG")) {
        int n;
        for (n = 1; n < symtab_section->data_offset / sizeof(ElfW(Sym)); n++) {
            ElfW(Sym) *sym = (ElfW(Sym) *)symtab_section->data + n;
            const char *name = (const char *)symtab_section->link->data +
                               sym->st_name;
            if (sym->st_shndx == text_section->sh_num &&
                (!strcmp(name, "main") || !strcmp(name, "sumto") ||
                 !strcmp(name, "_start")))
                fprintf(stderr, "subleq: symbol %s=%08x\n",
                        name, (unsigned)sym->st_value);
        }
    }

    entry_index = sq_find_symbol("_start");
    if (!entry_index) {
        int ret = tcc_error_noabort("SUBLEQ: failed to define _start");
        tcc_free(sections);
        tcc_exit_state(s1);
        return ret;
    }

    image_size = 0;
    for (i = 0; i < count; i++) {
        Section *sec = sections[i];
        if (sec->sh_type != SHT_NOBITS &&
            sec->sh_addr + sec->sh_size > image_size)
            image_size = sec->sh_addr + sec->sh_size;
    }
    sq_debug("image size %u", image_size);
    image = tcc_mallocz(image_size);
    for (i = 0; i < count; i++) {
        Section *sec = sections[i];
        if (sec->sh_type != SHT_NOBITS)
            memcpy(image + sec->sh_addr, sec->data, sec->sh_size);
    }

    memset(&hdr, 0, sizeof(hdr));
    memcpy(hdr.magic, "SUBLEQ1", 8);
    hdr.version = 1;
    hdr.model = 0;
    hdr.entry = (uint32_t)((ElfW(Sym) *)symtab_section->data +
                           entry_index)->st_value;
    hdr.image_size = image_size;
    hdr.memory_size = SQ_MEMORY_SIZE;

    f = fopen(filename, "wb");
    if (!f) {
        int ret = tcc_error_noabort("could not write '%s'", filename);
        tcc_free(image);
        tcc_free(sections);
        tcc_exit_state(s1);
        return ret;
    }
    fwrite(&hdr, sizeof(hdr), 1, f);
    fwrite(image, image_size, 1, f);
    fclose(f);

    tcc_free(image);
    tcc_free(sections);
    tcc_exit_state(s1);
    return 0;
}

#endif
