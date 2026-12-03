#include "oisc.h"

int main(void)
{
    int x = 0x11223344;
    char *p = (char *)&x;
    p[0] = 0x55;
    p[1] = 0x66;
    return (x >> 8) & 255;
}
