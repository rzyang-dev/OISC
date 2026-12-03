#include "oisc.h"

int main(void)
{
    volatile int minimum = -2147483647 - 1;
    volatile int one = 1;
    volatile int positive = 7;

    if (minimum / one != minimum)
        return 1;
    if (minimum % one != 0)
        return 2;
    if (positive / one != positive)
        return 3;
    if (positive % one != 0)
        return 4;
    return 42;
}
