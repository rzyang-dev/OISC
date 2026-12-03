#include "oisc.h"

int main(void)
{
    volatile int minimum = -2147483647 - 1;
    volatile int one = 1;
    volatile int two = 2;
    volatile int three = 3;
    volatile int positive = 7;

    if (minimum / one != minimum)
        return 1;
    if (minimum % one != 0)
        return 2;
    if (positive / one != positive)
        return 3;
    if (positive % one != 0)
        return 4;
    if (minimum / two != -1073741824)
        return 5;
    if (minimum % two != 0)
        return 6;
    if (positive / two != 3)
        return 7;
    if (positive % two != 1)
        return 8;
    if (minimum / three != -715827882)
        return 9;
    if (minimum % three != -2)
        return 10;
    return 42;
}
