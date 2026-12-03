#include "oisc.h"

int main(void)
{
    volatile int imin = -2147483647 - 1;
    volatile int neg = -1;
    volatile int zero = 0;
    volatile int pos = 1;
    volatile int imax = 2147483647;
    volatile unsigned uz = 0u;
    volatile unsigned u1 = 1u;
    volatile unsigned umid = 0x7fffffffu;
    volatile unsigned uhigh = 0x80000000u;
    volatile unsigned umax = 0xffffffffu;
    int fail = 0;

    if (!(imin < neg && imin <= neg) && !fail)
        fail = 1;
    if (!(neg < zero && neg <= zero) && !fail)
        fail = 2;
    if (!(zero < pos && zero <= pos) && !fail)
        fail = 3;
    if (!(pos < imax && pos <= imax) && !fail)
        fail = 4;
    if (!(imax > zero && imax >= zero) && !fail)
        fail = 5;
    if (imin > zero && !fail)
        fail = 6;
    if (imin >= zero && !fail)
        fail = 7;
    if (imin == zero && !fail)
        fail = 8;
    if (!(imin != zero) && !fail)
        fail = 9;
    if (imin != imin && !fail)
        fail = 10;
    if (!imin && !fail)
        fail = 11;

    if (!(uz < u1 && uz <= u1) && !fail)
        fail = 12;
    if (!(umid < uhigh && umid <= uhigh) && !fail)
        fail = 13;
    if (!(uhigh < umax && uhigh <= umax) && !fail)
        fail = 14;
    if (!(u1 > uz && u1 >= uz) && !fail)
        fail = 15;
    if (!(umax > uhigh && umax >= uhigh) && !fail)
        fail = 16;
    if ((uhigh == uz || uhigh == u1) && !fail)
        fail = 17;
    if (uhigh != uhigh && !fail)
        fail = 18;

    return fail ? fail : 42;
}
