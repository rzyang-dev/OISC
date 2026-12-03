#include "oisc.h"

int main(void)
{
    volatile unsigned high = 0x80000001u;
    volatile int imin = -2147483647 - 1;
    volatile int count0 = 0;
    volatile int count1 = 1;
    volatile int count31 = 31;
    int ok = 1;

    if ((high >> count0) != 0x80000001u)
        ok = 0;
    if ((high >> count1) != 0x40000000u)
        ok = 0;
    if ((high >> count31) != 1u)
        ok = 0;
    if ((high << count1) != 2u)
        ok = 0;
    if ((1u << count31) != 0x80000000u)
        ok = 0;
    if ((imin >> count1) != -1073741824)
        ok = 0;
    if ((imin >> count31) != -1)
        ok = 0;
    return ok ? 42 : 0;
}
