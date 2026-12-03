#include "oisc.h"

int main(void)
{
    short a = 0x1234;
    short b = 0x5678;
    return ((a & 255) + (b & 255)) & 255;
}
