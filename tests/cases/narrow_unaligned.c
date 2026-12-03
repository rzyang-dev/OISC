#include "oisc.h"

int main(void)
{
    unsigned char bytes[6];
    unsigned short *half = (unsigned short *)(bytes + 1);

    bytes[0] = 0x11;
    bytes[1] = 0x22;
    bytes[2] = 0x33;
    bytes[3] = 0x44;
    bytes[4] = 0x55;
    bytes[5] = 0x66;
    if (*half != 0x3322)
        return 1;
    *half = 0x8877;
    if (bytes[0] != 0x11 || bytes[1] != 0x77 || bytes[2] != 0x88)
        return 2;
    if (bytes[3] != 0x44 || bytes[4] != 0x55 || bytes[5] != 0x66)
        return 3;
    return 42;
}
