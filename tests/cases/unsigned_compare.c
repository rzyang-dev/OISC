#include "oisc.h"

int main(void)
{
    volatile unsigned a = 0x80000000u;
    volatile unsigned b = 1u;
    volatile unsigned c = 7u;
    volatile unsigned d = 7u;

    return ((a > b) ? 1 : 0)
         + ((b < a) ? 2 : 0)
         + ((c <= d) ? 4 : 0)
         + ((c >= d) ? 8 : 0);
}
