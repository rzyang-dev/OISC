#include "oisc.h"

int main(void)
{
    volatile int a = 65;
    volatile int b = 255;
    int and_value = a & b;
    int or_value = a | b;
    int xor_value = a ^ b;
    int total = and_value + or_value + xor_value;

    return total & 255;
}
