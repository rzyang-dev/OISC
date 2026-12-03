#include "oisc.h"

int main(void)
{
    int value = 0x11223344;
    unsigned char *bytes = (unsigned char *)&value;

    if (bytes[0] != 0x44 || bytes[1] != 0x33)
        return 1;
    if (bytes[2] != 0x22 || bytes[3] != 0x11)
        return 2;
    bytes[3] = 0x99;
    if (value != 0x99223344)
        return 3;
    return 42;
}
