#include <errno.h>
#include <inttypes.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

#include "subleq.h"

struct image {
    struct sq_header header;
    uint8_t *data;
};

struct patch {
    size_t offset;
    char *expr;
};

struct symbol {
    char *name;
    uint32_t value;
};

struct symbols {
    struct symbol *items;
    size_t count;
    size_t capacity;
};

struct bank {
    uint32_t *words;
    size_t count;
    size_t capacity;
    size_t declared;
};

struct banked_patch {
    int data;
    unsigned bank;
    size_t offset;
    char *expr;
};

struct stream_bank {
    uint8_t *data;
    size_t size;
    size_t capacity;
    size_t declared;
    int declared_set;
    int perms_set;
    uint32_t perms;
};

struct streamed_patch {
    unsigned bank;
    size_t offset;
    char *expr;
};

struct simd_patch {
    size_t offset;
    char *expr;
};

struct streamed_queue_config {
    uint32_t channel;
    uint32_t source;
    uint32_t target;
    uint32_t capacity;
};

struct streamed_local_config {
    uint32_t stream;
    uint32_t bank;
};

struct streamed_image {
    uint32_t bank_count;
    uint32_t stream_count;
    int strict_channels;
    uint32_t *stream_pcs;
    struct stream_bank *banks;
    uint32_t queue_count;
    struct streamed_queue_config *queues;
    uint32_t *local_banks;
    int has_context;
    uint32_t context_base;
    int has_shared;
    uint32_t shared_bank;
    int has_shared2;
    uint32_t shared_bank2;
    uint8_t *channel_allowed;
};

struct simd_image {
    uint32_t lane_count;
    uint32_t code_size;
    uint32_t data_size;
    uint32_t entry;
    const uint8_t *code;
    const uint8_t *data;
    size_t data_stride;
};

struct streamed_queue {
    uint32_t *values;
    uint32_t capacity;
    uint32_t head;
    uint32_t tail;
    uint32_t count;
    uint32_t high_water;
};

enum {
    MP_RUNNABLE,
    MP_WAITING_SEND,
    MP_WAITING_RECV,
    MP_HALTED
};

struct mp_core {
    uint32_t pc;
    uint32_t data_addr;
    uint32_t value;
    uint32_t peer;
    uint32_t channel;
    uint64_t steps;
    uint64_t send_waits;
    uint64_t recv_waits;
    uint64_t wakeups;
    int state;
};

static uint64_t instruction_limit = UINT64_C(1000000000);
static int show_stats;
static int profile_json;
static int streamed_trace_writes;
static int streamed_trace_json;
static uint64_t streamed_trace_seq;

struct profile_counts {
    uint64_t word_reads;
    uint64_t word_writes;
    uint64_t code_writes;
    uint64_t branch_taken;
    uint64_t branch_not_taken;
    uint64_t pc_redirects;
    uint64_t control_ops;
    uint64_t input_ops;
    uint64_t output_ops;
    uint64_t lane_ops;
    uint64_t data_ops;
    uint64_t lane_slots;
    uint64_t data_lane_ops;
    uint64_t masked_noops;
};

static struct profile_counts profile;

static void print_profile_json(uint32_t model, uint32_t lanes,
                               uint64_t instructions, uint64_t code_bytes,
                               uint64_t memory_bytes, uint64_t steps)
{
    if (!profile_json)
        return;
    fprintf(stderr,
            "{\"model\":%" PRIu32 ",\"instructions\":%" PRIu64
            ",\"steps\":%" PRIu64 ",\"lanes\":%" PRIu32
            ",\"code_bytes\":%" PRIu64 ",\"memory_bytes\":%" PRIu64
            ",\"word_reads\":%" PRIu64 ",\"word_writes\":%" PRIu64
            ",\"code_writes\":%" PRIu64
            ",\"branch_taken\":%" PRIu64
            ",\"branch_not_taken\":%" PRIu64
            ",\"pc_redirects\":%" PRIu64
            ",\"control_ops\":%" PRIu64
            ",\"input_ops\":%" PRIu64
            ",\"output_ops\":%" PRIu64
            ",\"lane_ops\":%" PRIu64
            ",\"data_ops\":%" PRIu64
            ",\"lane_slots\":%" PRIu64
            ",\"data_lane_ops\":%" PRIu64
            ",\"masked_noops\":%" PRIu64 "}\n",
            model, instructions, steps, lanes, code_bytes, memory_bytes,
            profile.word_reads, profile.word_writes, profile.code_writes,
            profile.branch_taken, profile.branch_not_taken,
            profile.pc_redirects,
            profile.control_ops, profile.input_ops, profile.output_ops,
            profile.lane_ops, profile.data_ops, profile.lane_slots,
            profile.data_lane_ops, profile.masked_noops);
}

static void die(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    fputs("sqvm: ", stderr);
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    va_end(ap);
    exit(1);
}

static void *xmalloc(size_t size)
{
    void *p = malloc(size ? size : 1);
    if (!p)
        die("out of memory");
    return p;
}

static void *xrealloc(void *p, size_t size)
{
    p = realloc(p, size ? size : 1);
    if (!p)
        die("out of memory");
    return p;
}

static char *xstrdup(const char *s)
{
    size_t n = strlen(s) + 1;
    char *p = xmalloc(n);
    memcpy(p, s, n);
    return p;
}

static int read_line(FILE *f, char **p_line, size_t *p_capacity)
{
    char *line;
    size_t length = 0;
    int ch;

    if (*p_capacity == 0) {
        *p_capacity = 128;
        *p_line = xrealloc(*p_line, *p_capacity);
    }
    line = *p_line;
    while ((ch = fgetc(f)) != EOF) {
        if (length + 1 >= *p_capacity) {
            *p_capacity *= 2;
            line = xrealloc(line, *p_capacity);
            *p_line = line;
        }
        if (ch == '\n')
            break;
        line[length++] = (char)ch;
    }
    if (ch == EOF && length == 0)
        return -1;
    line[length] = 0;
    return 0;
}

static void usage(FILE *out)
{
    fputs(
        "usage: sqvm asm INPUT.sq -o OUTPUT.slexe\n"
        "       sqvm wrap-streamed INPUT.slexe -o OUTPUT.slexe"
        " [--streams N] [--context BASE]"
        " [--shared SIZE] [--shared2 SIZE]"
        " [--queue SOURCE:TARGET:CAPACITY[:CHANNEL]]"
        " [--strict-channels]\n"
        "       sqvm run INPUT.slexe [--trace] [--stats] [--memory BYTES]"
        " [--trace-json] [--profile-json] [--max-steps N] [--] [ARG...]\n"
        "       sqvm run-source INPUT.sq [--trace] [--trace-json]"
        " [--profile-json] [--stats] [--max-steps N]\n"
        "       sqvm disasm INPUT.slexe\n"
        "\n"
        "SUBLEQ programs are byte-addressed. Instructions and data are\n"
        "32-bit little-endian words, and unaligned word access is defined.\n",
        out);
}

static void read_exact(FILE *f, void *buf, size_t size, const char *what)
{
    if (fread(buf, 1, size, f) != size)
        die("short read from %s", what);
}

static void write_exact(FILE *f, const void *buf, size_t size, const char *what)
{
    if (fwrite(buf, 1, size, f) != size)
        die("short write to %s", what);
}

static uint64_t parse_u64(const char *s, const char *what)
{
    char *end;
    unsigned long long value;

    errno = 0;
    value = strtoull(s, &end, 0);
    if (errno || end == s || *end)
        die("bad %s '%s'", what, s);
    return (uint64_t)value;
}

static struct image read_image(const char *path)
{
    struct image img;
    FILE *f = fopen(path, "rb");
    long end;

    if (!f)
        die("cannot open '%s': %s", path, strerror(errno));
    memset(&img, 0, sizeof(img));
    read_exact(f, &img.header, sizeof(img.header), path);
    if (memcmp(img.header.magic, SQ_MAGIC, SQ_MAGIC_SIZE) != 0)
        die("'%s' is not a SUBLEQ image", path);
    if (img.header.version != SQ_VERSION)
        die("unsupported image version %" PRIu32, img.header.version);
    if (img.header.model != SQ_MODEL_FLAT &&
        img.header.model != SQ_MODEL_BANKED &&
        img.header.model != SQ_MODEL_BANKED_MP &&
        img.header.model != SQ_MODEL_STREAMED &&
        img.header.model != SQ_MODEL_SIMD)
        die("unsupported image model %" PRIu32, img.header.model);
    if (img.header.model == SQ_MODEL_FLAT &&
        img.header.image_size > img.header.memory_size)
        die("image does not fit in its declared memory");
    if (img.header.model == SQ_MODEL_FLAT &&
        img.header.memory_size < SQ_DEFAULT_MEMORY_SIZE)
        img.header.memory_size = SQ_DEFAULT_MEMORY_SIZE;
    if (fseek(f, 0, SEEK_END) != 0)
        die("cannot seek '%s'", path);
    end = ftell(f);
    if (end < 0 || (uint64_t)end != sizeof(img.header) + img.header.image_size)
        die("image size does not match header");
    if (fseek(f, (long)sizeof(img.header), SEEK_SET) != 0)
        die("cannot seek '%s'", path);
    img.data = xmalloc(img.header.image_size);
    read_exact(f, img.data, img.header.image_size, path);
    fclose(f);
    return img;
}

static void write_image(const char *path, const struct image *img)
{
    FILE *f = fopen(path, "wb");
    if (!f)
        die("cannot create '%s': %s", path, strerror(errno));
    write_exact(f, &img->header, sizeof(img->header), path);
    write_exact(f, img->data, img->header.image_size, path);
    if (fclose(f) != 0)
        die("cannot close '%s'", path);
}

static uint32_t mem_read32(const uint8_t *mem, uint32_t addr)
{
    return sq_read32(mem + addr);
}

static void mem_write32(uint8_t *mem, uint32_t addr, uint32_t value)
{
    sq_write32(mem + addr, value);
}

static void init_flat_args(uint8_t *mem, uint32_t memory_size,
                           int argc, char **argv)
{
    uint32_t cursor = SQ_COMMAND_LINE_BASE + (uint32_t)(argc + 1) * 4;
    int i;

    if (SQ_ABI_ARGV_ADDR + 4 > memory_size ||
        cursor > memory_size)
        die("argument area does not fit in memory");
    for (i = 0; i < argc; i++) {
        size_t len = strlen(argv[i]) + 1;
        if ((uint64_t)cursor + len > memory_size)
            die("command line does not fit in memory");
        memcpy(mem + cursor, argv[i], len);
        mem_write32(mem, SQ_COMMAND_LINE_BASE + (uint32_t)i * 4, cursor);
        cursor = (uint32_t)((cursor + len + 3u) & ~3u);
    }
    mem_write32(mem, SQ_COMMAND_LINE_BASE + (uint32_t)argc * 4, 0);
    mem_write32(mem, SQ_ABI_ARGC_ADDR, (uint32_t)argc);
    mem_write32(mem, SQ_ABI_ARGV_ADDR, SQ_COMMAND_LINE_BASE);
}

static uint32_t banked_u32(const uint8_t **pp, const uint8_t *end)
{
    uint32_t v;
    if (*pp > end || (size_t)(end - *pp) < 4)
        die("truncated banked image header");
    v = sq_read32(*pp);
    *pp += 4;
    return v;
}

static uint64_t banked_bytes(uint32_t words)
{
    return (uint64_t)words * 4;
}

static uint32_t streamed_u32(const uint8_t **pp, const uint8_t *end,
                             const char *what)
{
    uint32_t v;
    if (*pp > end || (size_t)(end - *pp) < 4)
        die("truncated streamed %s", what);
    v = sq_read32(*pp);
    *pp += 4;
    return v;
}

static size_t streamed_padded_size(uint32_t size)
{
    return ((size_t)size + 3u) & ~(size_t)3u;
}

static void free_streamed_image(struct streamed_image *img)
{
    uint32_t i;
    if (!img)
        return;
    for (i = 0; i < img->bank_count; i++)
        free(img->banks[i].data);
    free(img->banks);
    free(img->stream_pcs);
    free(img->queues);
    free(img->local_banks);
    free(img->channel_allowed);
    memset(img, 0, sizeof(*img));
}

static struct streamed_image load_streamed_image(const struct image *img)
{
    const uint8_t *p = img->data;
    const uint8_t *end = img->data + img->header.image_size;
    struct streamed_image out;
    uint32_t bank_count;
    uint32_t stream_count;
    uint32_t *sizes = NULL;
    uint32_t *perms = NULL;
    uint32_t i;

    memset(&out, 0, sizeof(out));
    if (img->header.entry != 0 || img->header.memory_size != 0 ||
        img->header.flags != 0 || img->header.reserved[0] != 0 ||
        img->header.reserved[1] != 0)
        die("invalid streamed image header fields");

    bank_count = streamed_u32(&p, end, "bank count");
    stream_count = streamed_u32(&p, end, "stream count");
    if (bank_count == 0 || bank_count > SQ_LOCAL_BANK)
        die("unsupported streamed bank count %" PRIu32, bank_count);
    if (stream_count == 0 || stream_count > 64)
        die("unsupported streamed stream count %" PRIu32, stream_count);

    sizes = xmalloc(bank_count * sizeof(*sizes));
    perms = xmalloc(bank_count * sizeof(*perms));
    for (i = 0; i < bank_count; i++) {
        sizes[i] = streamed_u32(&p, end, "bank size");
        if (sizes[i] > UINT32_C(0x01000000))
            die("streamed bank %" PRIu32 " exceeds 24-bit address space", i);
    }
    out.stream_count = stream_count;
    out.stream_pcs = xmalloc(stream_count * sizeof(*out.stream_pcs));
    for (i = 0; i < stream_count; i++)
        out.stream_pcs[i] = streamed_u32(&p, end, "stream pc");
    for (i = 0; i < bank_count; i++) {
        perms[i] = streamed_u32(&p, end, "bank permissions");
        if ((perms[i] & ~(SQ_PERM_READ | SQ_PERM_WRITE | SQ_PERM_EXEC)) != 0)
            die("invalid permissions for streamed bank %" PRIu32, i);
    }

    out.bank_count = bank_count;
    out.banks = xmalloc(bank_count * sizeof(*out.banks));
    memset(out.banks, 0, bank_count * sizeof(*out.banks));
    for (i = 0; i < bank_count; i++) {
        size_t size = sizes[i];
        size_t padded = streamed_padded_size(sizes[i]);
        if (p > end || (size_t)(end - p) < padded)
            die("truncated streamed bank %" PRIu32 " data", i);
        out.banks[i].data = xmalloc(size ? size : 1);
        if (size)
            memcpy(out.banks[i].data, p, size);
        out.banks[i].size = size;
        out.banks[i].capacity = size;
        out.banks[i].perms = perms[i];
        p += padded;
    }
    free(sizes);
    free(perms);
    if ((size_t)(end - p) >= 12u) {
        uint32_t extension_size = streamed_u32(&p, end, "queue extension size");
        const uint8_t *extension_end;
        uint32_t flags;
        uint32_t j;

        if ((size_t)(end - p) < extension_size)
            die("truncated streamed queue extension");
        extension_end = p + extension_size;
        flags = streamed_u32(&p, extension_end, "queue extension flags");
        if ((flags & ~(SQ_STREAMED_EXT_LOCAL_BANKS |
                       SQ_STREAMED_EXT_CONTEXT |
                       SQ_STREAMED_EXT_CHANNELS |
                       SQ_STREAMED_EXT_SHARED |
                       SQ_STREAMED_EXT_SHARED2 |
                       SQ_STREAMED_EXT_STRICT_CHANNELS)) != 0)
            die("unsupported streamed queue extension flags");
        out.strict_channels =
            (flags & SQ_STREAMED_EXT_STRICT_CHANNELS) != 0;
        out.queue_count = streamed_u32(&p, extension_end, "queue count");
        if (out.queue_count > 4096)
            die("unsupported streamed queue count %" PRIu32,
                out.queue_count);
        out.queues = xmalloc((out.queue_count ? out.queue_count : 1) *
                             sizeof(*out.queues));
        for (j = 0; j < out.queue_count; j++) {
            uint32_t k;
            out.queues[j].channel = (flags & SQ_STREAMED_EXT_CHANNELS)
                ? streamed_u32(&p, extension_end, "queue channel")
                : 0;
            out.queues[j].source =
                streamed_u32(&p, extension_end, "queue source");
            out.queues[j].target =
                streamed_u32(&p, extension_end, "queue target");
            out.queues[j].capacity =
                streamed_u32(&p, extension_end, "queue capacity");
            if (out.queues[j].channel >= SQ_MP_CHANNEL_COUNT ||
                out.queues[j].source >= stream_count ||
                out.queues[j].target >= stream_count ||
                out.queues[j].capacity == 0 ||
                out.queues[j].capacity > 65536)
                die("invalid streamed queue configuration");
            for (k = 0; k < j; k++)
                if (out.queues[j].channel == out.queues[k].channel &&
                    out.queues[j].source == out.queues[k].source &&
                    out.queues[j].target == out.queues[k].target)
                    die("duplicate streamed queue");
        }
        if (out.strict_channels) {
            size_t slotCount = (size_t)SQ_MP_CHANNEL_COUNT *
                               stream_count * stream_count;
            out.channel_allowed = xmalloc(slotCount);
            memset(out.channel_allowed, 0, slotCount);
            for (j = 0; j < out.queue_count; j++) {
                size_t slot = ((size_t)out.queues[j].channel * stream_count +
                               out.queues[j].source) * stream_count +
                              out.queues[j].target;
                out.channel_allowed[slot] = 1;
            }
        }
        if (flags & SQ_STREAMED_EXT_LOCAL_BANKS) {
            out.local_banks = xmalloc(stream_count *
                                      sizeof(*out.local_banks));
            for (j = 0; j < stream_count; j++) {
                out.local_banks[j] =
                    streamed_u32(&p, extension_end, "local bank");
                if (out.local_banks[j] >= out.bank_count ||
                    out.local_banks[j] >= 254)
                    die("invalid streamed local bank");
            }
        }
        if (flags & SQ_STREAMED_EXT_CONTEXT) {
            out.has_context = 1;
            out.context_base =
                streamed_u32(&p, extension_end, "context base");
            if (out.context_base > SQ_OFFSET_MASK || !out.local_banks)
                die("invalid streamed context window");
        }
        if (flags & SQ_STREAMED_EXT_SHARED) {
            out.has_shared = 1;
            out.shared_bank =
                streamed_u32(&p, extension_end, "shared bank");
            if (out.shared_bank >= out.bank_count ||
                out.shared_bank >= SQ_LOCAL_BANK ||
                (out.banks[out.shared_bank].perms & SQ_PERM_READ) == 0 ||
                (out.banks[out.shared_bank].perms & SQ_PERM_WRITE) == 0)
                die("invalid streamed shared bank");
        }
        if (flags & SQ_STREAMED_EXT_SHARED2) {
            uint32_t directoryBank;
            const uint8_t *directoryData;

            if (!out.has_shared)
                die("streamed shared bank 1 requires bank 0");
            out.has_shared2 = 1;
            out.shared_bank2 =
                streamed_u32(&p, extension_end, "second shared bank");
            if (out.shared_bank2 >= out.bank_count ||
                out.shared_bank2 >= SQ_LOCAL_BANK ||
                out.shared_bank2 != out.shared_bank + 2 ||
                (out.banks[out.shared_bank2].perms & SQ_PERM_READ) == 0 ||
                (out.banks[out.shared_bank2].perms & SQ_PERM_WRITE) == 0)
                die("invalid streamed second shared bank");
            directoryBank = out.shared_bank + 1;
            if (directoryBank >= out.bank_count ||
                out.banks[directoryBank].size < SQ_SHARED_DIRECTORY_SIZE)
                die("missing streamed shared directory");
            directoryData = out.banks[directoryBank].data;
            if (sq_read32(directoryData) != SQ_SHARED_DIRECTORY_MAGIC ||
                sq_read32(directoryData +
                          SQ_SHARED_DIRECTORY_COUNT_WORD * 4u) !=
                    SQ_SHARED_BANK_COUNT_MAX ||
                sq_read32(directoryData +
                          SQ_SHARED_DIRECTORY_SIZE0_WORD * 4u) !=
                    out.banks[out.shared_bank].size ||
                sq_read32(directoryData +
                          SQ_SHARED_DIRECTORY_SIZE1_WORD * 4u) !=
                    out.banks[out.shared_bank2].size)
                die("invalid streamed shared directory");
        }
        if (p != extension_end)
            die("trailing bytes in streamed queue extension");
    }
    if (p != end)
        die("trailing bytes in streamed image");

    for (i = 0; i < out.stream_count; i++) {
        uint32_t bank = SQ_BANK(out.stream_pcs[i]);
        uint32_t offset = SQ_OFFSET(out.stream_pcs[i]);
        if (bank >= out.bank_count || (offset & 3u) != 0 ||
            (uint64_t)offset + 12u > out.banks[bank].size)
            die("invalid streamed %" PRIu32 " entry pc=%02" PRIx32
                ":%06" PRIx32, i, bank, offset);
        if ((out.banks[bank].perms & SQ_PERM_EXEC) == 0)
            die("streamed %" PRIu32 " entry pc=%02" PRIx32 ":%06" PRIx32
                " is not executable", i, bank, offset);
    }
    return out;
}

static void trace_json_error(const char *kind, uint32_t stream,
                             uint32_t pc, const char *message);

static void streamed_pc_error(uint32_t stream, uint32_t pc, const char *fmt, ...)
{
    va_list ap;
    char message[1024];

    va_start(ap, fmt);
    vsnprintf(message, sizeof(message), fmt, ap);
    va_end(ap);
    if (streamed_trace_json) {
        trace_json_error("runtime", stream, pc, message);
        exit(1);
    }
    fprintf(stderr, "sqvm: stream %" PRIu32
            " pc=%02" PRIx32 ":%06" PRIx32 ": ",
            stream, SQ_BANK(pc), SQ_OFFSET(pc));
    fputs(message, stderr);
    fputc('\n', stderr);
    exit(1);
}

static void trace_json_begin(const char *type)
{
    fprintf(stderr,
            "{\"seq\":%" PRIu64 ",\"type\":\"%s\"",
            ++streamed_trace_seq, type);
}

static void trace_json_end(void)
{
    fputs("}\n", stderr);
}

static void trace_json_pc(uint32_t pc)
{
    fprintf(stderr, "\"pc\":\"%02" PRIx32 ":%06" PRIx32 "\"",
            SQ_BANK(pc), SQ_OFFSET(pc));
}

static void trace_json_string(const char *value)
{
    const unsigned char *p = (const unsigned char *)value;

    fputc('"', stderr);
    while (*p) {
        if (*p == '"' || *p == '\\') {
            fputc('\\', stderr);
            fputc(*p, stderr);
        } else if (*p < 0x20) {
            fprintf(stderr, "\\u%04x", *p);
        } else {
            fputc(*p, stderr);
        }
        p++;
    }
    fputc('"', stderr);
}

static void trace_json_meta(const struct streamed_image *img)
{
    uint32_t i;

    fprintf(stderr,
            "{\"format\":\"oisc-stream-trace-v1\",\"type\":\"meta\""
            ",\"model\":3,\"streams\":%" PRIu32
            ",\"strict_channels\":%s,\"links\":[",
            img->stream_count, img->strict_channels ? "true" : "false");
    for (i = 0; i < img->queue_count; i++) {
        if (i)
            fputc(',', stderr);
        fprintf(stderr,
                "{\"source\":%" PRIu32 ",\"target\":%" PRIu32
                ",\"channel\":%" PRIu32 ",\"capacity\":%" PRIu32 "}",
                img->queues[i].source, img->queues[i].target,
                img->queues[i].channel, img->queues[i].capacity);
    }
    fputs("]}\n", stderr);
}

static void trace_json_step(uint32_t stream, uint32_t pc, uint32_t a,
                            uint32_t b, uint32_t c, uint64_t retired)
{
    trace_json_begin("step");
    fprintf(stderr, ",\"stream\":%" PRIu32 ",\"retired\":%" PRIu64 ",",
            stream, retired);
    trace_json_pc(pc);
    fprintf(stderr, ",\"a\":%" PRIu32 ",\"b\":%" PRIu32
            ",\"c\":%" PRIu32, a, b, c);
    trace_json_end();
}

static void trace_json_queue_event(const char *type, const char *direction,
                                   uint32_t stream, uint32_t peer,
                                   uint32_t channel, uint32_t value,
                                   const struct streamed_queue *queue,
                                   uint32_t pc, uint64_t retired)
{
    trace_json_begin(type);
    fprintf(stderr,
            ",\"direction\":\"%s\",\"stream\":%" PRIu32
            ",\"peer\":%" PRIu32 ",\"channel\":%" PRIu32
            ",\"value\":%" PRIu32 ",\"queue_depth\":%" PRIu32
            ",\"capacity\":%" PRIu32 ",\"retired\":%" PRIu64 ",",
            direction, stream, peer, channel, value, queue->count,
            queue->capacity, retired);
    trace_json_pc(pc);
    trace_json_end();
}

static void trace_json_simple_event(const char *type, uint32_t stream,
                                    uint32_t pc, uint64_t retired)
{
    trace_json_begin(type);
    fprintf(stderr, ",\"stream\":%" PRIu32 ",\"retired\":%" PRIu64 ",",
            stream, retired);
    trace_json_pc(pc);
    trace_json_end();
}

static void trace_json_exit(uint32_t stream, int code, uint64_t retired)
{
    trace_json_begin("exit");
    fprintf(stderr,
            ",\"stream\":%" PRIu32 ",\"code\":%d,\"retired\":%" PRIu64,
            stream, code, retired);
    trace_json_end();
}

static void trace_json_error(const char *kind, uint32_t stream,
                             uint32_t pc, const char *message)
{
    trace_json_begin("error");
    fputs(",\"kind\":", stderr);
    trace_json_string(kind);
    fprintf(stderr, ",\"stream\":%" PRIu32 ",", stream);
    trace_json_pc(pc);
    fputs(",\"message\":", stderr);
    trace_json_string(message);
    trace_json_end();
}

static void streamed_strict_channel_error(uint32_t stream, uint32_t peer,
                                          uint32_t channel, uint32_t pc,
                                          const char *direction)
{
    if (streamed_trace_json) {
        char message[160];
        snprintf(message, sizeof(message),
                 "strict channels: undeclared %s stream=%" PRIu32
                 " peer=%" PRIu32 " channel=%" PRIu32,
                 direction, stream, peer, channel);
        trace_json_error("undeclared-channel", stream, pc, message);
        exit(1);
    }
    fprintf(stderr,
            "sqvm: strict channels: undeclared %s stream=%" PRIu32
            " peer=%" PRIu32 " channel=%" PRIu32
            " pc=%02" PRIx32 ":%06" PRIx32 "\n",
            direction, stream, peer, channel, SQ_BANK(pc), SQ_OFFSET(pc));
    exit(1);
}

static void streamed_deadlock(const struct mp_core *streams,
                              uint32_t stream_count)
{
    uint32_t i;

    if (!streamed_trace_json)
        fputs("sqvm: streamed scheduler deadlock:"
              " all remaining streams are waiting\n", stderr);
    for (i = 0; i < stream_count; i++) {
        const char *direction;
        if (streams[i].state == MP_WAITING_SEND)
            direction = "send";
        else if (streams[i].state == MP_WAITING_RECV)
            direction = "recv";
        else
            continue;
        if (streamed_trace_json) {
            trace_json_begin("deadlock-wait");
            fprintf(stderr,
                    ",\"direction\":\"%s\",\"stream\":%" PRIu32
                    ",\"peer\":%" PRIu32 ",\"channel\":%" PRIu32 ",",
                    direction, i, streams[i].peer, streams[i].channel);
            trace_json_pc(streams[i].pc);
            trace_json_end();
        }
        if (!streamed_trace_json)
            fprintf(stderr,
                    "  wait stream=%" PRIu32
                    " direction=%s peer=%" PRIu32
                    " channel=%" PRIu32
                    " pc=%02" PRIx32 ":%06" PRIx32 "\n",
                    i, direction, streams[i].peer, streams[i].channel,
                    SQ_BANK(streams[i].pc), SQ_OFFSET(streams[i].pc));
    }
    if (streamed_trace_json) {
        trace_json_begin("deadlock");
        trace_json_end();
    }
    exit(1);
}

static void streamed_step(struct mp_core *core, uint32_t stream, uint32_t pc,
                          uint64_t *steps)
{
    core->steps++;
    *steps = *steps + 1;
    profile.lane_ops++;
    if (*steps > instruction_limit)
        streamed_pc_error(stream, pc, "instruction limit reached");
}

static void streamed_queue_init(struct streamed_queue *queue, uint32_t capacity)
{
    memset(queue, 0, sizeof(*queue));
    queue->capacity = capacity;
    queue->values = xmalloc((size_t)capacity * sizeof(*queue->values));
}

static size_t streamed_queue_slot(uint32_t stream_count, uint32_t channel,
                                  uint32_t source, uint32_t target)
{
    return ((size_t)channel * stream_count + source) * stream_count + target;
}

static int streamed_queue_declared(const struct streamed_image *image,
                                   uint32_t channel, uint32_t source,
                                   uint32_t target)
{
    return image->channel_allowed != NULL &&
           image->channel_allowed[
               streamed_queue_slot(image->stream_count, channel,
                                   source, target)] != 0;
}

static void streamed_queue_destroy(struct streamed_queue *queue)
{
    free(queue->values);
    memset(queue, 0, sizeof(*queue));
}

static int streamed_queue_full(const struct streamed_queue *queue)
{
    return queue->count == queue->capacity;
}

static int streamed_queue_empty(const struct streamed_queue *queue)
{
    return queue->count == 0;
}

static uint32_t streamed_resolve_data_addr(const struct streamed_image *img,
                                           uint32_t stream, uint32_t addr,
                                           uint32_t pc)
{
    if (SQ_BANK(addr) == SQ_LOCAL_BANK) {
        if (!img->local_banks)
            streamed_pc_error(stream, pc,
                              "local address without stream mapping");
        addr = SQ_ADDR(img->local_banks[stream], SQ_OFFSET(addr));
    } else if (img->has_context && SQ_BANK(addr) == 0 &&
               SQ_OFFSET(addr) >= img->context_base) {
        if (!img->local_banks)
            streamed_pc_error(stream, pc,
                              "context address without stream mapping");
        addr = SQ_ADDR(img->local_banks[stream], SQ_OFFSET(addr));
    }
    return addr;
}

static uint32_t streamed_resolve_pc_bank(const struct streamed_image *img,
                                         uint32_t stream, uint32_t pc)
{
    uint32_t bank = SQ_BANK(pc);

    if (img->has_context && bank == 0 &&
        SQ_OFFSET(pc) >= img->context_base && img->local_banks)
        bank = img->local_banks[stream];
    return bank;
}

static void streamed_queue_push(struct streamed_queue *queue, uint32_t value)
{
    queue->values[queue->tail] = value;
    queue->tail = (queue->tail + 1) % queue->capacity;
    queue->count++;
    if (queue->count > queue->high_water)
        queue->high_water = queue->count;
}

static uint32_t streamed_queue_pop(struct streamed_queue *queue)
{
    uint32_t value = queue->values[queue->head];
    queue->head = (queue->head + 1) % queue->capacity;
    queue->count--;
    return value;
}

static void streamed_require_resolved(const struct streamed_image *img,
                                      uint32_t addr, uint32_t permission,
                                      uint32_t stream, uint32_t pc,
                                      const char *operation)
{
    uint32_t bank;
    uint32_t offset;

    bank = SQ_BANK(addr);
    offset = SQ_OFFSET(addr);
    if (bank >= img->bank_count || (uint64_t)offset + 4u >
                                   img->banks[bank].size)
        streamed_pc_error(stream, pc, "%s address out of range: %08" PRIx32,
                          operation, addr);
    if ((img->banks[bank].perms & permission) != permission)
        streamed_pc_error(stream, pc, "%s denied for bank %" PRIu32
                          " permissions=%" PRIx32,
                          operation, bank, img->banks[bank].perms);
}

static void streamed_require(const struct streamed_image *img, uint32_t addr,
                             uint32_t permission, uint32_t stream, uint32_t pc,
                             const char *operation)
{
    addr = streamed_resolve_data_addr(img, stream, addr, pc);
    streamed_require_resolved(img, addr, permission, stream, pc, operation);
}

static uint32_t streamed_read32(const struct streamed_image *img,
                                uint32_t addr, uint32_t permission,
                                uint32_t stream, uint32_t pc,
                                const char *operation)
{
    uint32_t bank;
    uint32_t offset;

    addr = streamed_resolve_data_addr(img, stream, addr, pc);
    bank = SQ_BANK(addr);
    offset = SQ_OFFSET(addr);
    streamed_require_resolved(img, addr, permission, stream, pc, operation);
    return sq_read32(img->banks[bank].data + offset);
}

static void streamed_write32(const struct streamed_image *img, uint32_t addr,
                             uint32_t value, uint32_t permission,
                             uint32_t stream, uint32_t pc,
                             const char *operation)
{
    uint32_t bank;
    uint32_t offset;

    addr = streamed_resolve_data_addr(img, stream, addr, pc);
    bank = SQ_BANK(addr);
    offset = SQ_OFFSET(addr);
    streamed_require_resolved(img, addr, permission, stream, pc, operation);
    sq_write32(img->banks[bank].data + offset, value);
    if (streamed_trace_writes)
        fprintf(stderr,
                "write stream=%" PRIu32 " pc=%02" PRIx32 ":%06" PRIx32
                " addr=%02" PRIx32 ":%06" PRIx32
                " value=%08" PRIx32 " op=%s\n",
                stream, SQ_BANK(pc), SQ_OFFSET(pc), bank, offset, value,
                operation);
}

static void streamed_require_next(const struct streamed_image *img,
                                  uint32_t bank, uint32_t offset,
                                  uint32_t stream, uint32_t pc)
{
    if ((uint64_t)offset + 24u > img->banks[bank].size)
        streamed_pc_error(stream, pc,
                          "sequential instruction fetch out of range");
}

static void mp_require_data(uint32_t data_count, const uint32_t *data_sizes,
                            const uint32_t *data_perms, uint32_t addr,
                            uint32_t permission, uint32_t core, uint32_t pc,
                            const char *operation)
{
    uint32_t bank = SQ_BANK(addr);
    uint32_t offset = SQ_OFFSET(addr);

    if (bank >= data_count || offset >= data_sizes[bank])
        die("core %" PRIu32 " pc=%08" PRIx32
            ": %s data address out of range %08" PRIx32,
            core, pc, operation, addr);
    if ((data_perms[bank] & permission) != permission)
        die("core %" PRIu32 " pc=%08" PRIx32
            ": %s denied for data bank %" PRIu32,
            core, pc, operation, bank);
}

static int run_banked_image(const struct image *img, int trace)
{
    const uint8_t *p = img->data;
    const uint8_t *end = img->data + img->header.image_size;
    uint32_t code_count, data_count;
    uint32_t *code_sizes = NULL, *data_sizes = NULL;
    uint32_t **code = NULL, **data = NULL;
    uint32_t *code_perms = NULL, *data_perms = NULL;
    struct mp_core *cores = NULL;
    uint8_t *mailbox_full = NULL;
    uint32_t *mailbox_value = NULL;
    uint32_t core_count = 0;
    uint32_t pc = img->header.entry;
    uint64_t steps = 0;
    int rc = 0;
    uint32_t i, j;

    code_count = banked_u32(&p, end);
    data_count = banked_u32(&p, end);
    if (code_count == 0 || code_count > 256 || data_count > 256)
        die("unsupported bank counts");
    code_sizes = xmalloc(code_count * sizeof(*code_sizes));
    data_sizes = xmalloc((data_count ? data_count : 1) * sizeof(*data_sizes));
    code = xmalloc(code_count * sizeof(*code));
    data = xmalloc((data_count ? data_count : 1) * sizeof(*data));
    for (i = 0; i < code_count; i++)
        code_sizes[i] = banked_u32(&p, end);
    for (i = 0; i < data_count; i++)
        data_sizes[i] = banked_u32(&p, end);
    for (i = 0; i < code_count; i++) {
        uint64_t bytes = banked_bytes(code_sizes[i]);
        if ((uint64_t)(end - p) < bytes)
            die("truncated code bank");
        if (bytes > SIZE_MAX)
            die("bank too large");
        code[i] = xmalloc(bytes ? (size_t)bytes : 4);
        for (j = 0; j < code_sizes[i]; j++)
            code[i][j] = sq_read32(p + (size_t)j * 4);
        p += (size_t)bytes;
    }
    for (i = 0; i < data_count; i++) {
        uint64_t bytes = banked_bytes(data_sizes[i]);
        if ((uint64_t)(end - p) < bytes)
            die("truncated data bank");
        if (bytes > SIZE_MAX)
            die("bank too large");
        data[i] = xmalloc(bytes ? (size_t)bytes : 4);
        for (j = 0; j < data_sizes[i]; j++)
            data[i][j] = sq_read32(p + (size_t)j * 4);
        p += (size_t)bytes;
    }
    if (img->header.model == SQ_MODEL_BANKED_MP) {
        uint32_t extension_size;
        uint32_t extension_flags;
        const uint8_t *extension_end;
        int k;

        if (img->header.entry != 0 || img->header.flags != 0 ||
            img->header.reserved[0] != 0 || img->header.reserved[1] != 0)
            die("invalid banked-mp header fields");
        if (code_count > 255 || data_count > 255)
            die("banked-mp reserves bank 255");
        extension_size = banked_u32(&p, end);
        if ((size_t)(end - p) < extension_size)
            die("truncated banked-mp trailer");
        extension_end = p + extension_size;
        extension_flags = banked_u32(&p, extension_end);
        if (extension_flags != 0)
            die("unsupported banked-mp extension flags");
        core_count = banked_u32(&p, extension_end);
        if (core_count == 0 || core_count > 64)
            die("unsupported core count");
        cores = xmalloc(core_count * sizeof(*cores));
        for (i = 0; i < core_count; i++) {
            cores[i].pc = banked_u32(&p, extension_end);
            cores[i].data_addr = 0;
            cores[i].value = 0;
            cores[i].peer = 0;
            cores[i].steps = 0;
            cores[i].state = MP_RUNNABLE;
        }
        code_perms = xmalloc(code_count * sizeof(*code_perms));
        data_perms = xmalloc((data_count ? data_count : 1) *
                             sizeof(*data_perms));
        for (i = 0; i < code_count; i++) {
            code_perms[i] = banked_u32(&p, extension_end);
            if ((code_perms[i] & ~SQ_PERM_EXEC) != 0 ||
                (code_perms[i] & SQ_PERM_EXEC) == 0)
                die("invalid code permissions");
        }
        for (i = 0; i < data_count; i++) {
            data_perms[i] = banked_u32(&p, extension_end);
            if ((data_perms[i] & ~(SQ_PERM_READ | SQ_PERM_WRITE)) != 0 ||
                data_perms[i] == 0)
                die("invalid data permissions");
        }
        if (p != extension_end || p != end)
            die("trailing bytes in banked-mp image");
        for (k = 0; k < (int)core_count; k++) {
            uint32_t cb = SQ_BANK(cores[k].pc);
            uint32_t co = SQ_OFFSET(cores[k].pc);
            if (cb >= code_count || (co % 3) != 0 ||
                co + 3 > code_sizes[cb] ||
                (code_perms[cb] & SQ_PERM_EXEC) == 0)
                die("invalid core %d entry pc %08" PRIx32,
                    k, cores[k].pc);
        }
        mailbox_full = xmalloc((size_t)core_count * core_count);
        mailbox_value = xmalloc((size_t)core_count * core_count *
                                sizeof(*mailbox_value));
        memset(mailbox_full, 0, (size_t)core_count * core_count);
        memset(mailbox_value, 0, (size_t)core_count * core_count *
                                 sizeof(*mailbox_value));
    } else if (p != end) {
        die("trailing bytes in banked image");
    }

    if (img->header.model == SQ_MODEL_BANKED_MP) {
        uint32_t alive = core_count;

        while (alive > 0) {
            int progress = 0;

            for (i = 0; i < core_count; i++) {
                struct mp_core *core = &cores[i];
                uint32_t cb;
                uint32_t co;
                uint32_t a;
                uint32_t b;
                uint32_t c;
                uint32_t ab;
                uint32_t ao;
                uint32_t bb;
                uint32_t bo;
                uint32_t va;
                uint32_t vb;
                uint32_t result;
                uint32_t next_pc;

                if (core->state == MP_HALTED)
                    continue;
                if (core->state == MP_WAITING_SEND) {
                    size_t slot = (size_t)i * core_count + core->peer;
                    if (!mailbox_full[slot]) {
                        mailbox_full[slot] = 1;
                        mailbox_value[slot] = core->value;
                        core->pc = core->data_addr;
                        core->state = MP_RUNNABLE;
                        progress = 1;
                        steps++;
                        if (steps > instruction_limit)
                            die("instruction limit reached");
                    }
                    continue;
                }
                if (core->state == MP_WAITING_RECV) {
                    size_t slot = (size_t)core->peer * core_count + i;
                    if (mailbox_full[slot]) {
                        uint32_t value = mailbox_value[slot];
                        mailbox_full[slot] = 0;
                        bb = SQ_BANK(core->data_addr);
                        bo = SQ_OFFSET(core->data_addr);
                        if (bb >= data_count || bo >= data_sizes[bb])
                            die("waiting core %" PRIu32
                                " receive destination out of range", i);
                        data[bb][bo] = value;
                        core->pc = core->value;
                        core->state = MP_RUNNABLE;
                        progress = 1;
                        steps++;
                        if (steps > instruction_limit)
                            die("instruction limit reached");
                    }
                    continue;
                }

                cb = SQ_BANK(core->pc);
                co = SQ_OFFSET(core->pc);
                if (cb >= code_count || (co % 3) != 0 ||
                    co + 3 > code_sizes[cb])
                    die("core %" PRIu32 " pc out of range: %08" PRIx32,
                        i, core->pc);
                if ((code_perms[cb] & SQ_PERM_EXEC) == 0)
                    die("core %" PRIu32 " pc=%08" PRIx32
                        ": instruction fetch not executable",
                        i, core->pc);
                a = code[cb][co];
                b = code[cb][co + 1];
                c = code[cb][co + 2];
                if (trace)
                    fprintf(stderr, "%10" PRIu64
                            " core=%" PRIu32
                            " pc=%02" PRIx32 ":%06" PRIx32
                            " a=%08" PRIx32 " b=%08" PRIx32
                            " c=%08" PRIx32 "\n",
                            steps, i, cb, co, a, b, c);
                next_pc = SQ_ADDR(cb, co + 3);

                if (SQ_IS_MP_CHANNEL(a)) {
                    uint32_t source = SQ_MP_CHANNEL_CORE(a);
                    size_t slot;
                    if (source >= core_count)
                        die("core %" PRIu32 " pc=%08" PRIx32
                            ": receive source core %" PRIu32
                            " out of range", i, core->pc, source);
                    mp_require_data(data_count, data_sizes, data_perms, b,
                                    SQ_PERM_WRITE, i, core->pc, "receive");
                    slot = (size_t)source * core_count + i;
                    if (mailbox_full[slot]) {
                        uint32_t value = mailbox_value[slot];
                        mailbox_full[slot] = 0;
                        bb = SQ_BANK(b);
                        bo = SQ_OFFSET(b);
                        data[bb][bo] = value;
                        core->pc = next_pc;
                        steps++;
                        if (steps > instruction_limit)
                            die("instruction limit reached");
                    } else {
                        core->state = MP_WAITING_RECV;
                        core->peer = source;
                        core->data_addr = b;
                        core->value = next_pc;
                    }
                    progress = 1;
                    continue;
                }

                if (SQ_IS_MP_CHANNEL(b)) {
                    uint32_t target = SQ_MP_CHANNEL_CORE(b);
                    size_t slot;
                    if (target >= core_count)
                        die("core %" PRIu32 " pc=%08" PRIx32
                            ": send target core %" PRIu32
                            " out of range", i, core->pc, target);
                    mp_require_data(data_count, data_sizes, data_perms, a,
                                    SQ_PERM_READ, i, core->pc, "send");
                    slot = (size_t)i * core_count + target;
                    ab = SQ_BANK(a);
                    ao = SQ_OFFSET(a);
                    va = data[ab][ao];
                    if (!mailbox_full[slot]) {
                        mailbox_full[slot] = 1;
                        mailbox_value[slot] = va;
                        core->pc = next_pc;
                        steps++;
                        if (steps > instruction_limit)
                            die("instruction limit reached");
                    } else {
                        core->state = MP_WAITING_SEND;
                        core->peer = target;
                        core->data_addr = next_pc;
                        core->value = va;
                    }
                    progress = 1;
                    continue;
                }

                if (a == SQ_IO_INPUT) {
                    int ch = getchar();
                    if (ch == EOF)
                        ch = 0;
                    mp_require_data(data_count, data_sizes, data_perms, b,
                                    SQ_PERM_WRITE, i, core->pc, "input");
                    bb = SQ_BANK(b);
                    bo = SQ_OFFSET(b);
                    data[bb][bo] = (uint32_t)ch;
                    core->pc = next_pc;
                } else if (b == SQ_IO_OUTPUT) {
                    mp_require_data(data_count, data_sizes, data_perms, a,
                                    SQ_PERM_READ, i, core->pc, "output");
                    ab = SQ_BANK(a);
                    ao = SQ_OFFSET(a);
                    fputc((int)(data[ab][ao] & 0xff), stdout);
                    core->pc = next_pc;
                } else if (b == SQ_IO_EXIT) {
                    mp_require_data(data_count, data_sizes, data_perms, a,
                                    SQ_PERM_READ, i, core->pc, "exit");
                    ab = SQ_BANK(a);
                    ao = SQ_OFFSET(a);
                    rc = (int)(data[ab][ao] & 0xff);
                    steps++;
                    if (steps > instruction_limit)
                        die("instruction limit reached");
                    goto done;
                } else {
                    mp_require_data(data_count, data_sizes, data_perms, a,
                                    SQ_PERM_READ, i, core->pc, "read");
                    mp_require_data(data_count, data_sizes, data_perms, b,
                                    SQ_PERM_READ | SQ_PERM_WRITE,
                                    i, core->pc, "write");
                    ab = SQ_BANK(a);
                    ao = SQ_OFFSET(a);
                    bb = SQ_BANK(b);
                    bo = SQ_OFFSET(b);
                    va = data[ab][ao];
                    vb = data[bb][bo];
                    result = vb - va;
                    data[bb][bo] = result;
                    if ((int32_t)result <= 0) {
                        if (c == SQ_IO_INPUT) {
                            core->state = MP_HALTED;
                            alive = alive - 1;
                        } else {
                            core->pc = c;
                        }
                    } else {
                        core->pc = next_pc;
                    }
                }
                progress = 1;
                steps++;
                if (steps > instruction_limit)
                    die("instruction limit reached");
            }
            if (!progress)
                die("scheduler deadlock: all remaining cores are waiting");
        }
        rc = 0;
        goto done;
    }

    while (pc != SQ_IO_INPUT) {
        uint32_t cb = SQ_BANK(pc);
        uint32_t co = SQ_OFFSET(pc);
        uint32_t a, b, c, va, vb, result;

        if (cb >= code_count || co + 3 > code_sizes[cb])
            die("banked pc out of range: %08" PRIx32, pc);
        a = code[cb][co];
        b = code[cb][co + 1];
        c = code[cb][co + 2];
        if (trace)
            fprintf(stderr, "%10" PRIu64 " pc=%02" PRIx32 ":%06" PRIx32
                    " a=%08" PRIx32 " b=%08" PRIx32
                    " c=%08" PRIx32 "\n", steps, cb, co, a, b, c);

        if (a == SQ_IO_INPUT) {
            uint32_t db = SQ_BANK(b), bo = SQ_OFFSET(b);
            int ch = getchar();
            if (ch == EOF)
                ch = 0;
            if (db >= data_count || bo >= data_sizes[db])
                die("input destination out of range");
            data[db][bo] = (uint32_t)ch;
            pc = SQ_ADDR(cb, co + 3);
        } else if (b == SQ_IO_OUTPUT) {
            uint32_t db = SQ_BANK(a), ao = SQ_OFFSET(a);
            if (db >= data_count || ao >= data_sizes[db])
                die("output source out of range");
            fputc((int)(data[db][ao] & 0xff), stdout);
            pc = SQ_ADDR(cb, co + 3);
        } else if (b == SQ_IO_EXIT) {
            uint32_t db = SQ_BANK(a), ao = SQ_OFFSET(a);
            if (db >= data_count || ao >= data_sizes[db])
                die("exit source out of range");
            rc = (int)(data[db][ao] & 0xff);
            steps++;
            if (steps > instruction_limit)
                die("instruction limit reached");
            goto done;
        } else {
            uint32_t ab = SQ_BANK(a), ao = SQ_OFFSET(a);
            uint32_t bb = SQ_BANK(b), bo = SQ_OFFSET(b);
            if (ab >= data_count || ao >= data_sizes[ab] ||
                bb >= data_count || bo >= data_sizes[bb])
                die("data operand out of range");
            va = data[ab][ao];
            vb = data[bb][bo];
            result = vb - va;
            data[bb][bo] = result;
            if ((int32_t)result <= 0)
                pc = c;
            else
                pc = SQ_ADDR(cb, co + 3);
        }
        steps++;
        if (steps > instruction_limit)
            die("instruction limit reached");
    }

done:
    if (show_stats)
        fprintf(stderr, "steps=%" PRIu64 "\n", steps);
    for (i = 0; i < code_count; i++)
        free(code[i]);
    for (i = 0; i < data_count; i++)
        free(data[i]);
    free(code);
    free(data);
    free(code_perms);
    free(data_perms);
    free(cores);
    free(mailbox_full);
    free(mailbox_value);
    free(code_sizes);
    free(data_sizes);
    return rc;
}

static struct simd_image load_simd_image(const struct image *img)
{
    const uint8_t *p = img->data;
    const uint8_t *end = img->data + img->header.image_size;
    struct simd_image out;
    uint64_t expected;

    memset(&out, 0, sizeof(out));
    if (img->header.memory_size != 0 ||
        img->header.flags != 0 ||
        img->header.reserved[0] != 0 ||
        img->header.reserved[1] != 0)
        die("invalid simd image header fields");
    out.lane_count = streamed_u32(&p, end, "simd lane count");
    out.code_size = streamed_u32(&p, end, "simd code size");
    out.data_size = streamed_u32(&p, end, "simd data size");
    out.entry = img->header.entry;
    if (out.lane_count == 0 || out.lane_count > SQ_SIMD_LANE_MAX)
        die("unsupported simd lane count %" PRIu32, out.lane_count);
    if (out.code_size == 0 || out.code_size > SQ_BANK_SIZE ||
        (out.code_size & 3u) != 0)
        die("invalid simd code size");
    if (out.data_size == 0 || out.data_size > SQ_BANK_SIZE ||
        (out.data_size & 3u) != 0)
        die("invalid simd data size");
    if ((out.entry & 3u) != 0 ||
        (uint64_t)out.entry + 12u > out.code_size)
        die("invalid simd entry pc");

    expected = 12u +
               streamed_padded_size(out.code_size) +
               (uint64_t)out.lane_count *
                   streamed_padded_size(out.data_size);
    if (expected != img->header.image_size)
        die("simd image size mismatch");
    out.code = p;
    p += streamed_padded_size(out.code_size);
    out.data = p;
    out.data_stride = streamed_padded_size(out.data_size);
    return out;
}

static void simd_pc_error(uint32_t pc, const char *fmt, ...)
{
    va_list ap;
    fprintf(stderr, "sqvm: simd pc=%08" PRIx32 ": ", pc);
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    exit(1);
}

static int run_simd_image(const struct image *img, int trace)
{
    struct simd_image simd = load_simd_image(img);
    uint32_t pc = simd.entry;
    uint64_t steps = 0;
    uint64_t active_lane_ops = 0;
    uint8_t *masks = xmalloc(simd.lane_count);
    int rc = 0;

    memset(masks, 1, simd.lane_count);
    while (pc != SQ_IO_INPUT) {
        uint32_t a, b, c;
        uint32_t next_pc;
        uint32_t lane;
        int all_le = 1;
        int all_gt = 1;

        if ((uint64_t)pc + 12u > simd.code_size)
            simd_pc_error(pc, "instruction fetch out of range");
        a = sq_read32(simd.code + pc);
        b = sq_read32(simd.code + pc + 4);
        c = sq_read32(simd.code + pc + 8);
        next_pc = pc + 12;
        if (trace)
            fprintf(stderr, "%10" PRIu64 " simd pc=%08" PRIx32
                    " a=%08" PRIx32 " b=%08" PRIx32
                    " c=%08" PRIx32 "\n", steps, pc, a, b, c);

        if (b == SQ_SIMD_TERNARY_POS ||
            b == SQ_SIMD_TERNARY_NEG) {
            uint32_t wanted =
                b == SQ_SIMD_TERNARY_POS ? 1u : 2u;
            if (c >= 32u)
                simd_pc_error(pc, "ternary decode shift out of range");
            if ((uint64_t)a + 4u > simd.data_size)
                simd_pc_error(pc, "ternary packed source out of range");
            for (lane = 0; lane < simd.lane_count; lane++) {
                const uint8_t *data = simd.data +
                                      (size_t)lane * simd.data_stride;
                uint32_t code = (sq_read32(data + a) >> c) & 3u;
                masks[lane] = code == wanted;
            }
            profile.word_reads += simd.lane_count;
            profile.control_ops++;
            pc += 12;
            steps++;
            if (steps > instruction_limit)
                simd_pc_error(pc, "instruction limit reached");
            continue;
        } else if (b == SQ_SIMD_MASK_SET) {
            if ((uint64_t)a + 4u > simd.data_size)
                simd_pc_error(pc, "mask source out of range");
            for (lane = 0; lane < simd.lane_count; lane++) {
                const uint8_t *data = simd.data +
                                      (size_t)lane * simd.data_stride;
                masks[lane] = sq_read32(data + a) != 0;
            }
            profile.word_reads += simd.lane_count;
            profile.control_ops++;
            pc += 12;
            steps++;
            if (steps > instruction_limit)
                simd_pc_error(pc, "instruction limit reached");
            continue;
        } else if (a == SQ_SIMD_MASK_GET) {
            if ((uint64_t)b + 4u > simd.data_size)
                simd_pc_error(pc, "mask destination out of range");
            for (lane = 0; lane < simd.lane_count; lane++) {
                uint8_t *data = (uint8_t *)simd.data +
                                (size_t)lane * simd.data_stride;
                sq_write32(data + b, masks[lane]);
            }
            profile.word_writes += simd.lane_count;
            profile.control_ops++;
            pc += 12;
            steps++;
            if (steps > instruction_limit)
                simd_pc_error(pc, "instruction limit reached");
            continue;
        } else if (b == SQ_SIMD_OUTPUT_WORD) {
            if ((uint64_t)a + 4u > simd.data_size)
                simd_pc_error(pc, "word output source out of range");
            for (lane = 0; lane < simd.lane_count; lane++) {
                const uint8_t *data = simd.data +
                                      (size_t)lane * simd.data_stride;
                if (lane)
                    fputc(' ', stdout);
                fprintf(stdout, "%" PRIi32,
                        (int32_t)sq_read32(data + a));
            }
            fputc('\n', stdout);
            profile.word_reads += simd.lane_count;
            profile.control_ops++;
            profile.output_ops++;
            pc += 12;
            steps++;
            if (steps > instruction_limit)
                simd_pc_error(pc, "instruction limit reached");
            continue;
        } else if (b == SQ_IO_EXIT) {
            const uint8_t *lane0 = simd.data;
            if ((uint64_t)a + 4u > simd.data_size)
                simd_pc_error(pc, "exit source out of range");
            rc = (int)(sq_read32(lane0 + a) & 0xff);
            profile.word_reads++;
            profile.control_ops++;
            steps++;
            if (steps > instruction_limit)
                simd_pc_error(pc, "instruction limit reached");
            break;
        }
        if (a == SQ_IO_INPUT) {
            int ch = getchar();
            if (ch == EOF)
                ch = 0;
            for (lane = 0; lane < simd.lane_count; lane++) {
                uint8_t *data = (uint8_t *)simd.data +
                                (size_t)lane * simd.data_stride;
                if ((uint64_t)b + 4u > simd.data_size)
                    simd_pc_error(pc, "input destination out of range");
                sq_write32(data + b, (uint32_t)ch);
            }
            profile.word_writes += simd.lane_count;
            profile.control_ops++;
            profile.input_ops++;
            pc += 12;
        } else if (b == SQ_IO_OUTPUT) {
            if ((uint64_t)a + 4u > simd.data_size)
                simd_pc_error(pc, "output source out of range");
            for (lane = 0; lane < simd.lane_count; lane++) {
                const uint8_t *data = simd.data +
                                      (size_t)lane * simd.data_stride;
                fputc((int)(sq_read32(data + a) & 0xff), stdout);
            }
            profile.word_reads += simd.lane_count;
            profile.control_ops++;
            profile.output_ops++;
            pc += 12;
        } else if (SQ_BANK(a) == 0xff || SQ_BANK(b) == 0xff) {
            simd_pc_error(pc, "invalid simd control address"
                          " a=%08" PRIx32 " b=%08" PRIx32, a, b);
        } else {
            profile.data_ops++;
            profile.lane_slots += simd.lane_count;
            for (lane = 0; lane < simd.lane_count; lane++) {
                uint8_t *data = (uint8_t *)simd.data +
                                (size_t)lane * simd.data_stride;
                uint32_t va;
                uint32_t vb;
                uint32_t result;

                if (!masks[lane])
                    continue;
                active_lane_ops++;
                if ((uint64_t)a + 4u > simd.data_size ||
                    (uint64_t)b + 4u > simd.data_size)
                    simd_pc_error(pc, "lane %" PRIu32
                                  " data access out of range", lane);
                va = sq_read32(data + a);
                vb = sq_read32(data + b);
                result = vb - va;
                sq_write32(data + b, result);
                profile.word_reads += 2;
                profile.word_writes++;
                profile.lane_ops++;
                profile.data_lane_ops++;
                if ((int32_t)result > 0)
                    all_le = 0;
                else
                    all_gt = 0;
            }
            {
                int any_active = 0;
                for (lane = 0; lane < simd.lane_count; lane++)
                    if (masks[lane]) {
                        any_active = 1;
                        break;
                    }
                if (!any_active) {
                    profile.masked_noops++;
                    pc = next_pc;
                } else if (all_le) {
                    profile.branch_taken++;
                    if (c != next_pc && c != SQ_IO_INPUT)
                        profile.pc_redirects++;
                    pc = c;
                } else if (all_gt || c == next_pc) {
                    if (all_gt)
                        profile.branch_not_taken++;
                    else {
                        profile.branch_taken++;
                        profile.branch_not_taken++;
                    }
                    pc = next_pc;
                } else {
                    simd_pc_error(pc, "divergent branch across %" PRIu32
                                  " lanes", simd.lane_count);
                }
            }
        }
        steps++;
        if (steps > instruction_limit)
            simd_pc_error(pc, "instruction limit reached");
    }

    if (show_stats) {
        fprintf(stderr, "steps=%" PRIu64 "\n", steps);
        fprintf(stderr, "lanes=%" PRIu32 "\n", simd.lane_count);
        fprintf(stderr, "simd-step-lanes=%" PRIu64 "\n",
                steps * (uint64_t)simd.lane_count);
        fprintf(stderr, "simd-active-lane-ops=%" PRIu64 "\n",
                active_lane_ops);
    }
    print_profile_json(
        SQ_MODEL_SIMD, simd.lane_count, steps, simd.code_size,
        (uint64_t)simd.code_size +
            (uint64_t)simd.lane_count * simd.data_size,
        steps);
    free(masks);
    return rc;
}

static int run_streamed_image(const struct image *img, int trace,
                              int argc, char **argv)
{
    struct streamed_image streamed = load_streamed_image(img);
    uint32_t stream_count = streamed.stream_count;
    struct mp_core *streams = xmalloc(stream_count * sizeof(*streams));
    size_t queue_count = (size_t)stream_count * stream_count *
                         SQ_MP_CHANNEL_COUNT;
    struct streamed_queue *queues = xmalloc(queue_count * sizeof(*queues));
    uint32_t alive = stream_count;
    uint64_t steps = 0;
    int rc = 0;
    uint32_t i;

    for (i = 0; i < queue_count; i++)
        streamed_queue_init(&queues[i], 1);
    for (i = 0; i < streamed.queue_count; i++) {
        size_t slot = streamed_queue_slot(
            stream_count, streamed.queues[i].channel,
            streamed.queues[i].source,
            streamed.queues[i].target);
        streamed_queue_destroy(&queues[slot]);
        streamed_queue_init(&queues[slot], streamed.queues[i].capacity);
    }
    for (i = 0; i < stream_count; i++) {
        streams[i].pc = streamed.stream_pcs[i];
        streams[i].data_addr = 0;
        streams[i].value = 0;
        streams[i].peer = 0;
        streams[i].channel = 0;
        streams[i].steps = 0;
        streams[i].send_waits = 0;
        streams[i].recv_waits = 0;
        streams[i].wakeups = 0;
        streams[i].state = MP_RUNNABLE;
    }
    if (streamed.has_context && streamed.local_banks) {
        for (i = 0; i < stream_count; i++) {
            uint32_t bank = streamed.local_banks[i];
            if (bank < streamed.bank_count &&
                streamed.banks[bank].size >= SQ_ABI_ARGV_ADDR + 4u)
                init_flat_args(streamed.banks[bank].data,
                               (uint32_t)streamed.banks[bank].size,
                               argc, argv);
        }
    } else if (streamed.bank_count > 0 &&
               streamed.banks[0].size >= SQ_ABI_ARGV_ADDR + 4u) {
        init_flat_args(streamed.banks[0].data,
                       (uint32_t)streamed.banks[0].size, argc, argv);
    }
    if (streamed_trace_json)
        trace_json_meta(&streamed);

    while (alive > 0) {
        int progress = 0;

        for (i = 0; i < stream_count; i++) {
            struct mp_core *stream = &streams[i];
            uint32_t bank;
            uint32_t offset;
            uint32_t next_pc;
            uint32_t a;
            uint32_t b;
            uint32_t c;
            uint32_t va;
            uint32_t vb;
            uint32_t result;
            uint32_t a_bank;
            uint32_t a_offset;
            uint32_t b_bank;
            uint32_t b_offset;
            int direct;

            if (stream->state == MP_HALTED)
                continue;
            if (stream->state == MP_WAITING_SEND) {
                size_t slot = streamed_queue_slot(
                    stream_count, stream->channel, i, stream->peer);
                struct streamed_queue *queue = &queues[slot];
                if (!streamed_queue_full(queue)) {
                    uint32_t retired_pc = stream->pc;
                    streamed_queue_push(queue, stream->value);
                    stream->pc = stream->data_addr;
                    stream->state = MP_RUNNABLE;
                    stream->wakeups++;
                    if (trace)
                        fprintf(stderr,
                                "event=send-wake stream=%" PRIu32
                                " channel=%" PRIu32
                                " pc=%02" PRIx32 ":%06" PRIx32 "\n",
                                i, stream->channel, SQ_BANK(retired_pc),
                                SQ_OFFSET(retired_pc));
                    progress = 1;
                    streamed_step(stream, i, retired_pc, &steps);
                    profile.word_reads++;
                    profile.control_ops++;
                    if (streamed_trace_json) {
                        trace_json_queue_event(
                            "wake", "send", i, stream->peer,
                            stream->channel, stream->value, queue,
                            retired_pc, steps);
                        trace_json_queue_event(
                            "transfer", "send", i, stream->peer,
                            stream->channel, stream->value, queue,
                            retired_pc, steps);
                    }
                }
                continue;
            }
            if (stream->state == MP_WAITING_RECV) {
                size_t slot = streamed_queue_slot(
                    stream_count, stream->channel, stream->peer, i);
                struct streamed_queue *queue = &queues[slot];
                if (!streamed_queue_empty(queue)) {
                    uint32_t value = streamed_queue_pop(queue);
                    streamed_write32(&streamed, stream->data_addr, value,
                                     SQ_PERM_WRITE, i, stream->pc, "receive");
                    {
                        uint32_t retired_pc = stream->pc;
                        stream->pc = stream->value;
                        stream->state = MP_RUNNABLE;
                        stream->wakeups++;
                        if (trace)
                            fprintf(stderr,
                                    "event=recv-wake stream=%" PRIu32
                                    " channel=%" PRIu32
                                    " pc=%02" PRIx32 ":%06" PRIx32 "\n",
                                    i, stream->channel, SQ_BANK(retired_pc),
                                    SQ_OFFSET(retired_pc));
                        progress = 1;
                        streamed_step(stream, i, retired_pc, &steps);
                        profile.word_writes++;
                        profile.control_ops++;
                        if (streamed_trace_json) {
                            trace_json_queue_event(
                                "wake", "recv", i, stream->peer,
                                stream->channel, value, queue,
                                retired_pc, steps);
                            trace_json_queue_event(
                                "transfer", "recv", i, stream->peer,
                                stream->channel, value, queue,
                                retired_pc, steps);
                        }
                    }
                }
                continue;
            }

            bank = SQ_BANK(stream->pc);
            offset = SQ_OFFSET(stream->pc);
            if (streamed.has_context && bank == 0 &&
                offset >= streamed.context_base) {
                if (!streamed.local_banks)
                    streamed_pc_error(i, stream->pc,
                                      "context pc without stream mapping");
                bank = streamed.local_banks[i];
            }
            if (bank >= streamed.bank_count || (offset & 3u) != 0 ||
                (uint64_t)offset + 12u > streamed.banks[bank].size)
                streamed_pc_error(i, stream->pc,
                                  "instruction fetch out of range");
            if ((streamed.banks[bank].perms & SQ_PERM_EXEC) == 0)
                streamed_pc_error(i, stream->pc,
                                  "instruction fetch denied for bank %"
                                  PRIu32 " permissions=%" PRIx32,
                                  bank, streamed.banks[bank].perms);
            a = sq_read32(streamed.banks[bank].data + offset);
            b = sq_read32(streamed.banks[bank].data + offset + 4);
            c = sq_read32(streamed.banks[bank].data + offset + 8);
            if (trace)
                fprintf(stderr, "%10" PRIu64
                        " stream=%" PRIu32 " pc=%02" PRIx32 ":%06" PRIx32
                        " a=%08" PRIx32 " b=%08" PRIx32
                        " c=%08" PRIx32 "\n",
                        steps, i, bank, offset, a, b, c);
            if (streamed_trace_json)
                trace_json_step(i, stream->pc, a, b, c, steps);
            next_pc = SQ_ADDR(bank, offset + 12);

            if (SQ_IS_STREAM_CHANNEL(a)) {
                uint32_t source = SQ_MP_CHANNEL_CORE(a);
                uint32_t channel = SQ_MP_CHANNEL_ID(a);
                size_t slot;
                streamed_require_next(&streamed, bank, offset, i, stream->pc);
                if (source >= stream_count)
                    streamed_pc_error(i, stream->pc,
                                      "receive source stream %" PRIu32
                                      " out of range", source);
                if (streamed.strict_channels &&
                    !streamed_queue_declared(&streamed, channel, source, i))
                    streamed_strict_channel_error(
                        i, source, channel, stream->pc, "recv");
                streamed_require(&streamed, b, SQ_PERM_WRITE, i, stream->pc,
                                 "receive");
                slot = streamed_queue_slot(stream_count, channel,
                                           source, i);
                if (!streamed_queue_empty(&queues[slot])) {
                    uint32_t value = streamed_queue_pop(&queues[slot]);
                    streamed_write32(&streamed, b, value, SQ_PERM_WRITE,
                                     i, stream->pc, "receive");
                    {
                        uint32_t retired_pc = stream->pc;
                        stream->pc = next_pc;
                        streamed_step(stream, i, retired_pc, &steps);
                        profile.word_writes++;
                        profile.control_ops++;
                        if (streamed_trace_json)
                            trace_json_queue_event(
                                "transfer", "recv", i, source, channel,
                                value, &queues[slot], retired_pc, steps);
                    }
                } else {
                    stream->state = MP_WAITING_RECV;
                    stream->peer = source;
                    stream->channel = channel;
                    stream->data_addr = b;
                    stream->value = next_pc;
                    stream->recv_waits++;
                    if (trace)
                        fprintf(stderr,
                                "event=recv-wait stream=%" PRIu32
                                " channel=%" PRIu32
                                " pc=%02" PRIx32 ":%06" PRIx32 "\n",
                                i, channel, bank, offset);
                    if (streamed_trace_json)
                        trace_json_queue_event(
                            "wait", "recv", i, source, channel, 0,
                            &queues[slot], stream->pc, steps);
                }
                progress = 1;
                continue;
            }

            if (SQ_IS_STREAM_CHANNEL(b)) {
                uint32_t target = SQ_MP_CHANNEL_CORE(b);
                uint32_t channel = SQ_MP_CHANNEL_ID(b);
                size_t slot;
                streamed_require_next(&streamed, bank, offset, i, stream->pc);
                if (target >= stream_count)
                    streamed_pc_error(i, stream->pc,
                                      "send target stream %" PRIu32
                                      " out of range", target);
                if (streamed.strict_channels &&
                    !streamed_queue_declared(&streamed, channel, i, target))
                    streamed_strict_channel_error(
                        i, target, channel, stream->pc, "send");
                va = streamed_read32(&streamed, a, SQ_PERM_READ, i,
                                     stream->pc, "send");
                slot = streamed_queue_slot(stream_count, channel,
                                           i, target);
                if (!streamed_queue_full(&queues[slot])) {
                    streamed_queue_push(&queues[slot], va);
                    {
                        uint32_t retired_pc = stream->pc;
                        stream->pc = next_pc;
                        streamed_step(stream, i, retired_pc, &steps);
                        profile.word_reads++;
                        profile.control_ops++;
                        if (streamed_trace_json)
                            trace_json_queue_event(
                                "transfer", "send", i, target, channel,
                                va, &queues[slot], retired_pc, steps);
                    }
                } else {
                    stream->state = MP_WAITING_SEND;
                    stream->peer = target;
                    stream->channel = channel;
                    stream->data_addr = next_pc;
                    stream->value = va;
                    stream->send_waits++;
                    if (trace)
                        fprintf(stderr,
                                "event=send-wait stream=%" PRIu32
                                " channel=%" PRIu32
                                " pc=%02" PRIx32 ":%06" PRIx32 "\n",
                                i, channel, bank, offset);
                    if (streamed_trace_json)
                        trace_json_queue_event(
                            "wait", "send", i, target, channel, va,
                            &queues[slot], stream->pc, steps);
                }
                progress = 1;
                continue;
            }

            if (a == SQ_STREAM_ID) {
                streamed_require_next(&streamed, bank, offset, i, stream->pc);
                streamed_write32(&streamed, b, i, SQ_PERM_WRITE,
                                 i, stream->pc, "stream id");
                stream->pc = next_pc;
                profile.word_writes++;
                profile.control_ops++;
            } else if (a == SQ_SHARED_BASE || a == SQ_SHARED_SIZE) {
                uint32_t value;
                if (!streamed.has_shared)
                    streamed_pc_error(i, stream->pc,
                                      "shared window is not configured");
                if (a == SQ_SHARED_BASE) {
                    value = SQ_ADDR(streamed.shared_bank, 0);
                } else {
                    value = (uint32_t)streamed.banks[streamed.shared_bank].size;
                }
                streamed_require_next(&streamed, bank, offset, i, stream->pc);
                streamed_write32(&streamed, b, value, SQ_PERM_WRITE,
                                 i, stream->pc, "shared metadata");
                stream->pc = next_pc;
                profile.word_writes++;
                profile.control_ops++;
            } else if (a == SQ_IO_INPUT) {
                int ch = getchar();
                streamed_require_next(&streamed, bank, offset, i, stream->pc);
                if (ch == EOF)
                    ch = 0;
                streamed_write32(&streamed, b, (uint32_t)ch, SQ_PERM_WRITE,
                                 i, stream->pc, "input");
                stream->pc = next_pc;
                profile.word_writes++;
                profile.control_ops++;
                profile.input_ops++;
            } else if (b == SQ_IO_OUTPUT) {
                streamed_require_next(&streamed, bank, offset, i, stream->pc);
                va = streamed_read32(&streamed, a, SQ_PERM_READ, i,
                                     stream->pc, "output");
                fputc((int)(va & 0xff), stdout);
                stream->pc = next_pc;
                profile.word_reads++;
                profile.control_ops++;
                profile.output_ops++;
            } else if (b == SQ_IO_EXIT) {
                va = streamed_read32(&streamed, a, SQ_PERM_READ, i,
                                     stream->pc, "exit");
                {
                    uint32_t retired_pc = stream->pc;
                    streamed_step(stream, i, retired_pc, &steps);
                    rc = (int)(va & 0xff);
                    profile.word_reads++;
                    profile.control_ops++;
                    if (streamed_trace_json)
                        trace_json_exit(i, rc, steps);
                }
                goto done;
            } else if (SQ_BANK(a) == 0xff || SQ_BANK(b) == 0xff) {
                streamed_pc_error(i, stream->pc,
                                  "invalid stream control address"
                                  " a=%08" PRIx32 " b=%08" PRIx32,
                                  a, b);
            } else {
                a_bank = SQ_BANK(a);
                a_offset = SQ_OFFSET(a);
                b_bank = SQ_BANK(b);
                b_offset = SQ_OFFSET(b);
                direct = 0;
                if (!streamed_trace_writes &&
                    !streamed.has_context &&
                    !streamed.local_banks)
                    direct = 1;
                else if (!streamed_trace_writes &&
                         streamed.has_context &&
                         streamed.context_base == 0 &&
                         streamed.local_banks &&
                         SQ_BANK(a) == 0 && SQ_BANK(b) == 0) {
                    a_bank = b_bank = streamed.local_banks[i];
                    direct = 1;
                }
                if (direct &&
                    a_bank < streamed.bank_count &&
                    b_bank < streamed.bank_count &&
                    (uint64_t)a_offset + 4u <=
                        streamed.banks[a_bank].size &&
                    (uint64_t)b_offset + 4u <=
                        streamed.banks[b_bank].size &&
                    (streamed.banks[a_bank].perms & SQ_PERM_READ) &&
                    (streamed.banks[b_bank].perms &
                        (SQ_PERM_READ | SQ_PERM_WRITE)) ==
                        (SQ_PERM_READ | SQ_PERM_WRITE)) {
                    va = sq_read32(
                        streamed.banks[a_bank].data + a_offset);
                    vb = sq_read32(
                        streamed.banks[b_bank].data + b_offset);
                    result = vb - va;
                    sq_write32(streamed.banks[b_bank].data + b_offset,
                               result);
                } else {
                    va = streamed_read32(&streamed, a, SQ_PERM_READ, i,
                                         stream->pc, "read");
                    vb = streamed_read32(&streamed, b,
                                         SQ_PERM_READ | SQ_PERM_WRITE,
                                         i, stream->pc,
                                         "read-modify-write");
                    result = vb - va;
                    streamed_write32(&streamed, b, result, SQ_PERM_WRITE,
                                     i, stream->pc, "write");
                }
                profile.word_reads += 2;
                profile.word_writes++;
                profile.data_ops++;
                profile.lane_slots++;
                profile.data_lane_ops++;
                if ((int32_t)result <= 0) {
                    profile.branch_taken++;
                    if (c == SQ_IO_INPUT) {
                        stream->state = MP_HALTED;
                        alive--;
                        if (trace)
                            fprintf(stderr,
                                    "event=halt stream=%" PRIu32
                                    " pc=%02" PRIx32 ":%06" PRIx32 "\n",
                                    i, bank, offset);
                    } else {
                        uint32_t target_bank =
                            streamed_resolve_pc_bank(&streamed, i, c);
                        if (target_bank != bank ||
                            SQ_OFFSET(c) != offset + 12)
                            profile.pc_redirects++;
                        stream->pc = c;
                    }
                } else {
                    profile.branch_not_taken++;
                    streamed_require_next(&streamed, bank, offset, i,
                                          stream->pc);
                    stream->pc = next_pc;
                }
            }
            progress = 1;
            streamed_step(stream, i, SQ_ADDR(bank, offset), &steps);
            if (streamed_trace_json && stream->state == MP_HALTED)
                trace_json_simple_event("halt", i,
                                        SQ_ADDR(bank, offset), steps);
        }
        if (!progress)
            streamed_deadlock(streams, stream_count);
    }

done:
    if (show_stats) {
        uint32_t max_queue_depth = 0;
        fprintf(stderr, "steps=%" PRIu64 "\n", steps);
        for (i = 0; i < stream_count; i++)
            fprintf(stderr, "stream=%" PRIu32 " stream-steps=%" PRIu64 "\n",
                    i, streams[i].steps);
        for (i = 0; i < stream_count; i++)
            fprintf(stderr,
                    "stream=%" PRIu32
                    " send-waits=%" PRIu64
                    " recv-waits=%" PRIu64
                    " wakeups=%" PRIu64 "\n",
                    i, streams[i].send_waits, streams[i].recv_waits,
                    streams[i].wakeups);
        for (i = 0; i < queue_count; i++)
            if (queues[i].high_water > max_queue_depth)
                max_queue_depth = queues[i].high_water;
        fprintf(stderr, "ipc-queue-high-water=%" PRIu32 "\n",
                max_queue_depth);
    }
    {
        uint64_t code_bytes = 0;
        uint64_t memory_bytes = 0;
        for (i = 0; i < streamed.bank_count; i++) {
            memory_bytes += streamed.banks[i].size;
            if (streamed.banks[i].perms & SQ_PERM_EXEC)
                code_bytes += streamed.banks[i].size;
        }
        print_profile_json(SQ_MODEL_STREAMED, stream_count, steps,
                           code_bytes, memory_bytes, steps);
    }
    for (i = 0; i < queue_count; i++)
        streamed_queue_destroy(&queues[i]);
    free(streams);
    free(queues);
    free_streamed_image(&streamed);
    return rc;
}

static int run_image(const struct image *img, int trace, uint32_t memory_size,
                     int argc, char **argv)
{
    uint8_t *mem;
    uint32_t pc = img->header.entry;
    uint64_t steps = 0;

    if (streamed_trace_json) {
        if (trace)
            die("--trace and --trace-json cannot be combined");
        if (show_stats)
            die("--trace-json cannot be combined with --stats");
        if (img->header.model != SQ_MODEL_STREAMED)
            die("--trace-json requires a streamed model 3 image");
    }
    if (profile_json) {
        if (trace || show_stats || streamed_trace_json)
            die("--profile-json cannot be combined with trace or stats");
        if (img->header.model != SQ_MODEL_FLAT &&
            img->header.model != SQ_MODEL_SIMD &&
            img->header.model != SQ_MODEL_STREAMED)
            die("--profile-json supports model 0, model 3 and model 4");
        memset(&profile, 0, sizeof(profile));
    }
    if (img->header.model == SQ_MODEL_BANKED ||
        img->header.model == SQ_MODEL_BANKED_MP)
        return run_banked_image(img, trace);
    if (img->header.model == SQ_MODEL_SIMD)
        return run_simd_image(img, trace);
    if (img->header.model == SQ_MODEL_STREAMED)
        return run_streamed_image(img, trace, argc, argv);
    if (memory_size < img->header.memory_size)
        memory_size = img->header.memory_size;
    if (memory_size < img->header.image_size)
        die("memory is smaller than image");
    mem = calloc(1, memory_size);
    if (!mem)
        die("cannot allocate %" PRIu32 " bytes of memory", memory_size);
    memcpy(mem, img->data, img->header.image_size);
    init_flat_args(mem, memory_size, argc, argv);

    while (pc != SQ_IO_INPUT) {
        uint32_t a, b, c, va, vb, result;
        int32_t signed_result;

        if ((uint64_t)pc + 12 > memory_size)
            die("pc out of range at 0x%08" PRIx32, pc);
        a = mem_read32(mem, pc);
        b = mem_read32(mem, pc + 4);
        c = mem_read32(mem, pc + 8);
        profile.lane_ops++;

        if (trace) {
            fprintf(stderr, "%10" PRIu64 " pc=%08" PRIx32
                    " a=%08" PRIx32 " b=%08" PRIx32
                    " c=%08" PRIx32 "\n", steps, pc, a, b, c);
        }

        if (a == SQ_IO_INPUT) {
            int ch = getchar();
            if (ch == EOF)
                ch = 0;
            if ((uint64_t)b + 4 > memory_size)
                die("input destination out of range at 0x%08" PRIx32, b);
            mem_write32(mem, b, (uint32_t)ch);
            profile.word_writes++;
            profile.control_ops++;
            profile.input_ops++;
            pc += 12;
        } else if (b == SQ_IO_OUTPUT) {
            if ((uint64_t)a + 4 > memory_size)
                die("output source out of range at 0x%08" PRIx32, a);
            fputc((int)(mem_read32(mem, a) & 0xff), stdout);
            profile.word_reads++;
            profile.control_ops++;
            profile.output_ops++;
            pc += 12;
        } else if (b == SQ_IO_EXIT) {
            if ((uint64_t)a + 4 > memory_size)
                die("exit source out of range at 0x%08" PRIx32, a);
            result = mem_read32(mem, a) & 0xff;
            profile.word_reads++;
            profile.control_ops++;
            if (trace)
                fprintf(stderr, "exit: source=%08" PRIx32
                        " value=%" PRIu32 "\n", a, result);
            steps++;
            if (steps > instruction_limit)
                die("instruction limit reached");
            if (show_stats)
                fprintf(stderr, "steps=%" PRIu64 "\n", steps);
            print_profile_json(SQ_MODEL_FLAT, 1, steps,
                               img->header.image_size, memory_size, steps);
            free(mem);
            return (int)result;
        } else {
            if ((uint64_t)a + 4 > memory_size ||
                (uint64_t)b + 4 > memory_size)
                die("memory operand out of range at pc 0x%08" PRIx32, pc);
            va = mem_read32(mem, a);
            vb = mem_read32(mem, b);
            result = vb - va;
            mem_write32(mem, b, result);
            profile.word_reads += 2;
            profile.word_writes++;
            profile.data_ops++;
            profile.lane_slots++;
            profile.data_lane_ops++;
            if (b < img->header.image_size)
                profile.code_writes++;
            if (trace && b >= 0x00c00000u && b < 0x00c00020u)
                fprintf(stderr, "  r%u <= %" PRIu32 "\n",
                        (b - 0x00c00000u) / 4, result);
            if (trace && b == 0x00810008u)
                fprintf(stderr, "  fp <= %08" PRIx32 "\n", result);
            if (trace && b == 0x0081000cu)
                fprintf(stderr, "  sp <= %08" PRIx32 "\n", result);
            signed_result = (int32_t)result;
            if (signed_result <= 0) {
                profile.branch_taken++;
                if (c != pc + 12)
                    profile.pc_redirects++;
                pc = c;
            } else {
                profile.branch_not_taken++;
                pc += 12;
            }
        }
        steps++;
        if (steps > instruction_limit)
            die("instruction limit reached");
    }
    if (show_stats)
        fprintf(stderr, "steps=%" PRIu64 "\n", steps);
    print_profile_json(SQ_MODEL_FLAT, 1, steps, img->header.image_size,
                       memory_size, steps);
    free(mem);
    return 0;
}

static void skip_space(const char **pp)
{
    while (**pp == ' ' || **pp == '\t')
        (*pp)++;
}

static char *trim(char *s)
{
    char *end;
    while (*s == ' ' || *s == '\t')
        s++;
    end = s + strlen(s);
    while (end > s && (end[-1] == ' ' || end[-1] == '\t' ||
                       end[-1] == '\r' || end[-1] == '\n'))
        *--end = 0;
    return s;
}

static void syms_add(struct symbols *syms, const char *name, uint32_t value)
{
    size_t i;
    for (i = 0; i < syms->count; i++) {
        if (strcmp(syms->items[i].name, name) == 0)
            die("duplicate label '%s'", name);
    }
    if (syms->count == syms->capacity) {
        syms->capacity = syms->capacity ? syms->capacity * 2 : 32;
        syms->items = xrealloc(syms->items,
                               syms->capacity * sizeof(syms->items[0]));
    }
    syms->items[syms->count].name = xstrdup(name);
    syms->items[syms->count].value = value;
    syms->count++;
}

static int syms_find(const struct symbols *syms, const char *name,
                     uint32_t *value)
{
    size_t i;
    for (i = 0; i < syms->count; i++) {
        if (strcmp(syms->items[i].name, name) == 0) {
            *value = syms->items[i].value;
            return 1;
        }
    }
    return 0;
}

static int64_t eval_expr(const struct symbols *syms, const char *expr)
{
    char op = 0;
    const char *q;
    const char *colon;
    char left[128], right[128];
    size_t n;
    int64_t a, b;

    while (*expr == ' ' || *expr == '\t')
        expr++;
    if (*expr == '-' || *expr == '+') {
        char *end;
        int64_t v;
        errno = 0;
        v = strtoll(expr, &end, 0);
        if (!errno && *end == 0)
            return v;
    }
    colon = strchr(expr, ':');
    if (colon) {
        char bankbuf[64];
        size_t n = (size_t)(colon - expr);
        unsigned long bank;
        int64_t offset;
        char *end;
        if (n == 0 || n >= sizeof(bankbuf))
            die("bad banked address '%s'", expr);
        memcpy(bankbuf, expr, n);
        bankbuf[n] = 0;
        bank = strtoul(bankbuf, &end, 0);
        if (*end || bank > 255)
            die("bad bank number '%s'", bankbuf);
        offset = eval_expr(syms, colon + 1);
        if (offset < 0 || (uint64_t)offset > UINT32_MAX)
            die("banked offset out of range in '%s'", expr);
        {
            uint32_t value = (uint32_t)offset;
            if ((value & ~SQ_OFFSET_MASK) != 0) {
                if (SQ_BANK(value) != bank)
                    die("banked offset out of range or bank mismatch in '%s'",
                        expr);
                value = SQ_OFFSET(value);
            }
            return (int64_t)SQ_ADDR(bank, value);
        }
    }
    for (q = expr; *q && *q != '+' && *q != '-'; q++)
        ;
    n = (size_t)(q - expr);
    if (n == 0 || n >= sizeof(left))
        die("bad expression '%s'", expr);
    memcpy(left, expr, n);
    left[n] = 0;
    op = *q;
    if (op) {
        snprintf(right, sizeof(right), "%s", q + 1);
        a = eval_expr(syms, left);
        b = eval_expr(syms, right);
        {
            int64_t value;
            int overflow = op == '+'
                ? __builtin_add_overflow(a, b, &value)
                : __builtin_sub_overflow(a, b, &value);
            if (overflow)
                die("integer overflow in expression '%s'", expr);
            return value;
        }
    }
    {
        uint32_t symbol_value;
        if (syms_find(syms, left, &symbol_value)) {
            a = symbol_value;
        } else {
        char *end;
        errno = 0;
        a = strtoll(left, &end, 0);
        if (errno || *end)
            die("unknown symbol or bad number '%s'", left);
        }
    }
    return a;
}

static void buffer_reserve(uint8_t **data, size_t *capacity, size_t need)
{
    if (need <= *capacity)
        return;
    while (*capacity < need)
        *capacity = *capacity ? *capacity * 2 : 4096;
    *data = xrealloc(*data, *capacity);
}

static void emit_word(uint8_t **data, size_t *size, size_t *capacity,
                      uint32_t value)
{
    buffer_reserve(data, capacity, *size + 4);
    sq_write32(*data + *size, value);
    *size += 4;
}

static void add_patch(struct patch **patches, size_t *count, size_t *capacity,
                      size_t offset, const char *expr)
{
    if (*count == *capacity) {
        *capacity = *capacity ? *capacity * 2 : 32;
        *patches = xrealloc(*patches,
                            *capacity * sizeof((*patches)[0]));
    }
    (*patches)[*count].offset = offset;
    (*patches)[*count].expr = xstrdup(expr);
    (*count)++;
}

static int is_ident_start(int c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           c == '_' || c == '.';
}

static void parse_instruction_line(const char *s, uint32_t pc,
                                   uint8_t **data, size_t *size,
                                   size_t *capacity,
                                   struct patch **patches,
                                   size_t *patch_count,
                                   size_t *patch_capacity)
{
    char operand[3][128];
    int count = 0;
    const char *p = s + strlen("subleq");
    int i;

    while (count < 3) {
        size_t n;
        const char *q;
        skip_space(&p);
        if (*p == ',' ) {
            p++;
            skip_space(&p);
        }
        if (!*p)
            break;
        q = p;
        while (*q && *q != ',' && *q != ' ' && *q != '\t')
            q++;
        n = (size_t)(q - p);
        if (n == 0 || n >= sizeof(operand[0]))
            die("bad operand at pc 0x%08" PRIx32, pc);
        memcpy(operand[count], p, n);
        operand[count][n] = 0;
        count++;
        p = q;
    }
    skip_space(&p);
    if (*p && *p != ';')
        die("extra text after instruction at pc 0x%08" PRIx32, pc);
    if (count < 2)
        die("instruction needs at least two operands at pc 0x%08" PRIx32, pc);
    if (count == 2)
        snprintf(operand[2], sizeof(operand[2]), "0x%" PRIx32, pc + 12);
    for (i = 0; i < 3; i++) {
        char *end;
        int64_t v;
        errno = 0;
        v = strtoll(operand[i], &end, 0);
        if (!errno && *end == 0)
            emit_word(data, size, capacity, (uint32_t)v);
        else {
            size_t off = *size;
            emit_word(data, size, capacity, 0);
            add_patch(patches, patch_count, patch_capacity, off, operand[i]);
        }
    }
}

static struct image assemble_file(const char *path)
{
    FILE *f = fopen(path, "r");
    char *line = NULL;
    size_t line_cap = 0;
    uint8_t *data = NULL;
    size_t size = 0, capacity = 0;
    struct symbols syms = {0};
    struct patch *patches = NULL;
    size_t patch_count = 0, patch_capacity = 0;
    uint32_t entry = 0;
    int have_entry = 0;
    char *entry_expr = NULL;
    struct image img;
    uint32_t memory_size = SQ_DEFAULT_MEMORY_SIZE;

    if (!f)
        die("cannot open '%s': %s", path, strerror(errno));

    while (read_line(f, &line, &line_cap) >= 0) {
        char *s = trim(line);
        char *comment = strchr(s, ';');
        char *colon;
        if (comment)
            *comment = 0;
        s = trim(s);
        if (!*s)
            continue;

        colon = strchr(s, ':');
        if (colon) {
            char *name_end = colon;
            char *name_start = s;
            char saved;
            while (name_end > name_start &&
                   (name_end[-1] == ' ' || name_end[-1] == '\t'))
                name_end--;
            saved = *name_end;
            *name_end = 0;
            if (!is_ident_start((unsigned char)*name_start))
                die("bad label '%s'", name_start);
            syms_add(&syms, name_start, (uint32_t)size);
            *name_end = saved;
            s = trim(colon + 1);
            if (!*s)
                continue;
        }

        if (strncmp(s, "subleq", 6) == 0 &&
            (s[6] == 0 || s[6] == ' ' || s[6] == '\t' || s[6] == ',')) {
            parse_instruction_line(s, (uint32_t)size, &data, &size,
                                   &capacity, &patches, &patch_count,
                                   &patch_capacity);
        } else if (strncmp(s, ".entry", 6) == 0) {
            const char *p = s + 6;
            char expr[128];
            skip_space(&p);
            snprintf(expr, sizeof(expr), "%s", p);
            free(entry_expr);
            entry_expr = xstrdup(trim(expr));
            have_entry = 1;
        } else if (strncmp(s, ".org", 4) == 0) {
            const char *p = s + 4;
            uint32_t v;
            char expr[128];
            skip_space(&p);
            snprintf(expr, sizeof(expr), "%s", p);
            v = (uint32_t)eval_expr(&syms, trim(expr));
            if (v < size)
                die(".org cannot move backwards");
            buffer_reserve(&data, &capacity, v);
            memset(data + size, 0, v - size);
            size = v;
        } else if (strncmp(s, ".align", 6) == 0) {
            const char *p = s + 6;
            char expr[128];
            uint32_t align;
            skip_space(&p);
            snprintf(expr, sizeof(expr), "%s", p);
            align = (uint32_t)eval_expr(&syms, trim(expr));
            if (align == 0 || (align & (align - 1)))
                die(".align needs a power of two");
            while (size & (align - 1))
                emit_word(&data, &size, &capacity, 0);
        } else if (strncmp(s, ".space", 6) == 0) {
            const char *p = s + 6;
            char expr[128];
            uint32_t bytes;
            skip_space(&p);
            snprintf(expr, sizeof(expr), "%s", p);
            bytes = (uint32_t)eval_expr(&syms, trim(expr));
            buffer_reserve(&data, &capacity, size + bytes);
            memset(data + size, 0, bytes);
            size += bytes;
        } else if (strncmp(s, ".word", 5) == 0) {
            const char *p = s + 5;
            for (;;) {
                char expr[128];
                const char *q;
                size_t n;
                char *end;
                int64_t v;
                skip_space(&p);
                if (*p == ',') {
                    p++;
                    continue;
                }
                if (!*p)
                    break;
                q = p;
                while (*q && *q != ',')
                    q++;
                n = (size_t)(q - p);
                while (n && (p[n - 1] == ' ' || p[n - 1] == '\t'))
                    n--;
                if (n == 0 || n >= sizeof(expr))
                    die("bad .word expression");
                memcpy(expr, p, n);
                expr[n] = 0;
                errno = 0;
                v = strtoll(expr, &end, 0);
                if (!errno && *end == 0)
                    emit_word(&data, &size, &capacity, (uint32_t)v);
                else {
                    size_t off = size;
                    emit_word(&data, &size, &capacity, 0);
                    add_patch(&patches, &patch_count, &patch_capacity,
                              off, expr);
                }
                p = q;
            }
        } else if (strncmp(s, ".byte", 5) == 0) {
            const char *p = s + 5;
            for (;;) {
                char expr[64];
                const char *q;
                size_t n;
                int64_t v;
                skip_space(&p);
                if (*p == ',') {
                    p++;
                    continue;
                }
                if (!*p)
                    break;
                q = p;
                while (*q && *q != ',')
                    q++;
                n = (size_t)(q - p);
                snprintf(expr, sizeof(expr), "%.*s", (int)n, p);
                v = eval_expr(&syms, trim(expr));
                buffer_reserve(&data, &capacity, size + 1);
                data[size++] = (uint8_t)v;
                p = q;
            }
        } else if (strncmp(s, ".string", 7) == 0 ||
                   strncmp(s, ".asciz", 6) == 0 ||
                   strncmp(s, ".ascii", 6) == 0) {
            int zero = s[1] != 'a';
            const char *p = strchr(s, '"');
            char *q;
            if (!p)
                die("missing string literal");
            p++;
            q = strrchr(p, '"');
            if (!q)
                die("unterminated string literal");
            while (p < q) {
                int c = (unsigned char)*p++;
                if (c == '\\' && p < q) {
                    c = (unsigned char)*p++;
                    if (c == 'n') c = '\n';
                    else if (c == 'r') c = '\r';
                    else if (c == 't') c = '\t';
                    else if (c == '0') c = 0;
                }
                buffer_reserve(&data, &capacity, size + 1);
                data[size++] = (uint8_t)c;
            }
            if (zero) {
                buffer_reserve(&data, &capacity, size + 1);
                data[size++] = 0;
            }
        } else if (strncmp(s, ".model", 6) == 0) {
            const char *p = s + 6;
            skip_space(&p);
            if (strcmp(p, "flat") != 0)
                die("only .model flat is supported by sqvm asm");
        } else if (strncmp(s, ".memory", 7) == 0) {
            const char *p = s + 7;
            char expr[128];
            skip_space(&p);
            snprintf(expr, sizeof(expr), "%s", p);
            memory_size = (uint32_t)eval_expr(&syms, trim(expr));
        } else {
            die("unknown directive or instruction: %s", s);
        }
    }
    fclose(f);
    free(line);

    for (size_t i = 0; i < patch_count; i++) {
        uint32_t v = (uint32_t)eval_expr(&syms, patches[i].expr);
        sq_write32(data + patches[i].offset, v);
        free(patches[i].expr);
    }
    free(patches);
    if (have_entry)
        entry = (uint32_t)eval_expr(&syms, entry_expr);
    free(entry_expr);
    for (size_t i = 0; i < syms.count; i++)
        free(syms.items[i].name);
    free(syms.items);

    if (!have_entry && size >= 12)
        entry = 0;
    if (size > memory_size)
        memory_size = (uint32_t)((size + 4095u) & ~4095u);
    memset(&img, 0, sizeof(img));
    memcpy(img.header.magic, SQ_MAGIC, SQ_MAGIC_SIZE);
    img.header.version = SQ_VERSION;
    img.header.model = SQ_MODEL_FLAT;
    img.header.entry = entry;
    img.header.image_size = (uint32_t)size;
    img.header.memory_size = memory_size;
    img.data = data;
    return img;
}

static void bank_reserve(struct bank *b, size_t need)
{
    if (need <= b->capacity)
        return;
    while (b->capacity < need)
        b->capacity = b->capacity ? b->capacity * 2 : 64;
    b->words = xrealloc(b->words, b->capacity * sizeof(b->words[0]));
}

static void bank_add_patch(struct banked_patch **patches, size_t *count,
                           size_t *capacity, int data, unsigned bank,
                           size_t offset, const char *expr)
{
    if (*count == *capacity) {
        *capacity = *capacity ? *capacity * 2 : 32;
        *patches = xrealloc(*patches,
                            *capacity * sizeof((*patches)[0]));
    }
    (*patches)[*count].data = data;
    (*patches)[*count].bank = bank;
    (*patches)[*count].offset = offset;
    (*patches)[*count].expr = xstrdup(expr);
    (*count)++;
}

static void stream_add(char ***streams, size_t *count, size_t *capacity,
                       const char *expr)
{
    if (*count == *capacity) {
        *capacity = *capacity ? *capacity * 2 : 8;
        *streams = xrealloc(*streams, *capacity * sizeof((*streams)[0]));
    }
    (*streams)[*count] = xstrdup(expr);
    *count = *count + 1;
}

static void banked_emit_word(struct bank *banks, int data, unsigned bank,
                             uint32_t value)
{
    struct bank *b;
    if (bank > 255)
        die("bank number out of range");
    b = &banks[(data ? 256 : 0) + bank];
    bank_reserve(b, b->count + 1);
    b->words[b->count++] = value;
}

static void stream_bank_reserve(struct stream_bank *bank, size_t need)
{
    if (need <= bank->capacity)
        return;
    while (bank->capacity < need)
        bank->capacity = bank->capacity ? bank->capacity * 2 : 64;
    bank->data = xrealloc(bank->data, bank->capacity);
}

static void streamed_emit_word(struct stream_bank *bank, uint32_t value)
{
    stream_bank_reserve(bank, bank->size + 4);
    sq_write32(bank->data + bank->size, value);
    bank->size += 4;
}

static void streamed_emit_zeroes(struct stream_bank *bank, size_t count)
{
    if (count == 0)
        return;
    stream_bank_reserve(bank, bank->size + count);
    memset(bank->data + bank->size, 0, count);
    bank->size += count;
}

static void streamed_add_patch(struct streamed_patch **patches, size_t *count,
                               size_t *capacity, unsigned bank, size_t offset,
                               const char *expr)
{
    if (*count == *capacity) {
        *capacity = *capacity ? *capacity * 2 : 32;
        *patches = xrealloc(*patches,
                            *capacity * sizeof((*patches)[0]));
    }
    (*patches)[*count].bank = bank;
    (*patches)[*count].offset = offset;
    (*patches)[*count].expr = xstrdup(expr);
    (*count)++;
}

static struct image assemble_banked_file(const char *path)
{
    FILE *f = fopen(path, "r");
    char *line = NULL;
    size_t line_cap = 0;
    struct bank banks[512] = {{0}};
    struct symbols syms = {0};
    struct banked_patch *patches = NULL;
    size_t patch_count = 0, patch_capacity = 0;
    char **stream_exprs = NULL;
    size_t stream_count = 0, stream_capacity = 0;
    uint32_t code_perms[256];
    uint32_t data_perms[256];
    int kind = -1;
    int is_mp = 0;
    unsigned current_bank = 0;
    unsigned max_code = 0, max_data = 0;
    char *entry_expr = NULL;
    uint32_t entry = 0;
    struct image img;
    size_t payload_size;
    uint8_t *payload;
    uint32_t *stream_entries = NULL;
    size_t pos = 0;
    unsigned i;

    for (i = 0; i < 256; i++) {
        code_perms[i] = SQ_PERM_EXEC;
        data_perms[i] = SQ_PERM_READ | SQ_PERM_WRITE;
    }

    if (!f)
        die("cannot open '%s': %s", path, strerror(errno));
    while (read_line(f, &line, &line_cap) >= 0) {
        char *s = trim(line);
        char *comment = strchr(s, ';');
        char *colon;
        if (comment)
            *comment = 0;
        s = trim(s);
        if (!*s)
            continue;

        colon = strchr(s, ':');
        {
            char *space = strpbrk(s, " \t");
            if (colon && (!space || colon < space)) {
            char *name_end = colon;
            char *name_start = s;
            char saved;
            if (kind < 0)
                die("label '%s' outside a bank", name_start);
            while (name_end > name_start &&
                   (name_end[-1] == ' ' || name_end[-1] == '\t'))
                name_end--;
            saved = *name_end;
            *name_end = 0;
            if (!is_ident_start((unsigned char)*name_start))
                die("bad label '%s'", name_start);
            syms_add(&syms, name_start,
                     SQ_ADDR(current_bank,
                             (uint32_t)banks[(kind ? 256 : 0) +
                                             current_bank].count));
            *name_end = saved;
            s = trim(colon + 1);
            if (!*s)
                continue;
            }
        }

        if (strncmp(s, ".code", 5) == 0) {
            const char *p = s + 5;
            unsigned bank;
            char *end;
            skip_space(&p);
            bank = (unsigned)strtoul(p, &end, 0);
            if (end == p || bank > 255)
                die("bad .code directive");
            kind = 0;
            current_bank = bank;
            if (bank > max_code)
                max_code = bank;
            p = end;
            skip_space(&p);
            if (*p)
                banks[bank].declared = (size_t)strtoul(p, NULL, 0);
        } else if (strncmp(s, ".data", 5) == 0) {
            const char *p = s + 5;
            unsigned bank;
            char *end;
            skip_space(&p);
            bank = (unsigned)strtoul(p, &end, 0);
            if (end == p || bank > 255)
                die("bad .data directive");
            kind = 1;
            current_bank = bank;
            if (bank > max_data)
                max_data = bank;
            p = end;
            skip_space(&p);
            if (*p)
                banks[256 + bank].declared = (size_t)strtoul(p, NULL, 0);
        } else if (strncmp(s, ".model", 6) == 0) {
            const char *model = trim((char *)s + 6);
            if (strcmp(model, "banked") == 0)
                is_mp = 0;
            else if (strcmp(model, "banked-mp") == 0)
                is_mp = 1;
            else
                die("banked file must use .model banked or banked-mp");
        } else if (strncmp(s, ".entry", 6) == 0) {
            const char *p = s + 6;
            skip_space(&p);
            free(entry_expr);
            entry_expr = xstrdup(trim((char *)p));
        } else if (strncmp(s, ".stream", 7) == 0) {
            const char *p = s + 7;
            skip_space(&p);
            if (!*p)
                die("missing stream entry");
            stream_add(&stream_exprs, &stream_count, &stream_capacity,
                       trim((char *)p));
        } else if (strncmp(s, ".perm", 5) == 0) {
            char space[16];
            char access[16];
            unsigned bank;
            if (sscanf(s + 5, "%15s %u %15s", space, &bank, access) != 3)
                die("bad .perm directive");
            if (bank > 255)
                die("permission bank out of range");
            if (strcmp(space, "code") == 0) {
                if (strcmp(access, "x") == 0)
                    code_perms[bank] = SQ_PERM_EXEC;
                else
                    die("unsupported code permission");
            } else if (strcmp(space, "data") == 0) {
                if (strcmp(access, "ro") == 0)
                    data_perms[bank] = SQ_PERM_READ;
                else if (strcmp(access, "rw") == 0)
                    data_perms[bank] = SQ_PERM_READ | SQ_PERM_WRITE;
                else
                    die("unsupported data permission");
            } else {
                die("permission target must be code or data");
            }
        } else if (strncmp(s, "subleq", 6) == 0 &&
                   (s[6] == 0 || s[6] == ' ' || s[6] == '\t' ||
                    s[6] == ',')) {
            char operands[3][128];
            const char *p = s + 6;
            int count = 0;
            if (kind != 0)
                die("subleq outside a code bank");
            while (count < 3) {
                const char *q;
                size_t n;
                skip_space(&p);
                if (*p == ',') {
                    p++;
                    skip_space(&p);
                }
                if (!*p)
                    break;
                q = p;
                while (*q && *q != ',' && *q != ' ' && *q != '\t')
                    q++;
                n = (size_t)(q - p);
                if (n == 0 || n >= sizeof(operands[0]))
                    die("bad banked operand");
                memcpy(operands[count], p, n);
                operands[count][n] = 0;
                count++;
                p = q;
            }
            if (count < 2)
                die("banked subleq needs at least two operands");
            if (count == 2) {
                struct bank *b = &banks[current_bank];
                snprintf(operands[2], sizeof(operands[2]), "%u:%u",
                         current_bank, (unsigned)(b->count + 3));
            }
            for (i = 0; i < 3; i++) {
                char *end;
                int64_t v;
                size_t off = banks[current_bank].count;
                errno = 0;
                v = strtoll(operands[i], &end, 0);
                if (!errno && *end == 0) {
                    banked_emit_word(banks, 0, current_bank, (uint32_t)v);
                } else {
                    banked_emit_word(banks, 0, current_bank, 0);
                    bank_add_patch(&patches, &patch_count, &patch_capacity,
                                   0, current_bank, off, operands[i]);
                }
            }
        } else if (strncmp(s, ".word", 5) == 0) {
            const char *p = s + 5;
            if (kind < 0)
                die(".word outside a bank");
            for (;;) {
                char expr[128];
                const char *q;
                size_t n;
                char *end;
                int64_t v;
                skip_space(&p);
                if (*p == ',') {
                    p++;
                    continue;
                }
                if (!*p)
                    break;
                q = p;
                while (*q && *q != ',')
                    q++;
                n = (size_t)(q - p);
                while (n && (p[n - 1] == ' ' || p[n - 1] == '\t'))
                    n--;
                if (n == 0 || n >= sizeof(expr))
                    die("bad .word expression");
                memcpy(expr, p, n);
                expr[n] = 0;
                errno = 0;
                v = strtoll(expr, &end, 0);
                if (!errno && *end == 0) {
                    banked_emit_word(banks, kind, current_bank, (uint32_t)v);
                } else {
                    size_t off = banks[(kind ? 256 : 0) + current_bank].count;
                    banked_emit_word(banks, kind, current_bank, 0);
                    bank_add_patch(&patches, &patch_count, &patch_capacity,
                                   kind, current_bank, off, expr);
                }
                p = q;
            }
        } else if (strncmp(s, ".align", 6) == 0) {
            char expr[128];
            uint32_t align;
            const char *p = s + 6;
            skip_space(&p);
            snprintf(expr, sizeof(expr), "%s", p);
            align = (uint32_t)eval_expr(&syms, trim(expr));
            if (align == 0 || (align & (align - 1)))
                die(".align needs a power of two");
            while (banks[(kind ? 256 : 0) + current_bank].count & (align - 1))
                banked_emit_word(banks, kind, current_bank, 0);
        } else if (strncmp(s, ".space", 6) == 0) {
            char expr[128];
            uint32_t count;
            const char *p = s + 6;
            skip_space(&p);
            snprintf(expr, sizeof(expr), "%s", p);
            count = (uint32_t)eval_expr(&syms, trim(expr));
            while (count--)
                banked_emit_word(banks, kind, current_bank, 0);
        } else {
            die("unknown banked directive: %s", s);
        }
    }
    fclose(f);
    free(line);

    for (i = 0; i < patch_count; i++) {
        struct bank *b;
        uint32_t value = (uint32_t)eval_expr(&syms, patches[i].expr);
        size_t off = patches[i].offset;
        unsigned bank = patches[i].bank;
        b = &banks[bank + (patches[i].data ? 256 : 0)];
        b->words[off] = value;
        free(patches[i].expr);
    }
    free(patches);
    if (is_mp && stream_count == 0)
        die("banked-mp image needs at least one .stream");
    if (!is_mp && stream_count != 0)
        die(".stream requires .model banked-mp");
    if (entry_expr)
        entry = (uint32_t)eval_expr(&syms, entry_expr);
    free(entry_expr);
    if (stream_count) {
        stream_entries = xmalloc(stream_count * sizeof(stream_entries[0]));
        for (i = 0; i < stream_count; i++) {
            stream_entries[i] =
                (uint32_t)eval_expr(&syms, stream_exprs[i]);
            free(stream_exprs[i]);
        }
    }
    free(stream_exprs);

    for (i = 0; i <= max_code; i++)
        if (banks[i].count > banks[i].declared)
            banks[i].declared = banks[i].count;
    for (i = 0; i <= max_data; i++)
        if (banks[256 + i].count > banks[256 + i].declared)
            banks[256 + i].declared = banks[256 + i].count;
    if (is_mp && (max_code >= 255 || max_data >= 255))
        die("banked-mp reserves bank 255");

    payload_size = 8 + 4 * (max_code + 1) + 4 * (max_data + 1);
    for (i = 0; i <= max_code; i++)
        payload_size += 4 * banks[i].declared;
    for (i = 0; i <= max_data; i++)
        payload_size += 4 * banks[256 + i].declared;
    if (is_mp)
        payload_size += 12 + 4 * stream_count +
                        4 * (max_code + 1) + 4 * (max_data + 1);
    payload = xmalloc(payload_size);
    sq_write32(payload + pos, max_code + 1);
    pos += 4;
    sq_write32(payload + pos, max_data + 1);
    pos += 4;
    for (i = 0; i <= max_code; i++) {
        sq_write32(payload + pos, (uint32_t)banks[i].declared);
        pos += 4;
    }
    for (i = 0; i <= max_data; i++) {
        sq_write32(payload + pos, (uint32_t)banks[256 + i].declared);
        pos += 4;
    }
    for (i = 0; i <= max_code; i++) {
        memcpy(payload + pos, banks[i].words,
               4 * banks[i].declared);
        pos += 4 * banks[i].declared;
    }
    for (i = 0; i <= max_data; i++) {
        memcpy(payload + pos, banks[256 + i].words,
               4 * banks[256 + i].declared);
        pos += 4 * banks[256 + i].declared;
    }
    if (is_mp) {
        uint32_t extension_size = 8 + 4 * stream_count +
                                  4 * (max_code + 1) +
                                  4 * (max_data + 1);
        sq_write32(payload + pos, extension_size);
        pos += 4;
        sq_write32(payload + pos, 0);
        pos += 4;
        sq_write32(payload + pos, (uint32_t)stream_count);
        pos += 4;
        for (i = 0; i < stream_count; i++) {
            sq_write32(payload + pos, stream_entries[i]);
            pos += 4;
        }
        for (i = 0; i <= max_code; i++) {
            sq_write32(payload + pos, code_perms[i]);
            pos += 4;
        }
        for (i = 0; i <= max_data; i++) {
            sq_write32(payload + pos, data_perms[i]);
            pos += 4;
        }
    }

    for (i = 0; i < 512; i++)
        free(banks[i].words);
    for (i = 0; i < syms.count; i++)
        free(syms.items[i].name);
    free(syms.items);
    free(stream_entries);

    memset(&img, 0, sizeof(img));
    memcpy(img.header.magic, SQ_MAGIC, SQ_MAGIC_SIZE);
    img.header.version = SQ_VERSION;
    img.header.model = is_mp ? SQ_MODEL_BANKED_MP : SQ_MODEL_BANKED;
    img.header.entry = is_mp ? 0 : entry;
    img.header.image_size = (uint32_t)payload_size;
    img.header.memory_size = 0;
    img.data = payload;
    return img;
}

static struct image assemble_streamed_file(const char *path)
{
    FILE *f = fopen(path, "r");
    char *line = NULL;
    size_t line_cap = 0;
    struct stream_bank banks[255] = {{0}};
    struct symbols syms = {0};
    struct streamed_patch *patches = NULL;
    size_t patch_count = 0, patch_capacity = 0;
    struct streamed_queue_config *queues = NULL;
    size_t queue_count = 0, queue_capacity = 0;
    struct streamed_local_config *locals = NULL;
    size_t local_count = 0, local_capacity = 0;
    uint32_t *local_banks = NULL;
    int has_context = 0;
    uint32_t context_base = 0;
    int strict_channels = 0;
    char **stream_exprs = NULL;
    size_t stream_count = 0, stream_capacity = 0;
    int is_streamed = 0;
    int extended_queues = 0;
    int have_bank = 0;
    unsigned current_bank = 0;
    unsigned max_bank = 0;
    uint32_t *stream_pcs = NULL;
    struct image img;
    uint64_t payload_size;
    uint8_t *payload;
    size_t pos = 0;
    unsigned i;

    if (!f)
        die("cannot open '%s': %s", path, strerror(errno));
    while (read_line(f, &line, &line_cap) >= 0) {
        char *s = trim(line);
        char *comment = strchr(s, ';');
        char *colon;
        if (comment)
            *comment = 0;
        s = trim(s);
        if (!*s)
            continue;

        colon = strchr(s, ':');
        {
            char *space = strpbrk(s, " \t");
            if (colon && (!space || colon < space)) {
                char *name_end = colon;
                char *name_start = s;
                char saved;
                if (!have_bank)
                    die("label '%s' outside a bank", name_start);
                while (name_end > name_start &&
                       (name_end[-1] == ' ' || name_end[-1] == '\t'))
                    name_end--;
                saved = *name_end;
                *name_end = 0;
                if (!is_ident_start((unsigned char)*name_start))
                    die("bad label '%s'", name_start);
                syms_add(&syms, name_start,
                         SQ_ADDR(current_bank,
                                 (uint32_t)banks[current_bank].size));
                *name_end = saved;
                s = trim(colon + 1);
                if (!*s)
                    continue;
            }
        }

        if (strncmp(s, ".model", 6) == 0) {
            const char *model = trim(s + 6);
            if (strcmp(model, "streamed") != 0)
                die("streamed file must use .model streamed");
            is_streamed = 1;
        } else if (strncmp(s, ".bank", 5) == 0 &&
                   (s[5] == 0 || s[5] == ' ' || s[5] == '\t')) {
            const char *p = s + 5;
            char *end;
            unsigned long bank;
            unsigned long long declared;
            if (!is_streamed)
                die(".model streamed must precede .bank");
            skip_space(&p);
            errno = 0;
            bank = strtoul(p, &end, 0);
            if (errno || end == p || bank >= SQ_LOCAL_BANK)
                die("bad streamed bank number");
            p = end;
            skip_space(&p);
            if (!*p)
                die("streamed .bank needs a byte size");
            errno = 0;
            declared = strtoull(p, &end, 0);
            if (errno || end == p || declared > UINT32_C(0x01000000))
                die("bad streamed bank size");
            while (*end == ' ' || *end == '\t')
                end++;
            if (*end)
                die("extra text after streamed .bank");
            if (banks[bank].declared_set &&
                banks[bank].declared != (size_t)declared)
                die("conflicting sizes for streamed bank %lu", bank);
            banks[bank].declared = (size_t)declared;
            banks[bank].declared_set = 1;
            current_bank = (unsigned)bank;
            have_bank = 1;
            if (current_bank > max_bank)
                max_bank = current_bank;
        } else if (strncmp(s, ".stream", 7) == 0 &&
                   (s[7] == 0 || s[7] == ' ' || s[7] == '\t')) {
            const char *p = s + 7;
            if (!is_streamed)
                die(".model streamed must precede .stream");
            skip_space(&p);
            if (!*p)
                die("missing stream entry");
            stream_add(&stream_exprs, &stream_count, &stream_capacity,
                       trim((char *)p));
        } else if (strncmp(s, ".perm", 5) == 0 &&
                   (s[5] == 0 || s[5] == ' ' || s[5] == '\t')) {
            char access[16];
            unsigned bank;
            uint32_t perms = 0;
            const char *q;
            if (!is_streamed)
                die(".model streamed must precede .perm");
            if (sscanf(s + 5, "%u %15s", &bank, access) != 2 || bank > 254)
                die("bad streamed .perm directive");
            if (strcmp(access, "ro") == 0) {
                perms = SQ_PERM_READ;
            } else {
                for (q = access; *q; q++) {
                    if (*q == 'r')
                        perms |= SQ_PERM_READ;
                    else if (*q == 'w')
                        perms |= SQ_PERM_WRITE;
                    else if (*q == 'x')
                        perms |= SQ_PERM_EXEC;
                    else
                        die("bad streamed permission '%s'", access);
                }
            }
            if (perms == 0)
                die("streamed bank permissions cannot be empty");
            banks[bank].perms = perms;
            banks[bank].perms_set = 1;
            if (bank > max_bank)
                max_bank = bank;
        } else if (strncmp(s, ".queue", 6) == 0 &&
                   (s[6] == 0 || s[6] == ' ' || s[6] == '\t')) {
            unsigned source, target, capacity, channel = 0;
            char extra;
            int fields;
            if (!is_streamed)
                die(".model streamed must precede .queue");
            fields = sscanf(s + 6, "%u %u %u %u %c",
                            &source, &target, &capacity, &channel, &extra);
            if (fields != 3 && fields != 4)
                die("bad streamed .queue directive");
            if (source > 63 || target > 63 ||
                capacity == 0 || capacity > 65536 ||
                channel >= SQ_MP_CHANNEL_COUNT)
                die("bad streamed .queue configuration");
            if (queue_count == queue_capacity) {
                queue_capacity = queue_capacity ? queue_capacity * 2 : 8;
                queues = xrealloc(queues,
                                  queue_capacity * sizeof(queues[0]));
            }
            queues[queue_count].channel = channel;
            queues[queue_count].source = source;
            queues[queue_count].target = target;
            queues[queue_count].capacity = capacity;
            queue_count++;
        } else if (strncmp(s, ".strict-channels", 16) == 0 &&
                   (s[16] == 0 || s[16] == ' ' || s[16] == '\t')) {
            if (!is_streamed)
                die(".model streamed must precede .strict-channels");
            strict_channels = 1;
        } else if (strncmp(s, ".local", 6) == 0 &&
                   (s[6] == 0 || s[6] == ' ' || s[6] == '\t')) {
            unsigned stream, bank;
            char extra;
            if (!is_streamed)
                die(".model streamed must precede .local");
            if (sscanf(s + 6, "%u %u %c", &stream, &bank, &extra) != 2)
                die("bad streamed .local directive");
            if (stream > 63 || bank >= SQ_LOCAL_BANK)
                die("bad streamed .local configuration");
            if (local_count == local_capacity) {
                local_capacity = local_capacity ? local_capacity * 2 : 8;
                locals = xrealloc(locals,
                                  local_capacity * sizeof(locals[0]));
            }
            locals[local_count].stream = stream;
            locals[local_count].bank = bank;
            local_count++;
        } else if (strncmp(s, ".context", 8) == 0 &&
                   (s[8] == 0 || s[8] == ' ' || s[8] == '\t')) {
            char expr[128];
            int64_t value;
            const char *p = s + 8;
            if (!is_streamed)
                die(".model streamed must precede .context");
            skip_space(&p);
            snprintf(expr, sizeof(expr), "%s", p);
            value = eval_expr(&syms, trim(expr));
            if (value < 0 || (uint64_t)value > SQ_OFFSET_MASK)
                die("bad streamed .context base");
            context_base = (uint32_t)value;
            has_context = 1;
        } else if (strncmp(s, "subleq", 6) == 0 &&
                   (s[6] == 0 || s[6] == ' ' || s[6] == '\t' ||
                    s[6] == ',')) {
            char operands[3][128];
            const char *p = s + 6;
            int count = 0;
            if (!have_bank)
                die("streamed subleq outside a bank");
            while (count < 3) {
                const char *q;
                size_t n;
                skip_space(&p);
                if (*p == ',') {
                    p++;
                    skip_space(&p);
                }
                if (!*p)
                    break;
                q = p;
                while (*q && *q != ',' && *q != ' ' && *q != '\t')
                    q++;
                n = (size_t)(q - p);
                if (n == 0 || n >= sizeof(operands[0]))
                    die("bad streamed operand");
                memcpy(operands[count], p, n);
                operands[count][n] = 0;
                count++;
                p = q;
            }
            skip_space(&p);
            if (*p && *p != ';')
                die("extra text after streamed instruction");
            if (count < 2)
                die("streamed subleq needs at least two operands");
            if (count == 2)
                snprintf(operands[2], sizeof(operands[2]), "%u:%u",
                         current_bank,
                         (unsigned)(banks[current_bank].size + 12));
            for (i = 0; i < 3; i++) {
                char *end;
                int64_t v;
                errno = 0;
                v = strtoll(operands[i], &end, 0);
                if (!errno && *end == 0) {
                    streamed_emit_word(&banks[current_bank], (uint32_t)v);
                } else {
                    size_t off = banks[current_bank].size;
                    streamed_emit_word(&banks[current_bank], 0);
                    streamed_add_patch(&patches, &patch_count,
                                       &patch_capacity, current_bank, off,
                                       operands[i]);
                }
            }
        } else if (strncmp(s, ".word", 5) == 0 &&
                   (s[5] == 0 || s[5] == ' ' || s[5] == '\t')) {
            const char *p = s + 5;
            if (!have_bank)
                die(".word outside a streamed bank");
            for (;;) {
                char expr[128];
                const char *q;
                size_t n;
                char *end;
                int64_t v;
                skip_space(&p);
                if (*p == ',') {
                    p++;
                    continue;
                }
                if (!*p)
                    break;
                q = p;
                while (*q && *q != ',')
                    q++;
                n = (size_t)(q - p);
                while (n && (p[n - 1] == ' ' || p[n - 1] == '\t'))
                    n--;
                if (n == 0 || n >= sizeof(expr))
                    die("bad streamed .word expression");
                memcpy(expr, p, n);
                expr[n] = 0;
                errno = 0;
                v = strtoll(expr, &end, 0);
                if (!errno && *end == 0) {
                    streamed_emit_word(&banks[current_bank], (uint32_t)v);
                } else {
                    size_t off = banks[current_bank].size;
                    streamed_emit_word(&banks[current_bank], 0);
                    streamed_add_patch(&patches, &patch_count,
                                       &patch_capacity, current_bank, off,
                                       expr);
                }
                p = q;
            }
        } else if (strncmp(s, ".align", 6) == 0) {
            char expr[128];
            uint32_t align;
            const char *p = s + 6;
            if (!have_bank)
                die(".align outside a streamed bank");
            skip_space(&p);
            snprintf(expr, sizeof(expr), "%s", p);
            align = (uint32_t)eval_expr(&syms, trim(expr));
            if (align == 0 || (align & (align - 1)))
                die(".align needs a power of two");
            while (banks[current_bank].size & (align - 1))
                streamed_emit_zeroes(&banks[current_bank], 1);
        } else if (strncmp(s, ".space", 6) == 0) {
            char expr[128];
            uint32_t count;
            const char *p = s + 6;
            if (!have_bank)
                die(".space outside a streamed bank");
            skip_space(&p);
            snprintf(expr, sizeof(expr), "%s", p);
            count = (uint32_t)eval_expr(&syms, trim(expr));
            streamed_emit_zeroes(&banks[current_bank], count);
        } else {
            die("unknown streamed directive: %s", s);
        }
    }
    fclose(f);
    free(line);

    for (i = 0; i < patch_count; i++) {
        struct stream_bank *bank = &banks[patches[i].bank];
        uint32_t value = (uint32_t)eval_expr(&syms, patches[i].expr);
        sq_write32(bank->data + patches[i].offset, value);
        free(patches[i].expr);
    }
    free(patches);
    if (!is_streamed)
        die("missing .model streamed");
    if (!have_bank)
        die("streamed image needs at least one .bank");
    if (stream_count == 0 || stream_count > 64)
        die("streamed image needs between 1 and 64 .stream entries");
    stream_pcs = xmalloc(stream_count * sizeof(*stream_pcs));
    for (i = 0; i < stream_count; i++) {
        stream_pcs[i] = (uint32_t)eval_expr(&syms, stream_exprs[i]);
        free(stream_exprs[i]);
    }
    free(stream_exprs);

    for (i = 0; i <= max_bank; i++) {
        if (!banks[i].declared_set)
            banks[i].declared = 0;
        if (banks[i].size > banks[i].declared)
            die("streamed bank %u exceeds its declared byte size", i);
        if (!banks[i].perms_set)
            banks[i].perms = SQ_PERM_READ | SQ_PERM_WRITE | SQ_PERM_EXEC;
    }
    for (i = 0; i < stream_count; i++) {
        uint32_t bank = SQ_BANK(stream_pcs[i]);
        uint32_t offset = SQ_OFFSET(stream_pcs[i]);
        if (bank > max_bank || (offset & 3u) != 0 ||
            (uint64_t)offset + 12u > banks[bank].declared)
            die("invalid streamed %u entry pc=%02" PRIx32 ":%06" PRIx32,
                i, bank, offset);
    }
    for (i = 0; i < queue_count; i++) {
        size_t j;
        if (queues[i].channel >= SQ_MP_CHANNEL_COUNT)
            die("streamed queue channel out of range");
        if (queues[i].source >= stream_count ||
            queues[i].target >= stream_count)
            die("streamed queue refers to an unknown stream");
        for (j = 0; j < i; j++)
            if (queues[i].channel == queues[j].channel &&
                queues[i].source == queues[j].source &&
                queues[i].target == queues[j].target)
                die("duplicate streamed queue");
        if (queues[i].channel)
            extended_queues = 1;
    }
    if (local_count) {
        if (local_count != stream_count)
            die("streamed .local must map every stream");
        local_banks = xmalloc(stream_count * sizeof(*local_banks));
        for (i = 0; i < stream_count; i++)
            local_banks[i] = UINT32_MAX;
        for (i = 0; i < local_count; i++) {
            if (locals[i].stream >= stream_count ||
                locals[i].bank > max_bank ||
                local_banks[locals[i].stream] != UINT32_MAX)
                die("invalid or duplicate streamed .local mapping");
            local_banks[locals[i].stream] = locals[i].bank;
        }
        for (i = 0; i < stream_count; i++)
            if (local_banks[i] == UINT32_MAX)
                die("incomplete streamed .local mapping");
    }
    if (has_context && !local_count)
        die("streamed .context requires .local mappings");

    payload_size = 8u + 4u * ((uint64_t)max_bank + 1u) +
                   4u * ((uint64_t)stream_count) +
                   4u * ((uint64_t)max_bank + 1u);
    for (i = 0; i <= max_bank; i++)
        payload_size += streamed_padded_size((uint32_t)banks[i].declared);
    if (queue_count || local_count || has_context || strict_channels) {
        payload_size += 12u +
                        (extended_queues ? 16u : 12u) *
                            (uint64_t)queue_count +
                        4u * (uint64_t)local_count +
                        (has_context ? 4u : 0u);
    }
    if (payload_size > UINT32_MAX)
        die("streamed image is too large");
    payload = xmalloc((size_t)payload_size);
    memset(payload, 0, (size_t)payload_size);
    sq_write32(payload + pos, max_bank + 1);
    pos += 4;
    sq_write32(payload + pos, (uint32_t)stream_count);
    pos += 4;
    for (i = 0; i <= max_bank; i++) {
        sq_write32(payload + pos, (uint32_t)banks[i].declared);
        pos += 4;
    }
    for (i = 0; i < stream_count; i++) {
        sq_write32(payload + pos, stream_pcs[i]);
        pos += 4;
    }
    for (i = 0; i <= max_bank; i++) {
        sq_write32(payload + pos, banks[i].perms);
        pos += 4;
    }
    for (i = 0; i <= max_bank; i++) {
        if (banks[i].size)
            memcpy(payload + pos, banks[i].data, banks[i].size);
        pos += streamed_padded_size((uint32_t)banks[i].declared);
    }
    if (queue_count || local_count || has_context || strict_channels) {
        sq_write32(payload + pos,
                   (uint32_t)(8u +
                              (extended_queues ? 16u : 12u) * queue_count +
                              4u * local_count +
                              (has_context ? 4u : 0u)));
        pos += 4;
        sq_write32(payload + pos,
                   (local_count ? SQ_STREAMED_EXT_LOCAL_BANKS : 0u) |
                   (has_context ? SQ_STREAMED_EXT_CONTEXT : 0u) |
                   (extended_queues ? SQ_STREAMED_EXT_CHANNELS : 0u) |
                   (strict_channels ?
                       SQ_STREAMED_EXT_STRICT_CHANNELS : 0u));
        pos += 4;
        sq_write32(payload + pos, (uint32_t)queue_count);
        pos += 4;
        for (i = 0; i < queue_count; i++) {
            if (extended_queues) {
                sq_write32(payload + pos, queues[i].channel);
                pos += 4;
            }
            sq_write32(payload + pos, queues[i].source);
            sq_write32(payload + pos + 4, queues[i].target);
            sq_write32(payload + pos + 8, queues[i].capacity);
            pos += 12;
        }
        for (i = 0; i < local_count; i++) {
            sq_write32(payload + pos, local_banks[i]);
            pos += 4;
        }
        if (has_context) {
            sq_write32(payload + pos, context_base);
            pos += 4;
        }
    }

    for (i = 0; i <= max_bank; i++)
        free(banks[i].data);
    free(stream_pcs);
    free(queues);
    free(locals);
    free(local_banks);
    for (i = 0; i < syms.count; i++)
        free(syms.items[i].name);
    free(syms.items);

    memset(&img, 0, sizeof(img));
    memcpy(img.header.magic, SQ_MAGIC, SQ_MAGIC_SIZE);
    img.header.version = SQ_VERSION;
    img.header.model = SQ_MODEL_STREAMED;
    img.header.entry = 0;
    img.header.image_size = (uint32_t)payload_size;
    img.header.memory_size = 0;
    img.data = payload;
    return img;
}

static void simd_add_patch(struct simd_patch **patches, size_t *count,
                           size_t *capacity, size_t offset,
                           const char *expr)
{
    if (*count == *capacity) {
        *capacity = *capacity ? *capacity * 2 : 16;
        *patches = xrealloc(*patches,
                            *capacity * sizeof((*patches)[0]));
    }
    (*patches)[*count].offset = offset;
    (*patches)[*count].expr = xstrdup(expr);
    (*count)++;
}

static struct image assemble_simd_file(const char *path)
{
    FILE *f = fopen(path, "r");
    char *line = NULL;
    size_t line_cap = 0;
    struct stream_bank code = {0};
    struct stream_bank lanes[SQ_SIMD_LANE_MAX] = {{0}};
    struct symbols syms = {0};
    struct simd_patch *patches = NULL;
    size_t patch_count = 0, patch_capacity = 0;
    char *entry_expr = NULL;
    uint32_t lane_count = 0;
    uint32_t code_declared = 0;
    uint32_t data_declared = 0;
    int have_model = 0;
    int have_code_size = 0;
    int have_data_size = 0;
    uint32_t entry = 0;
    uint64_t payload_size;
    uint8_t *payload;
    size_t pos = 0;
    uint32_t i;
    struct image img;

    if (!f)
        die("cannot open '%s': %s", path, strerror(errno));
    while (read_line(f, &line, &line_cap) >= 0) {
        char *s = trim(line);
        char *comment = strchr(s, ';');
        char *colon;

        if (comment)
            *comment = 0;
        s = trim(s);
        if (!*s)
            continue;

        colon = strchr(s, ':');
        {
            char *space = strpbrk(s, " \t");
            if (colon && (!space || colon < space)) {
                char *name_end = colon;
                char *name_start = s;
                char saved;
                if (!have_model)
                    die("simd label outside model");
                while (name_end > name_start &&
                       (name_end[-1] == ' ' || name_end[-1] == '\t'))
                    name_end--;
                saved = *name_end;
                *name_end = 0;
                if (!is_ident_start((unsigned char)*name_start))
                    die("bad simd label '%s'", name_start);
                syms_add(&syms, name_start, (uint32_t)code.size);
                *name_end = saved;
                s = trim(colon + 1);
                if (!*s)
                    continue;
            }
        }

        if (strncmp(s, ".model", 6) == 0) {
            if (strcmp(trim(s + 6), "simd") != 0)
                die("simd file must use .model simd");
            have_model = 1;
        } else if (strncmp(s, ".lanes", 6) == 0 &&
                   (s[6] == 0 || s[6] == ' ' || s[6] == '\t')) {
            const char *p = s + 6;
            char *end;
            unsigned long value;
            if (!have_model)
                die(".model simd must precede .lanes");
            if (lane_count != 0)
                die("duplicate simd .lanes directive");
            skip_space(&p);
            errno = 0;
            value = strtoul(p, &end, 0);
            if (errno || end == p || value == 0 ||
                value > SQ_SIMD_LANE_MAX)
                die("simd lane count must be 1..%u", SQ_SIMD_LANE_MAX);
            p = end;
            skip_space(&p);
            if (*p)
                die("extra text after simd .lanes");
            lane_count = (uint32_t)value;
        } else if (strncmp(s, ".code", 5) == 0 &&
                   (s[5] == 0 || s[5] == ' ' || s[5] == '\t')) {
            const char *p = s + 5;
            char *end;
            unsigned long long value;
            if (!have_model)
                die(".model simd must precede .code");
            skip_space(&p);
            errno = 0;
            value = strtoull(p, &end, 0);
            if (errno || end == p || value == 0 ||
                value > SQ_BANK_SIZE)
                die("bad simd code size");
            p = end;
            skip_space(&p);
            if (*p)
                die("extra text after simd .code");
            code_declared = (uint32_t)value;
            have_code_size = 1;
        } else if (strncmp(s, ".data", 5) == 0 &&
                   (s[5] == 0 || s[5] == ' ' || s[5] == '\t')) {
            const char *p = s + 5;
            char *end;
            unsigned long long value;
            if (!have_model)
                die(".model simd must precede .data");
            skip_space(&p);
            errno = 0;
            value = strtoull(p, &end, 0);
            if (errno || end == p || value == 0 ||
                value > SQ_BANK_SIZE)
                die("bad simd data size");
            p = end;
            skip_space(&p);
            if (*p)
                die("extra text after simd .data");
            data_declared = (uint32_t)value;
            have_data_size = 1;
        } else if (strncmp(s, ".entry", 6) == 0 &&
                   (s[6] == 0 || s[6] == ' ' || s[6] == '\t')) {
            const char *p = s + 6;
            if (!have_model)
                die(".model simd must precede .entry");
            skip_space(&p);
            if (!*p)
                die("missing simd entry");
            free(entry_expr);
            entry_expr = xstrdup(trim((char *)p));
        } else if (strncmp(s, ".var", 4) == 0 &&
                   (s[4] == 0 || s[4] == ' ' || s[4] == '\t')) {
            const char *p = s + 4;
            const char *name_start;
            const char *name_end;
            char name[128];
            size_t n;
            uint32_t lane;
            size_t offset;
            if (!have_model || lane_count == 0)
                die("simd .lanes must precede .var");
            if (!have_data_size)
                die(".data must precede simd .var");
            skip_space(&p);
            name_start = p;
            while (*p && *p != ' ' && *p != '\t')
                p++;
            name_end = p;
            n = (size_t)(name_end - name_start);
            if (n == 0 || n >= sizeof(name) ||
                !is_ident_start((unsigned char)*name_start))
                die("bad simd variable name");
            memcpy(name, name_start, n);
            name[n] = 0;
            offset = lanes[0].size;
            syms_add(&syms, name, (uint32_t)offset);
            for (lane = 0; lane < lane_count; lane++) {
                char *end;
                long long value;
                skip_space(&p);
                if (!*p)
                    die("simd .var needs one value per lane");
                errno = 0;
                value = strtoll(p, &end, 0);
                if (errno || end == p)
                    die("bad simd .var value");
                streamed_emit_word(&lanes[lane], (uint32_t)value);
                p = end;
            }
            skip_space(&p);
            if (*p)
                die("extra simd .var values");
        } else if (strncmp(s, "subleq", 6) == 0 &&
                   (s[6] == 0 || s[6] == ' ' || s[6] == '\t' ||
                    s[6] == ',')) {
            char operands[3][128];
            const char *p = s + 6;
            int count = 0;
            if (!have_model)
                die(".model simd must precede subleq");
            while (count < 3) {
                const char *q;
                size_t n;
                skip_space(&p);
                if (*p == ',') {
                    p++;
                    skip_space(&p);
                }
                if (!*p)
                    break;
                q = p;
                while (*q && *q != ',' && *q != ' ' && *q != '\t')
                    q++;
                n = (size_t)(q - p);
                if (n == 0 || n >= sizeof(operands[0]))
                    die("bad simd operand");
                memcpy(operands[count], p, n);
                operands[count][n] = 0;
                count++;
                p = q;
            }
            skip_space(&p);
            if (*p)
                die("extra text after simd instruction");
            if (count < 2)
                die("simd subleq needs at least two operands");
            if (count == 2)
                snprintf(operands[2], sizeof(operands[2]), "%u",
                         (unsigned)(code.size + 12));
            for (i = 0; i < 3; i++) {
                char *end;
                long long value;
                size_t offset = code.size;
                errno = 0;
                value = strtoll(operands[i], &end, 0);
                if (!errno && *end == 0) {
                    streamed_emit_word(&code, (uint32_t)value);
                } else {
                    streamed_emit_word(&code, 0);
                    simd_add_patch(&patches, &patch_count,
                                   &patch_capacity, offset, operands[i]);
                }
            }
        } else {
            die("unknown simd directive: %s", s);
        }
    }
    fclose(f);
    free(line);

    if (!have_model)
        die("missing .model simd");
    if (lane_count == 0)
        die("simd image needs .lanes");
    if (!have_code_size)
        die("simd image needs .code SIZE");
    if (!have_data_size)
        die("simd image needs .data SIZE");
    if (code.size > code_declared)
        die("simd code exceeds declared size");
    for (i = 0; i < lane_count; i++) {
        if (lanes[i].size > data_declared)
            die("simd lane %" PRIu32 " data exceeds declared size", i);
    }
    for (i = 0; i < patch_count; i++) {
        uint32_t value = (uint32_t)eval_expr(&syms, patches[i].expr);
        sq_write32(code.data + patches[i].offset, value);
        free(patches[i].expr);
    }
    free(patches);
    if (entry_expr) {
        entry = (uint32_t)eval_expr(&syms, entry_expr);
        free(entry_expr);
    }
    if ((entry & 3u) != 0 || (uint64_t)entry + 12u > code_declared)
        die("invalid simd entry pc");

    payload_size = 12u +
                   streamed_padded_size(code_declared) +
                   (uint64_t)lane_count *
                       streamed_padded_size(data_declared);
    if (payload_size > UINT32_MAX)
        die("simd image is too large");
    payload = xmalloc((size_t)payload_size);
    memset(payload, 0, (size_t)payload_size);
    sq_write32(payload + pos, lane_count);
    sq_write32(payload + pos + 4, code_declared);
    sq_write32(payload + pos + 8, data_declared);
    pos += 12;
    if (code.size)
        memcpy(payload + pos, code.data, code.size);
    pos += streamed_padded_size(code_declared);
    for (i = 0; i < lane_count; i++) {
        if (lanes[i].size)
            memcpy(payload + pos, lanes[i].data, lanes[i].size);
        pos += streamed_padded_size(data_declared);
    }
    if (pos != payload_size)
        die("internal simd image size mismatch");

    free(code.data);
    for (i = 0; i < SQ_SIMD_LANE_MAX; i++)
        free(lanes[i].data);
    for (i = 0; i < syms.count; i++)
        free(syms.items[i].name);
    free(syms.items);

    memset(&img, 0, sizeof(img));
    memcpy(img.header.magic, SQ_MAGIC, SQ_MAGIC_SIZE);
    img.header.version = SQ_VERSION;
    img.header.model = SQ_MODEL_SIMD;
    img.header.entry = entry;
    img.header.image_size = (uint32_t)payload_size;
    img.data = payload;
    return img;
}

static int source_is_banked(const char *path)
{
    FILE *f = fopen(path, "r");
    char *line = NULL;
    size_t cap = 0;
    int banked = 0;
    if (!f)
        return 0;
    while (read_line(f, &line, &cap) >= 0) {
        char *s = trim(line);
        char *comment = strchr(s, ';');
        if (comment)
            *comment = 0;
        s = trim(s);
        if (strncmp(s, ".model", 6) == 0) {
            const char *model = trim(s + 6);
            banked = strcmp(model, "banked") == 0 ||
                     strcmp(model, "banked-mp") == 0;
            break;
        }
    }
    free(line);
    fclose(f);
    return banked;
}

static int source_is_simd(const char *path)
{
    FILE *f = fopen(path, "r");
    char *line = NULL;
    size_t cap = 0;
    int simd = 0;
    if (!f)
        return 0;
    while (read_line(f, &line, &cap) >= 0) {
        char *s = trim(line);
        char *comment = strchr(s, ';');
        if (comment)
            *comment = 0;
        s = trim(s);
        if (strncmp(s, ".model", 6) == 0) {
            simd = strcmp(trim(s + 6), "simd") == 0;
            break;
        }
    }
    free(line);
    fclose(f);
    return simd;
}

static int source_is_streamed(const char *path)
{
    FILE *f = fopen(path, "r");
    char *line = NULL;
    size_t cap = 0;
    int streamed = 0;
    if (!f)
        return 0;
    while (read_line(f, &line, &cap) >= 0) {
        char *s = trim(line);
        char *comment = strchr(s, ';');
        if (comment)
            *comment = 0;
        s = trim(s);
        if (strncmp(s, ".model", 6) == 0) {
            const char *model = trim(s + 6);
            streamed = strcmp(model, "streamed") == 0;
            break;
        }
    }
    free(line);
    fclose(f);
    return streamed;
}

static struct image assemble_source(const char *path)
{
    if (source_is_simd(path))
        return assemble_simd_file(path);
    if (source_is_streamed(path))
        return assemble_streamed_file(path);
    return source_is_banked(path) ? assemble_banked_file(path)
                                  : assemble_file(path);
}

static void disasm(const struct image *img)
{
    uint32_t pc;
    for (pc = 0; (uint64_t)pc + 12 <= img->header.image_size; pc += 12) {
        uint32_t a = mem_read32(img->data, pc);
        uint32_t b = mem_read32(img->data, pc + 4);
        uint32_t c = mem_read32(img->data, pc + 8);
        printf("%08" PRIx32 ": subleq %08" PRIx32 " %08" PRIx32
               " %08" PRIx32 "\n", pc, a, b, c);
    }
}

static void disasm_banked(const struct image *img)
{
    const uint8_t *p = img->data;
    const uint8_t *end = img->data + img->header.image_size;
    uint32_t code_count = banked_u32(&p, end);
    uint32_t data_count = banked_u32(&p, end);
    uint32_t *sizes;
    uint32_t i;
    uint32_t j;

    if (code_count == 0 || code_count > 256 || data_count > 256)
        die("unsupported bank counts");
    sizes = xmalloc((code_count + data_count) * sizeof(*sizes));
    for (i = 0; i < code_count + data_count; i++)
        sizes[i] = banked_u32(&p, end);
    for (i = 0; i < code_count; i++) {
        uint64_t bytes = banked_bytes(sizes[i]);
        if (p > end || (uint64_t)(end - p) < bytes)
            die("truncated code bank");
        for (j = 0; j + 3 <= sizes[i]; j += 3) {
            uint32_t a = sq_read32(p + (size_t)j * 4);
            uint32_t b = sq_read32(p + (size_t)(j + 1) * 4);
            uint32_t c = sq_read32(p + (size_t)(j + 2) * 4);
            printf("%02" PRIx32 ":%06" PRIx32
                   ": subleq %08" PRIx32 " %08" PRIx32
                   " %08" PRIx32 "\n", i, j * 4, a, b, c);
        }
        p += (size_t)bytes;
    }
    for (i = 0; i < data_count; i++) {
        uint64_t bytes = banked_bytes(sizes[code_count + i]);
        if (p > end || (uint64_t)(end - p) < bytes)
            die("truncated data bank");
        printf("data %02" PRIx32 ":", i);
        for (j = 0; j < sizes[code_count + i] && j < 16; j++)
            printf(" %08" PRIx32,
                   sq_read32(p + (size_t)j * 4));
        putchar('\n');
        p += (size_t)bytes;
    }
    if (img->header.model == SQ_MODEL_BANKED_MP) {
        uint32_t extension_size;
        uint32_t flags;
        uint32_t core_count;
        const uint8_t *extension_end;

        extension_size = banked_u32(&p, end);
        if ((size_t)(end - p) < extension_size)
            die("truncated banked-mp trailer");
        extension_end = p + extension_size;
        flags = banked_u32(&p, extension_end);
        core_count = banked_u32(&p, extension_end);
        printf("scheduler flags=%" PRIx32 " cores=%" PRIu32 "\n",
               flags, core_count);
        for (i = 0; i < core_count; i++) {
            uint32_t entry = banked_u32(&p, extension_end);
            printf("core %" PRIu32 " pc=%02" PRIx32 ":%06" PRIx32 "\n",
                   i, SQ_BANK(entry), SQ_OFFSET(entry));
        }
        for (i = 0; i < code_count; i++)
            printf("perm code %02" PRIx32 "=%" PRIx32 "\n",
                   i, banked_u32(&p, extension_end));
        for (i = 0; i < data_count; i++)
            printf("perm data %02" PRIx32 "=%" PRIx32 "\n",
                   i, banked_u32(&p, extension_end));
    }
    free(sizes);
}

static void print_streamed_perms(uint32_t perms)
{
    putchar((perms & SQ_PERM_READ) ? 'r' : '-');
    putchar((perms & SQ_PERM_WRITE) ? 'w' : '-');
    putchar((perms & SQ_PERM_EXEC) ? 'x' : '-');
}

static void disasm_streamed(const struct image *img)
{
    struct streamed_image streamed = load_streamed_image(img);
    uint32_t i;

    for (i = 0; i < streamed.stream_count; i++)
        printf("stream %" PRIu32 " pc=%02" PRIx32 ":%06" PRIx32 "\n",
               i, SQ_BANK(streamed.stream_pcs[i]),
               SQ_OFFSET(streamed.stream_pcs[i]));
    if (streamed.strict_channels)
        puts("strict channels");
    for (i = 0; i < streamed.queue_count; i++) {
        printf("queue %" PRIu32 "->%" PRIu32 " capacity=%" PRIu32,
               streamed.queues[i].source, streamed.queues[i].target,
               streamed.queues[i].capacity);
        if (streamed.queues[i].channel)
            printf(" channel=%" PRIu32, streamed.queues[i].channel);
        putchar('\n');
    }
    if (streamed.local_banks)
        for (i = 0; i < streamed.stream_count; i++)
            printf("local stream %" PRIu32 " bank=%" PRIu32 "\n",
                   i, streamed.local_banks[i]);
    if (streamed.has_context)
        printf("context base=%06" PRIx32 "\n", streamed.context_base);
    if (streamed.has_shared)
        printf("shared bank=%" PRIu32 " size=%u\n",
               streamed.shared_bank,
               (unsigned)streamed.banks[streamed.shared_bank].size);
    if (streamed.has_shared2)
        printf("shared index=1 bank=%" PRIu32 " size=%u\n",
               streamed.shared_bank2,
               (unsigned)streamed.banks[streamed.shared_bank2].size);
    for (i = 0; i < streamed.bank_count; i++) {
        const struct stream_bank *bank = &streamed.banks[i];
        size_t offset;
        printf("bank %02" PRIx32 " size=%u perms=", i, (unsigned)bank->size);
        print_streamed_perms(bank->perms);
        putchar('\n');
        for (offset = 0; offset + 12 <= bank->size; offset += 4) {
            uint32_t a = sq_read32(bank->data + offset);
            uint32_t b = sq_read32(bank->data + offset + 4);
            uint32_t c = sq_read32(bank->data + offset + 8);
            printf("  %02" PRIx32 ":%06" PRIx32
                   ": subleq %08" PRIx32 " %08" PRIx32
                   " %08" PRIx32 "\n",
                   i, (uint32_t)offset, a, b, c);
        }
    }
    free_streamed_image(&streamed);
}

static void disasm_simd(const struct image *img)
{
    struct simd_image simd = load_simd_image(img);
    uint32_t pc;

    printf("simd lanes=%" PRIu32 " code=%" PRIu32
           " data=%" PRIu32 " entry=%08" PRIx32 "\n",
           simd.lane_count, simd.code_size, simd.data_size, simd.entry);
    for (pc = 0; (uint64_t)pc + 12u <= simd.code_size; pc += 12) {
        uint32_t a = sq_read32(simd.code + pc);
        uint32_t b = sq_read32(simd.code + pc + 4);
        uint32_t c = sq_read32(simd.code + pc + 8);
        printf("  %08" PRIx32 ": subleq %08" PRIx32 " %08" PRIx32
               " %08" PRIx32 "\n", pc, a, b, c);
    }
}

static struct image wrap_flat_as_streamed(const struct image *flat,
                                          uint32_t stream_count,
                                          int use_context,
                                          uint32_t context_base,
                                          const struct streamed_queue_config
                                              *queues,
                                          uint32_t queue_count,
                                          uint32_t shared_size,
                                          uint32_t shared2_size,
                                          int strict_channels)
{
    struct image out;
    uint64_t wrapped_size;
    uint32_t bank_count;
    uint32_t context_bank_count;
    uint32_t bank_size;
    uint32_t shared_bank = 0;
    uint32_t shared_directory_bank = 0;
    uint32_t shared_bank2 = 0;
    size_t padded_size;
    size_t padded_shared_size;
    size_t padded_shared2_size;
    size_t pos = 0;
    uint8_t *p;
    uint32_t i;
    int extended_queues = 0;
    int has_shared = shared_size != 0;
    int has_shared2 = shared2_size != 0;

    if (flat->header.model != SQ_MODEL_FLAT)
        die("wrap-streamed input must be a flat image");
    if (stream_count == 0 || stream_count > 64)
        die("wrap-streamed stream count must be 1..64");
    if (stream_count > 1 && !use_context)
        die("multi-stream wrapping requires --context");
    if (has_shared && !use_context)
        die("shared wrapping requires --context");
    if (has_shared && (shared_size < 4u || (shared_size & 3u) != 0))
        die("shared window size must be a positive multiple of 4");
    if (has_shared2 && !has_shared)
        die("second shared wrapping requires --shared");
    if (has_shared2 && (shared2_size < 4u || (shared2_size & 3u) != 0))
        die("second shared window size must be a positive multiple of 4");
    if (flat->header.image_size > flat->header.memory_size ||
        flat->header.memory_size > UINT32_C(0x01000000))
        die("flat image does not fit the unified zero bank");
    if ((flat->header.entry & 3u) != 0)
        die("flat entry PC must be 4-byte aligned for streamed wrapping");
    for (i = 0; i < queue_count; i++) {
        if (queues[i].channel >= SQ_MP_CHANNEL_COUNT ||
            queues[i].source >= stream_count ||
            queues[i].target >= stream_count)
            die("wrapped queue endpoint exceeds stream count");
        if (queues[i].channel)
            extended_queues = 1;
    }
    context_bank_count = use_context ? stream_count + 1 : 1;
    bank_count = context_bank_count +
                 (has_shared ? 2u : 0u) +
                 (has_shared2 ? 1u : 0u);
    shared_bank = stream_count + 1;
    shared_directory_bank = shared_bank + 1;
    shared_bank2 = shared_bank + 2;
    bank_size = flat->header.memory_size;
    padded_size = streamed_padded_size(bank_size);
    padded_shared_size = has_shared
        ? streamed_padded_size(shared_size) : 0;
    padded_shared2_size = has_shared2
        ? streamed_padded_size(shared2_size) : 0;
    wrapped_size = 8u + 4u * bank_count + 4u * stream_count +
                   4u * bank_count + context_bank_count * padded_size +
                   padded_shared_size +
                   (has_shared ? streamed_padded_size(
                       SQ_SHARED_DIRECTORY_SIZE) : 0u) +
                   padded_shared2_size;
    if (use_context || queue_count || has_shared || strict_channels)
        wrapped_size += 12u +
                        (extended_queues ? 16u : 12u) *
                            (uint64_t)queue_count +
                        4u * (use_context ? stream_count : 0) +
                        (use_context ? 4u : 0) +
                        (has_shared ? 4u : 0) +
                        (has_shared2 ? 4u : 0);
    if (wrapped_size > UINT32_MAX)
        die("wrapped image is too large");
    p = xmalloc((size_t)wrapped_size);
    memset(p, 0, (size_t)wrapped_size);
    sq_write32(p + pos, bank_count);
    pos += 4;
    sq_write32(p + pos, stream_count);
    pos += 4;
    for (i = 0; i < bank_count; i++) {
        uint32_t size = bank_size;
        if (has_shared && i == shared_bank)
            size = shared_size;
        else if (has_shared && i == shared_directory_bank)
            size = SQ_SHARED_DIRECTORY_SIZE;
        else if (has_shared2 && i == shared_bank2)
            size = shared2_size;
        sq_write32(p + pos, size);
        pos += 4;
    }
    for (i = 0; i < stream_count; i++) {
        sq_write32(p + pos, flat->header.entry);
        pos += 4;
    }
    for (i = 0; i < bank_count; i++) {
        uint32_t perms;
        if (has_shared && i == shared_bank)
            perms = SQ_PERM_READ | SQ_PERM_WRITE;
        else if (has_shared && i == shared_directory_bank)
            perms = SQ_PERM_READ;
        else if (has_shared2 && i == shared_bank2)
            perms = SQ_PERM_READ | SQ_PERM_WRITE;
        else
            perms = SQ_PERM_READ | SQ_PERM_WRITE | SQ_PERM_EXEC;
        sq_write32(p + pos, perms);
        pos += 4;
    }
    for (i = 0; i < bank_count; i++) {
        size_t size = bank_size;
        if (has_shared && i == shared_bank)
            size = shared_size;
        else if (has_shared && i == shared_directory_bank)
            size = SQ_SHARED_DIRECTORY_SIZE;
        else if (has_shared2 && i == shared_bank2)
            size = shared2_size;

        if (has_shared && i == shared_directory_bank) {
            sq_write32(p + pos, SQ_SHARED_DIRECTORY_MAGIC);
            sq_write32(p + pos + SQ_SHARED_DIRECTORY_COUNT_WORD * 4u,
                       has_shared2 ? SQ_SHARED_BANK_COUNT_MAX : 1u);
            sq_write32(p + pos + SQ_SHARED_DIRECTORY_SIZE0_WORD * 4u,
                       shared_size);
            sq_write32(p + pos + SQ_SHARED_DIRECTORY_SIZE1_WORD * 4u,
                       shared2_size);
        } else if (!(has_shared && i == shared_bank) &&
                   !(has_shared2 && i == shared_bank2)) {
            memcpy(p + pos, flat->data, flat->header.image_size);
        }
        pos += streamed_padded_size((uint32_t)size);
    }
    if (use_context || queue_count || has_shared || strict_channels) {
        sq_write32(p + pos,
                   8u + (extended_queues ? 16u : 12u) * queue_count +
                       4u * (use_context ? stream_count : 0) +
                       (use_context ? 4u : 0) +
                       (has_shared ? 4u : 0) +
                       (has_shared2 ? 4u : 0));
        pos += 4;
        sq_write32(p + pos,
                   (use_context ? (SQ_STREAMED_EXT_LOCAL_BANKS |
                                   SQ_STREAMED_EXT_CONTEXT) : 0u) |
                   (extended_queues ? SQ_STREAMED_EXT_CHANNELS : 0u) |
                   (has_shared ? SQ_STREAMED_EXT_SHARED : 0u) |
                   (has_shared2 ? SQ_STREAMED_EXT_SHARED2 : 0u) |
                   (strict_channels ?
                       SQ_STREAMED_EXT_STRICT_CHANNELS : 0u));
        pos += 4;
        sq_write32(p + pos, queue_count);
        pos += 4;
        for (i = 0; i < queue_count; i++) {
            if (extended_queues) {
                sq_write32(p + pos, queues[i].channel);
                pos += 4;
            }
            sq_write32(p + pos, queues[i].source);
            sq_write32(p + pos + 4, queues[i].target);
            sq_write32(p + pos + 8, queues[i].capacity);
            pos += 12;
        }
        if (use_context) {
            for (i = 0; i < stream_count; i++) {
                sq_write32(p + pos, i + 1);
                pos += 4;
            }
            sq_write32(p + pos, context_base);
            pos += 4;
        }
        if (has_shared) {
            sq_write32(p + pos, shared_bank);
            pos += 4;
        }
        if (has_shared2) {
            sq_write32(p + pos, shared_bank2);
            pos += 4;
        }
    }
    if (pos != wrapped_size)
        die("internal wrapped image size mismatch");

    memset(&out, 0, sizeof(out));
    memcpy(out.header.magic, SQ_MAGIC, SQ_MAGIC_SIZE);
    out.header.version = SQ_VERSION;
    out.header.model = SQ_MODEL_STREAMED;
    out.header.image_size = (uint32_t)wrapped_size;
    out.data = p;
    return out;
}

int main(int argc, char **argv)
{
#ifdef _WIN32
    _setmode(0, _O_BINARY);
    _setmode(1, _O_BINARY);
#endif
    streamed_trace_writes = getenv("SQVM_TRACE_WRITES") != NULL;
    if (argc < 2) {
        usage(stderr);
        return 2;
    }
    if (strcmp(argv[1], "asm") == 0) {
        const char *input;
        const char *output = NULL;
        struct image img;
        if (argc < 3) {
            usage(stderr);
            return 2;
        }
        input = argv[2];
        for (int i = 3; i < argc; i++) {
            if (strcmp(argv[i], "-o") == 0 && i + 1 < argc)
                output = argv[++i];
            else
                die("unknown option '%s'", argv[i]);
        }
        if (!output)
            die("assembler needs -o OUTPUT");
        img = assemble_source(input);
        write_image(output, &img);
        free(img.data);
        return 0;
    }
    if (strcmp(argv[1], "wrap-streamed") == 0) {
        const char *input;
        const char *output = NULL;
        uint32_t stream_count = 1;
        uint32_t context_base = 0;
        uint32_t shared_size = 0;
        uint32_t shared2_size = 0;
        struct streamed_queue_config *queues = NULL;
        size_t queue_count = 0;
        size_t queue_capacity = 0;
        int use_context = 0;
        int strict_channels = 0;
        struct image flat;
        struct image wrapped;
        if (argc < 3) {
            usage(stderr);
            return 2;
        }
        input = argv[2];
        for (int i = 3; i < argc; i++) {
            if (strcmp(argv[i], "-o") == 0 && i + 1 < argc)
                output = argv[++i];
            else if (strcmp(argv[i], "--streams") == 0 && i + 1 < argc)
                stream_count = (uint32_t)parse_u64(argv[++i], "stream count");
            else if (strcmp(argv[i], "--context") == 0 && i + 1 < argc) {
                uint64_t value =
                    parse_u64(argv[++i], "context base");
                if (value > SQ_OFFSET_MASK)
                    die("context base exceeds 24-bit offset");
                context_base = (uint32_t)value;
                use_context = 1;
            } else if (strcmp(argv[i], "--shared") == 0 && i + 1 < argc) {
                uint64_t value = parse_u64(argv[++i], "shared size");
                if (value == 0 || value > UINT32_C(0x01000000))
                    die("shared size must be 1..16 MiB");
                shared_size = (uint32_t)value;
            } else if (strcmp(argv[i], "--shared2") == 0 &&
                       i + 1 < argc) {
                uint64_t value = parse_u64(argv[++i], "second shared size");
                if (value == 0 || value > UINT32_C(0x01000000))
                    die("second shared size must be 1..16 MiB");
                shared2_size = (uint32_t)value;
            } else if (strcmp(argv[i], "--strict-channels") == 0) {
                strict_channels = 1;
            } else if (strcmp(argv[i], "--queue") == 0 && i + 1 < argc) {
                unsigned source, target, capacity, channel = 0;
                char extra;
                size_t j;
                int fields;
                fields = sscanf(argv[++i], "%u:%u:%u:%u%c",
                                &source, &target, &capacity, &channel,
                                &extra);
                if ((fields != 3 && fields != 4) ||
                    source > 63 || target > 63 ||
                    capacity == 0 || capacity > 65536 ||
                    channel >= SQ_MP_CHANNEL_COUNT)
                    die("bad wrapped queue '%s'", argv[i]);
                for (j = 0; j < queue_count; j++)
                    if (queues[j].channel == channel &&
                        queues[j].source == source &&
                        queues[j].target == target)
                        die("duplicate wrapped queue");
                if (queue_count == queue_capacity) {
                    queue_capacity = queue_capacity ? queue_capacity * 2 : 8;
                    queues = xrealloc(queues,
                                      queue_capacity * sizeof(queues[0]));
                }
                queues[queue_count].channel = channel;
                queues[queue_count].source = source;
                queues[queue_count].target = target;
                queues[queue_count].capacity = capacity;
                queue_count++;
            }
            else
                die("unknown option '%s'", argv[i]);
        }
        if (!output)
            die("wrap-streamed needs -o OUTPUT");
        flat = read_image(input);
        wrapped = wrap_flat_as_streamed(&flat, stream_count, use_context,
                                        context_base, queues,
                                        (uint32_t)queue_count, shared_size,
                                        shared2_size, strict_channels);
        write_image(output, &wrapped);
        free(flat.data);
        free(wrapped.data);
        free(queues);
        return 0;
    }
    if (strcmp(argv[1], "run") == 0) {
        const char *input;
        int trace = 0;
        int trace_json = 0;
        int profile = 0;
        uint32_t memory_size = 0;
        uint64_t limit = 0;
        struct image img;
        char **program_argv;
        int program_argc = 0;
        int options = 1;
        if (argc < 3) {
            usage(stderr);
            return 2;
        }
        input = argv[2];
        program_argv = xmalloc(sizeof(*program_argv) * (size_t)(argc + 1));
        program_argv[program_argc++] = (char *)input;
        for (int i = 3; i < argc; i++) {
            if (options && strcmp(argv[i], "--trace") == 0) {
                trace = 1;
            } else if (options && strcmp(argv[i], "--trace-json") == 0) {
                trace_json = 1;
            } else if (options && strcmp(argv[i], "--profile-json") == 0) {
                profile = 1;
            } else if (options && strcmp(argv[i], "--stats") == 0) {
                show_stats = 1;
            } else if (options && strcmp(argv[i], "--memory") == 0 &&
                       i + 1 < argc) {
                memory_size = (uint32_t)strtoul(argv[++i], NULL, 0);
            } else if (options && strcmp(argv[i], "--max-steps") == 0 &&
                       i + 1 < argc) {
                limit = parse_u64(argv[++i], "step limit");
                instruction_limit = limit;
            } else if (options && strcmp(argv[i], "--") == 0) {
                options = 0;
            } else {
                program_argv[program_argc++] = argv[i];
            }
        }
        img = read_image(input);
        streamed_trace_json = trace_json;
        profile_json = profile;
        int rc = run_image(&img, trace, memory_size, program_argc,
                           program_argv);
        free(program_argv);
        free(img.data);
        return rc;
    }
    if (strcmp(argv[1], "run-source") == 0) {
        const char *input;
        int trace = 0;
        int trace_json = 0;
        int profile = 0;
        struct image img;
        if (argc < 3) {
            usage(stderr);
            return 2;
        }
        input = argv[2];
        for (int i = 3; i < argc; i++) {
            if (strcmp(argv[i], "--trace") == 0)
                trace = 1;
            else if (strcmp(argv[i], "--trace-json") == 0)
                trace_json = 1;
            else if (strcmp(argv[i], "--profile-json") == 0)
                profile = 1;
            else if (strcmp(argv[i], "--stats") == 0)
                show_stats = 1;
            else if (strcmp(argv[i], "--max-steps") == 0 &&
                     i + 1 < argc)
                instruction_limit = parse_u64(argv[++i], "step limit");
            else
                die("unknown option '%s'", argv[i]);
        }
        img = assemble_source(input);
        streamed_trace_json = trace_json;
        profile_json = profile;
        char *program_argv[] = { (char *)input };
        int rc = run_image(&img, trace, 0, 1, program_argv);
        free(img.data);
        return rc;
    }
    if (strcmp(argv[1], "disasm") == 0) {
        struct image img;
        if (argc != 3) {
            usage(stderr);
            return 2;
        }
        img = read_image(argv[2]);
        if (img.header.model == SQ_MODEL_SIMD)
            disasm_simd(&img);
        else if (img.header.model == SQ_MODEL_STREAMED)
            disasm_streamed(&img);
        else if (img.header.model == SQ_MODEL_BANKED ||
            img.header.model == SQ_MODEL_BANKED_MP)
            disasm_banked(&img);
        else
            disasm(&img);
        free(img.data);
        return 0;
    }
    usage(stderr);
    return 2;
}
