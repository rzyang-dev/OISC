#include "oisc.h"

int main(void)
{
    char a = -1;
    return ((unsigned char)a == 255 && (int)a == -1) ? 42 : 0;
}
