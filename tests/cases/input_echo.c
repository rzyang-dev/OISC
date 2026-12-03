#include "oisc.h"

int main(void)
{
    int ch;

    while ((ch = getchar()) != '\n' && ch != 0)
        putchar(ch);
    return 0;
}
