#include "oisc.h"

int main(void)
{
    unsigned char byte = 0x80;
    unsigned char short_bytes[2];
    short *half = (short *)short_bytes;

    short_bytes[0] = 0x00;
    short_bytes[1] = 0x80;
    if ((signed char)byte != -128)
        return 1;
    if ((unsigned char)(signed char)byte != 128)
        return 2;
    if (*half != -32768)
        return 3;
    *half = -1;
    if (short_bytes[0] != 0xff || short_bytes[1] != 0xff)
        return 4;
    return 42;
}
