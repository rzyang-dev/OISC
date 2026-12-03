#include "oisc.h"

int main(void)
{
    volatile int a = 0;
    volatile int b = 2;
    volatile int c = 2;

    return ((a == b) ? 1 : 0)
         + ((b == c) ? 2 : 0)
         + ((a != b) ? 4 : 0)
         + ((a < b) ? 8 : 0);
}
