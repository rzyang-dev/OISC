#ifndef OISC_SUBLEQ_H
#define OISC_SUBLEQ_H

#include <stdint.h>

#define SQ_MAGIC "SUBLEQ1"
#define SQ_MAGIC_SIZE 8
#define SQ_VERSION 1u

#define SQ_MODEL_FLAT 0u
#define SQ_MODEL_BANKED 1u
#define SQ_MODEL_BANKED_MP 2u
#define SQ_MODEL_STREAMED 3u
#define SQ_MODEL_SIMD 4u
#define SQ_LOCAL_BANK 254u

#define SQ_IO_INPUT  UINT32_C(0xffffffff)
#define SQ_IO_OUTPUT UINT32_C(0xffffffff)
#define SQ_IO_EXIT   UINT32_C(0xfffffffe)
#define SQ_SIMD_OUTPUT_WORD UINT32_C(0xfffffffd)
#define SQ_SIMD_MASK_SET UINT32_C(0xfffffffc)
#define SQ_SIMD_MASK_GET UINT32_C(0xfffffffb)
#define SQ_SIMD_TERNARY_POS UINT32_C(0xfffffffa)
#define SQ_SIMD_TERNARY_NEG UINT32_C(0xfffffff9)
#define SQ_STREAM_ID UINT32_C(0xfffffff0)
#define SQ_SHARED_BASE UINT32_C(0xffffffd0)
#define SQ_SHARED_SIZE UINT32_C(0xffffffd1)

#define SQ_PERM_READ  UINT32_C(0x00000001)
#define SQ_PERM_WRITE UINT32_C(0x00000002)
#define SQ_PERM_EXEC  UINT32_C(0x00000004)

#define SQ_STREAMED_EXT_LOCAL_BANKS UINT32_C(0x00000001)
#define SQ_STREAMED_EXT_CONTEXT     UINT32_C(0x00000002)
#define SQ_STREAMED_EXT_CHANNELS    UINT32_C(0x00000004)
#define SQ_STREAMED_EXT_SHARED      UINT32_C(0x00000008)
#define SQ_STREAMED_EXT_SHARED2     UINT32_C(0x00000010)
#define SQ_STREAMED_EXT_STRICT_CHANNELS UINT32_C(0x00000020)

#define SQ_SHARED_BANK_COUNT_MAX 2u
#define SQ_SHARED_DIRECTORY_MAGIC UINT32_C(0x4f495343)
#define SQ_SHARED_DIRECTORY_WORDS 4u
#define SQ_SHARED_DIRECTORY_COUNT_WORD 1u
#define SQ_SHARED_DIRECTORY_SIZE0_WORD 2u
#define SQ_SHARED_DIRECTORY_SIZE1_WORD 3u
#define SQ_SHARED_DIRECTORY_SIZE (SQ_SHARED_DIRECTORY_WORDS * 4u)

#define SQ_MP_CHANNEL_COUNT 4u
#define SQ_MP_CHANNEL(core) \
    (UINT32_C(0xff000000) | (UINT32_C(core) & 0x3fu))
#define SQ_MP_CHANNEL_SELECT(core, channel) \
    (UINT32_C(0xff000000) | \
     (((UINT32_C(channel) & 0x3u) << 6)) | \
     (UINT32_C(core) & 0x3fu))
#define SQ_MP_CHANNEL_CORE(addr) ((uint32_t)(addr) & 0x3fu)
#define SQ_MP_CHANNEL_ID(addr) (((uint32_t)(addr) >> 6) & 0x3u)
#define SQ_IS_MP_CHANNEL(addr) (((uint32_t)(addr) & UINT32_C(0xffffffc0)) == \
                                UINT32_C(0xff000000))
#define SQ_IS_STREAM_CHANNEL(addr) \
    (((uint32_t)(addr) & UINT32_C(0xffffff00)) == UINT32_C(0xff000000))

#define SQ_DEFAULT_MEMORY_SIZE (16u * 1024u * 1024u)
#define SQ_SIMD_LANE_MAX 64u
#define SQ_ABI_ARGC_ADDR UINT32_C(0x00800000)
#define SQ_ABI_ARGV_ADDR UINT32_C(0x00800004)
#define SQ_COMMAND_LINE_BASE UINT32_C(0x00b00000)
#define SQ_BANK_SIZE UINT32_C(0x01000000)
#define SQ_BANK_MASK UINT32_C(0xff000000)
#define SQ_OFFSET_MASK UINT32_C(0x00ffffff)
#define SQ_BANK(addr) ((uint32_t)(addr) >> 24)
#define SQ_OFFSET(addr) ((uint32_t)(addr) & SQ_OFFSET_MASK)
#define SQ_ADDR(bank, offset) \
    (((uint32_t)(bank) << 24) | ((uint32_t)(offset) & SQ_OFFSET_MASK))

struct sq_header {
    char magic[SQ_MAGIC_SIZE];
    uint32_t version;
    uint32_t model;
    uint32_t entry;
    uint32_t image_size;
    uint32_t memory_size;
    uint32_t flags;
    uint32_t reserved[2];
};

static inline uint32_t sq_read32(const uint8_t *p)
{
    return (uint32_t)p[0]
         | (uint32_t)p[1] << 8
         | (uint32_t)p[2] << 16
         | (uint32_t)p[3] << 24;
}

static inline void sq_write32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

#endif
