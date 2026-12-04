/*
 * Bitwise and shift throughput with dynamic rotate amounts.
 */

int main(void)
{
    volatile unsigned runtime_seed = 0x12345678u;
    volatile unsigned runtime_mask = 0x9e3779b9u;
    unsigned value = runtime_seed;
    unsigned mask = runtime_mask;
    unsigned checksum = 0u;
    unsigned i;

    for (i = 0u; i < 32u; i = i + 1u) {
        unsigned left = (i & 7u) + 1u;
        unsigned right = 32u - left;

        value = (value << left) | (value >> right);
        value = value ^ mask;
        value = value + 0x10203040u;
        value = value ^ ((value >> 13u) & 0xffffu);
        checksum = checksum + (value & 0xffffu);
    }

    if (value != 0xe80986f3u)
        return 1;
    if (checksum != 657185u)
        return 2;
    return 42;
}
