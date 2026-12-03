#include "oisc.h"

static int combine(int a, int b, int c, ...)
{
    return a * 100 + b * 10 + c;
}

int main(void)
{
    volatile unsigned char narrow = 2;
    volatile short half = -3;
    return combine(narrow, half, 9, 77, 88) == 179 ? 42 : 1;
}
