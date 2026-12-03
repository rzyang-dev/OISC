#include "oisc.h"

int main(void)
{
    volatile unsigned high_value = 0xffffffffu;
    volatile unsigned high_divisor = 0x80000000u;
    volatile unsigned edge_value = 0x80000000u;
    volatile unsigned edge_divisor = 0x7fffffffu;
    volatile unsigned one = 1u;
    volatile unsigned two = 2u;
    volatile unsigned three = 3u;

    if (high_value / one != high_value)
        return 1;
    if (high_value % one != 0u)
        return 2;
    if (high_value / high_divisor != 1u)
        return 3;
    if (high_value % high_divisor != 0x7fffffffu)
        return 4;
    if (edge_value / edge_divisor != 1u)
        return 5;
    if (edge_value % edge_divisor != 1u)
        return 6;
    if (high_value / two != 0x7fffffffu)
        return 7;
    if (high_value % two != 1u)
        return 8;
    if (high_value / three != 0x55555555u)
        return 9;
    if (high_value % three != 0u)
        return 10;
    return 42;
}
