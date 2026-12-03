#include "oisc.h"

int check(unsigned char c, int x, signed char s, short h,
          unsigned short uh, _Bool b)
{
    if (c != 0x80 || x != 0x12345678)
        return 0;
    if (s != -128 || h != -32768 || uh != 65535 || b != 1)
        return 0;
    return 42;
}

unsigned char return_u8(void)
{
    return 0x80;
}

short return_s16(void)
{
    return -32768;
}

_Bool return_bool(void)
{
    return 2;
}

int main(void)
{
    volatile unsigned char c = 0x80;
    volatile int x = 0x12345678;
    volatile signed char s = -128;
    volatile short h = -32768;
    volatile unsigned short uh = 65535;
    volatile _Bool b = 1;
    int result;

    result = check(c, x, s, h, uh, b);
    if (result != 42)
        return result;
    if (return_u8() != 0x80 || return_s16() != -32768 || return_bool() != 1)
        return 1;
    return 42;
}
