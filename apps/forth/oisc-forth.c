#include "oisc.h"

#define STACK_SIZE 64
#define RETURN_SIZE 32
#define MAX_WORDS 96
#define MAX_CODE 256
#define MAX_NAME 31
#define MAX_CONTROL 16
#define MAX_CELLS 256

enum {
    OP_LIT = 1,
    OP_CALL,
    OP_ZBRANCH,
    OP_BRANCH
};

enum {
    P_ADD = 16,
    P_SUB,
    P_MUL,
    P_DIV,
    P_MOD,
    P_AND,
    P_OR,
    P_XOR,
    P_NEGATE,
    P_ABS,
    P_NOT,
    P_DUP,
    P_DROP,
    P_SWAP,
    P_OVER,
    P_ROT,
    P_NIP,
    P_TUCK,
    P_2DUP,
    P_2DROP,
    P_EQ,
    P_NE,
    P_LT,
    P_GT,
    P_LE,
    P_GE,
    P_ZEROEQ,
    P_ZEROLT,
    P_AT,
    P_STORE,
    P_CAT,
    P_CSTORE,
    P_HERE,
    P_ALLOT,
    P_COMMA,
    P_CELLS,
    P_CELLPLUS,
    P_EXECUTE,
    P_NEWWORD,
    P_COMPILEXT,
    P_COMPILELIT,
    P_COMPILEOP,
    P_COMPILEVALUE,
    P_CODELEN,
    P_PATCHCODE,
    P_CODEFETCH,
    P_WORDCOUNT,
    P_SEARCHNAME,
    P_DOT,
    P_PRINT,
    P_EMIT,
    P_CR,
    P_SPACE,
    P_KEY,
    P_DEPTH,
    P_WORDS,
    P_BYE,
    P_ABORT
};

struct word {
    char name[MAX_NAME + 1];
    int code[MAX_CODE];
    int len;
};

struct frame {
    int word;
    int ip;
};

static struct word words[MAX_WORDS];
static int word_count;
static int forth_stack[STACK_SIZE];
static int sp;
static int cells[MAX_CELLS];
static int cell_count;

static void run_word(int start);

static const char *const primitive_names[] = {
    "+", "-", "*", "/", "%", "&", "|", "^",
    "negate", "abs", "not",
    "dup", "drop", "swap", "over", "rot",
    "nip", "tuck", "2dup", "2drop",
    "=", "<>", "<", ">", "<=", ">=",
    "0=", "0<",
    "@", "!", "c@", "c!",
    "here", "allot", ",", "cells", "cell+", "execute",
    "new-word", "compile-xt", "compile-lit",
    "compile-op", "compile-value", "code-length", "patch-code",
    "code@",
    "word-count",
    "search-name",
    ".", "print",
    "emit", "cr", "space", "key", "depth", "words", "bye", "abort",
};

static const int primitive_ops[] = {
    P_ADD, P_SUB, P_MUL, P_DIV, P_MOD, P_AND, P_OR, P_XOR,
    P_NEGATE, P_ABS, P_NOT,
    P_DUP, P_DROP, P_SWAP, P_OVER, P_ROT,
    P_NIP, P_TUCK, P_2DUP, P_2DROP,
    P_EQ, P_NE, P_LT, P_GT, P_LE, P_GE,
    P_ZEROEQ, P_ZEROLT,
    P_AT, P_STORE, P_CAT, P_CSTORE,
    P_HERE, P_ALLOT, P_COMMA, P_CELLS, P_CELLPLUS, P_EXECUTE,
    P_NEWWORD, P_COMPILEXT, P_COMPILELIT,
    P_COMPILEOP, P_COMPILEVALUE, P_CODELEN, P_PATCHCODE,
    P_CODEFETCH,
    P_WORDCOUNT, P_SEARCHNAME,
    P_DOT, P_PRINT,
    P_EMIT, P_CR, P_SPACE, P_KEY, P_DEPTH, P_WORDS, P_BYE, P_ABORT,
};

static int primitive_count(void)
{
    return (int)(sizeof(primitive_names) / sizeof(primitive_names[0]));
}

static int string_equal(const char *a, const char *b)
{
    while (*a && *a == *b) {
        a = a + 1;
        b = b + 1;
    }
    return *a == *b;
}

static void fail(const char *message)
{
    puts("forth: error");
    puts(message);
    exit(1);
}

static void push(int value)
{
    if (sp >= STACK_SIZE)
        fail("stack overflow");
    forth_stack[sp] = value;
    sp = sp + 1;
}

static int pop(void)
{
    if (sp <= 0)
        fail("stack underflow");
    sp = sp - 1;
    return forth_stack[sp];
}

static int read_char(void)
{
    return getchar();
}

static int read_token(char *token)
{
    int c;
    int n = 0;

    for (;;) {
        c = read_char();
        if (c == 0)
            return 0;
        if (c == '\\') {
            while (c != 0 && c != '\n')
                c = read_char();
            continue;
        }
        if (c != ' ' && c != '\t' && c != '\r' && c != '\n')
            break;
    }

    while (c != 0 && c != ' ' && c != '\t' && c != '\r' && c != '\n') {
        if (n >= MAX_NAME)
            fail("token too long");
        token[n] = (char)c;
        n = n + 1;
        c = read_char();
    }
    token[n] = 0;
    return n != 0;
}

static void skip_paren_comment(void)
{
    char token[MAX_NAME + 1];

    while (read_token(token)) {
        if (string_equal(token, ")"))
            return;
    }
    fail("unterminated parenthesized comment");
}

static int digit_value(int c, int base)
{
    int value = -1;

    if (c >= '0' && c <= '9')
        value = c - '0';
    else if (c >= 'a' && c <= 'f')
        value = c - 'a' + 10;
    else if (c >= 'A' && c <= 'F')
        value = c - 'A' + 10;
    if (value < 0 || value >= base)
        return -1;
    return value;
}

static int parse_number(const char *text, int *value)
{
    int sign = 1;
    int base = 10;
    int result = 0;
    int digits = 0;
    int digit;

    if (*text == '-') {
        sign = -1;
        text = text + 1;
    } else if (*text == '+') {
        text = text + 1;
    }
    if (text[0] == '0' && (text[1] == 'x' || text[1] == 'X')) {
        base = 16;
        text = text + 2;
    }
    while (*text) {
        digit = digit_value(*text, base);
        if (digit < 0)
            return 0;
        result = result * base + digit;
        digits = digits + 1;
        text = text + 1;
    }
    if (!digits)
        return 0;
    *value = result * sign;
    return 1;
}

static int find_primitive(const char *name)
{
    int i;

    for (i = 0; i < primitive_count(); i = i + 1) {
        if (string_equal(name, primitive_names[i]))
            return primitive_ops[i];
    }
    return 0;
}

static int find_word(const char *name)
{
    int i;

    for (i = 0; i < word_count; i = i + 1) {
        if (string_equal(name, words[i].name))
            return i;
    }
    return -1;
}

static void copy_name(char *dst, const char *src)
{
    int n = 0;

    while (src[n] && n < MAX_NAME) {
        dst[n] = src[n];
        n = n + 1;
    }
    dst[n] = 0;
}

static int create_word(const char *name)
{
    if (word_count >= MAX_WORDS)
        fail("dictionary full");
    copy_name(words[word_count].name, name);
    words[word_count].len = 0;
    word_count = word_count + 1;
    return word_count - 1;
}

static void emit_code(int word, int value)
{
    if (words[word].len >= MAX_CODE)
        fail("definition too large");
    words[word].code[words[word].len] = value;
    words[word].len = words[word].len + 1;
}

static void execute_primitive(int op)
{
    int a;
    int b;
    int address;
    char name[MAX_NAME + 1];

    switch (op) {
    case P_ADD:
        b = pop();
        a = pop();
        push(a + b);
        return;
    case P_SUB:
        b = pop();
        a = pop();
        push(a - b);
        return;
    case P_MUL:
        b = pop();
        a = pop();
        push(a * b);
        return;
    case P_DIV:
        b = pop();
        a = pop();
        if (b == 0)
            fail("division by zero");
        push(a / b);
        return;
    case P_MOD:
        b = pop();
        a = pop();
        if (b == 0)
            fail("division by zero");
        push(a % b);
        return;
    case P_AND:
        b = pop();
        a = pop();
        push(a & b);
        return;
    case P_OR:
        b = pop();
        a = pop();
        push(a | b);
        return;
    case P_XOR:
        b = pop();
        a = pop();
        push(a ^ b);
        return;
    case P_NEGATE:
        push(-pop());
        return;
    case P_ABS:
        a = pop();
        push(a < 0 ? -a : a);
        return;
    case P_NOT:
        push(pop() == 0 ? -1 : 0);
        return;
    case P_DUP:
        a = pop();
        push(a);
        push(a);
        return;
    case P_DROP:
        pop();
        return;
    case P_SWAP:
        b = pop();
        a = pop();
        push(b);
        push(a);
        return;
    case P_OVER:
        if (sp < 2)
            fail("stack underflow");
        push(forth_stack[sp - 2]);
        return;
    case P_ROT:
        if (sp < 3)
            fail("stack underflow");
        a = forth_stack[sp - 3];
        forth_stack[sp - 3] = forth_stack[sp - 2];
        forth_stack[sp - 2] = forth_stack[sp - 1];
        forth_stack[sp - 1] = a;
        return;
    case P_NIP:
        if (sp < 2)
            fail("stack underflow");
        forth_stack[sp - 2] = forth_stack[sp - 1];
        sp = sp - 1;
        return;
    case P_TUCK:
        b = pop();
        a = pop();
        push(b);
        push(a);
        push(b);
        return;
    case P_2DUP:
        if (sp < 2)
            fail("stack underflow");
        a = forth_stack[sp - 2];
        b = forth_stack[sp - 1];
        push(a);
        push(b);
        return;
    case P_2DROP:
        pop();
        pop();
        return;
    case P_EQ:
        b = pop();
        a = pop();
        push(a == b ? -1 : 0);
        return;
    case P_NE:
        b = pop();
        a = pop();
        push(a != b ? -1 : 0);
        return;
    case P_LT:
        b = pop();
        a = pop();
        push(a < b ? -1 : 0);
        return;
    case P_GT:
        b = pop();
        a = pop();
        push(a > b ? -1 : 0);
        return;
    case P_LE:
        b = pop();
        a = pop();
        push(a <= b ? -1 : 0);
        return;
    case P_GE:
        b = pop();
        a = pop();
        push(a >= b ? -1 : 0);
        return;
    case P_ZEROEQ:
        push(pop() == 0 ? -1 : 0);
        return;
    case P_ZEROLT:
        push(pop() < 0 ? -1 : 0);
        return;
    case P_AT:
        address = pop();
        push(*(int *)address);
        return;
    case P_STORE:
        address = pop();
        a = pop();
        *(int *)address = a;
        return;
    case P_CAT:
        address = pop();
        push((unsigned char)*(char *)address);
        return;
    case P_CSTORE:
        address = pop();
        a = pop();
        *(char *)address = (char)a;
        return;
    case P_HERE:
        push((int)&cells[cell_count]);
        return;
    case P_ALLOT:
        a = pop();
        if (a < 0 || a > MAX_CELLS - cell_count)
            fail("allot out of range");
        cell_count = cell_count + a;
        return;
    case P_COMMA:
        if (cell_count >= MAX_CELLS)
            fail("data space full");
        cells[cell_count] = pop();
        cell_count = cell_count + 1;
        return;
    case P_CELLS:
        push(pop() * 4);
        return;
    case P_CELLPLUS:
        push(pop() + 4);
        return;
    case P_EXECUTE:
        a = pop();
        if (a >= 0 && a < word_count)
            run_word(a);
        else if (a < 0)
            execute_primitive(-a);
        else
            fail("bad execution token");
        return;
    case P_NEWWORD:
        b = pop();
        address = pop();
        if (b < 0 || b > MAX_NAME)
            fail("bad word name length");
        for (a = 0; a < b; a++)
            name[a] = (char)*(int *)(address + a * 4);
        name[b] = 0;
        push(create_word(name));
        return;
    case P_COMPILEXT:
        b = pop();
        a = pop();
        if (a < 0 || a >= word_count)
            fail("bad compile word");
        if (b >= 0) {
            if (b >= word_count)
                fail("bad user execution token");
            emit_code(a, OP_CALL);
            emit_code(a, b);
        } else {
            emit_code(a, -b);
        }
        return;
    case P_COMPILELIT:
        b = pop();
        a = pop();
        if (a < 0 || a >= word_count)
            fail("bad compile word");
        emit_code(a, OP_LIT);
        emit_code(a, b);
        return;
    case P_COMPILEOP:
        b = pop();
        a = pop();
        if (a < 0 || a >= word_count)
            fail("bad compile word");
        emit_code(a, b);
        return;
    case P_COMPILEVALUE:
        b = pop();
        a = pop();
        if (a < 0 || a >= word_count)
            fail("bad compile word");
        emit_code(a, b);
        return;
    case P_CODELEN:
        a = pop();
        if (a < 0 || a >= word_count)
            fail("bad code word");
        push(words[a].len);
        return;
    case P_PATCHCODE:
        b = pop();
        address = pop();
        a = pop();
        if (a < 0 || a >= word_count || address < 0 ||
            address >= words[a].len)
            fail("bad code patch");
        words[a].code[address] = b;
        return;
    case P_CODEFETCH:
        address = pop();
        a = pop();
        if (a < 0 || a >= word_count || address < 0 ||
            address >= words[a].len)
            fail("bad code fetch");
        push(words[a].code[address]);
        return;
    case P_WORDCOUNT:
        push(word_count);
        return;
    case P_SEARCHNAME:
        b = pop();
        address = pop();
        if (b < 0 || b > MAX_NAME)
            fail("bad search name length");
        for (a = 0; a < b; a++)
            name[a] = (char)*(int *)(address + a * 4);
        name[b] = 0;
        a = find_word(name);
        if (a >= 0) {
            push(a);
            push(-1);
        } else {
            a = find_primitive(name);
            if (a) {
                push(-a);
                push(-1);
            } else {
                push(0);
                push(0);
            }
        }
        return;
    case P_DOT:
        putint(pop());
        putchar(' ');
        return;
    case P_PRINT:
        putint(pop());
        return;
    case P_EMIT:
        putchar(pop());
        return;
    case P_CR:
        putchar('\n');
        return;
    case P_SPACE:
        putchar(' ');
        return;
    case P_KEY:
        push(read_char());
        return;
    case P_DEPTH:
        push(sp);
        return;
    case P_WORDS:
        for (a = 0; a < word_count; a = a + 1) {
            puts(words[a].name);
        }
        return;
    case P_BYE:
        exit(0);
        return;
    case P_ABORT:
        fail("abort");
        return;
    default:
        fail("unknown primitive");
    }
}

static void run_word(int start)
{
    struct frame returns[RETURN_SIZE];
    int depth = 0;
    int current = start;
    int ip = 0;
    int op;
    int arg;

    for (;;) {
        if (ip >= words[current].len) {
            if (depth == 0)
                return;
            depth = depth - 1;
            current = returns[depth].word;
            ip = returns[depth].ip;
            continue;
        }
        op = words[current].code[ip];
        ip = ip + 1;
        if (op == OP_LIT) {
            push(words[current].code[ip]);
            ip = ip + 1;
        } else if (op == OP_CALL) {
            if (depth >= RETURN_SIZE)
                fail("return stack overflow");
            returns[depth].word = current;
            returns[depth].ip = ip + 1;
            depth = depth + 1;
            current = words[current].code[ip];
            ip = 0;
        } else if (op == OP_ZBRANCH) {
            arg = words[current].code[ip];
            ip = ip + 1;
            if (pop() == 0)
                ip = arg;
        } else if (op == OP_BRANCH) {
            ip = words[current].code[ip];
        } else if (op >= P_ADD && op <= P_ABORT) {
            execute_primitive(op);
        } else {
            fail("bad instruction");
        }
    }
}

static void execute_token(const char *token)
{
    int value;
    int index;
    int primitive;

    if (parse_number(token, &value)) {
        push(value);
        return;
    }
    index = find_word(token);
    if (index >= 0) {
        run_word(index);
        return;
    }
    primitive = find_primitive(token);
    if (primitive) {
        execute_primitive(primitive);
        return;
    }
    fail("unknown word");
}

static void patch_branch(int word, int patch, int target)
{
    if (patch < 0 || patch >= words[word].len)
        fail("bad branch patch");
    words[word].code[patch] = target;
}

static int compile_control(int word, const char *token, int *ctrl_kind,
                           int *ctrl_value, int *ctrl_extra, int *ctrl_depth)
{
    int patch;

    if (string_equal(token, "if")) {
        if (*ctrl_depth >= MAX_CONTROL)
            fail("control stack overflow");
        emit_code(word, OP_ZBRANCH);
        emit_code(word, 0);
        ctrl_kind[*ctrl_depth] = 1;
        ctrl_value[*ctrl_depth] = words[word].len - 1;
        *ctrl_depth = *ctrl_depth + 1;
        return 1;
    }
    if (string_equal(token, "else")) {
        if (*ctrl_depth <= 0 || ctrl_kind[*ctrl_depth - 1] != 1)
            fail("else without if");
        emit_code(word, OP_BRANCH);
        emit_code(word, 0);
        patch = ctrl_value[*ctrl_depth - 1];
        patch_branch(word, patch, words[word].len);
        ctrl_kind[*ctrl_depth - 1] = 2;
        ctrl_value[*ctrl_depth - 1] = words[word].len - 1;
        return 1;
    }
    if (string_equal(token, "then")) {
        if (*ctrl_depth <= 0 ||
            (ctrl_kind[*ctrl_depth - 1] != 1 &&
             ctrl_kind[*ctrl_depth - 1] != 2))
            fail("then without if");
        patch_branch(word, ctrl_value[*ctrl_depth - 1], words[word].len);
        *ctrl_depth = *ctrl_depth - 1;
        return 1;
    }
    if (string_equal(token, "begin")) {
        if (*ctrl_depth >= MAX_CONTROL)
            fail("control stack overflow");
        ctrl_kind[*ctrl_depth] = 3;
        ctrl_value[*ctrl_depth] = words[word].len;
        ctrl_extra[*ctrl_depth] = 0;
        *ctrl_depth = *ctrl_depth + 1;
        return 1;
    }
    if (string_equal(token, "while")) {
        if (*ctrl_depth <= 0 || ctrl_kind[*ctrl_depth - 1] != 3)
            fail("while without begin");
        emit_code(word, OP_ZBRANCH);
        emit_code(word, 0);
        ctrl_kind[*ctrl_depth - 1] = 4;
        ctrl_extra[*ctrl_depth - 1] = words[word].len - 1;
        return 1;
    }
    if (string_equal(token, "repeat")) {
        if (*ctrl_depth <= 0 || ctrl_kind[*ctrl_depth - 1] != 4)
            fail("repeat without while");
        emit_code(word, OP_BRANCH);
        emit_code(word, ctrl_value[*ctrl_depth - 1]);
        patch_branch(word, ctrl_extra[*ctrl_depth - 1], words[word].len);
        *ctrl_depth = *ctrl_depth - 1;
        return 1;
    }
    if (string_equal(token, "until")) {
        if (*ctrl_depth <= 0 || ctrl_kind[*ctrl_depth - 1] != 3)
            fail("until without begin");
        emit_code(word, OP_ZBRANCH);
        emit_code(word, ctrl_value[*ctrl_depth - 1]);
        *ctrl_depth = *ctrl_depth - 1;
        return 1;
    }
    if (string_equal(token, "again")) {
        if (*ctrl_depth <= 0 || ctrl_kind[*ctrl_depth - 1] != 3)
            fail("again without begin");
        emit_code(word, OP_BRANCH);
        emit_code(word, ctrl_value[*ctrl_depth - 1]);
        *ctrl_depth = *ctrl_depth - 1;
        return 1;
    }
    return 0;
}

static void compile_colon(void)
{
    char token[MAX_NAME + 1];
    int word;
    int value;
    int index;
    int primitive;
    int ctrl_kind[MAX_CONTROL];
    int ctrl_value[MAX_CONTROL];
    int ctrl_extra[MAX_CONTROL];
    int ctrl_depth = 0;

    if (!read_token(token))
        fail("missing definition name");
    if (find_word(token) >= 0)
        fail("duplicate definition");
    word = create_word(token);
    for (;;) {
        if (!read_token(token))
            fail("unterminated definition");
        if (string_equal(token, "(")) {
            skip_paren_comment();
            continue;
        }
        if (string_equal(token, ";")) {
            if (ctrl_depth != 0)
                fail("unbalanced control structure");
            return;
        }
        if (compile_control(word, token, ctrl_kind, ctrl_value, ctrl_extra,
                            &ctrl_depth))
            continue;
        if (string_equal(token, "recurse")) {
            emit_code(word, OP_CALL);
            emit_code(word, word);
            continue;
        }
        if (string_equal(token, "'")) {
            int primitive;
            if (!read_token(token))
                fail("missing tick target");
            index = find_word(token);
            primitive = index < 0 ? find_primitive(token) : 0;
            if (index < 0 && primitive == 0)
                fail("unknown tick target");
            emit_code(word, OP_LIT);
            emit_code(word, index >= 0 ? index : -primitive);
            continue;
        }
        if (parse_number(token, &value)) {
            emit_code(word, OP_LIT);
            emit_code(word, value);
            continue;
        }
        index = find_word(token);
        if (index >= 0) {
            emit_code(word, OP_CALL);
            emit_code(word, index);
            continue;
        }
        primitive = find_primitive(token);
        if (primitive) {
            emit_code(word, primitive);
            continue;
        }
        fail("unknown word in definition");
    }
}

static void define_variable(void)
{
    char token[MAX_NAME + 1];
    int word;

    if (!read_token(token))
        fail("missing variable name");
    if (cell_count >= MAX_CELLS)
        fail("data space full");
    word = create_word(token);
    emit_code(word, OP_LIT);
    emit_code(word, (int)&cells[cell_count]);
    cell_count = cell_count + 1;
}

static void define_constant(void)
{
    char token[MAX_NAME + 1];
    int word;

    if (!read_token(token))
        fail("missing constant name");
    word = create_word(token);
    emit_code(word, OP_LIT);
    emit_code(word, pop());
}

static void tick_word(void)
{
    char token[MAX_NAME + 1];
    int index;

    if (!read_token(token))
        fail("missing tick target");
    index = find_word(token);
    if (index >= 0) {
        push(index);
    } else {
        int primitive = find_primitive(token);
        if (primitive == 0)
            fail("unknown tick target");
        push(-primitive);
    }
}

int main(void)
{
    char token[MAX_NAME + 1];

    while (read_token(token)) {
        if (string_equal(token, "(")) {
            skip_paren_comment();
        } else if (string_equal(token, ":")) {
            compile_colon();
        } else if (string_equal(token, "variable")) {
            define_variable();
        } else if (string_equal(token, "constant")) {
            define_constant();
        } else if (string_equal(token, "'")) {
            tick_word();
        } else {
            execute_token(token);
        }
    }
    return 0;
}
