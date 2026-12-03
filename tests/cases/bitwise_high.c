#include "oisc.h"

int main(void)
{
    volatile unsigned high = 0x80000000u;
    volatile unsigned all = 0xffffffffu;
    volatile unsigned one = 1u;
    volatile int neg_one = -1;
    int ok = 1;

    if ((high & all) != high)
        ok = 0;
    if ((high & neg_one) != (int)high)
        ok = 0;
    if ((high | one) != 0x80000001u)
        ok = 0;
    if ((high ^ all) != 0x7fffffffu)
        ok = 0;
    if ((~high) != 0x7fffffffu)
        ok = 0;
    return ok ? 42 : 0;
}
