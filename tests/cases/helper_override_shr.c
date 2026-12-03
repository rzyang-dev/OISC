#include "oisc.h"

int __sq_shr(int value, int count)
{
    (void)value;
    (void)count;
    return 0;
}

int main(void)
{
    volatile unsigned value = 0xffffffffu;
    volatile unsigned divisor = 2u;
    return value / divisor == 0x7fffffffu ? 42 : 1;
}
