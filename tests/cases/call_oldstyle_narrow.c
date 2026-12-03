#include "oisc.h"

int combine();

int combine(a, b, c)
int a;
int b;
int c;
{
    return a * 100 + b * 10 + c;
}

int main(void)
{
    volatile unsigned char narrow = 2;
    volatile short half = -3;
    return combine(narrow, half, 9) == 179 ? 42 : 1;
}
