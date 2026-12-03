#include "oisc.h"

int main(void)
{
    volatile int a = 65;
    volatile int b = 255;
    int result = 0;

    if ((a & b) == 65)
        result = result + 1;
    if ((a | b) == 255)
        result = result + 2;
    if ((a ^ b) == 190)
        result = result + 4;
    return result;
}
