#include "oisc.h"

int main(void)
{
    volatile int a = -7;
    volatile int b = 2;
    volatile int c = 6;
    volatile int d = -2;
    int ok = 1;

    if (a / b != -3)
        ok = 0;
    if (c / d != -3)
        ok = 0;
    if (a % b != -1)
        ok = 0;
    if (c % d != 0)
        ok = 0;
    if (c * (-7) != -42)
        ok = 0;
    return ok ? 42 : 0;
}
