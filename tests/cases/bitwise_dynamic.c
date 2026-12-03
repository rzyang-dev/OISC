#include "oisc.h"

int main(void)
{
    volatile int a = 65;
    volatile int b = 255;
    return ((a & b) + (a | b) + (a ^ b)) & 255;
}
