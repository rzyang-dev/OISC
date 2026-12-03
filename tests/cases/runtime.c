#include "oisc.h"

int main(void)
{
    char text[16];

    oisc_strcpy(text, "runtime");
    puts(text);
    putint(42);
    putchar('\n');
    return 0;
}
