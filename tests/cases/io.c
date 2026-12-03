#include "oisc.h"

int main(void)
{
    int a = 0;
    int b = 1;
    int i;
    int t;

    for (i = 0; i < 10; i++) {
        t = a + b;
        a = b;
        b = t;
    }

    putchar('0' + a / 10);
    putchar('0' + a % 10);
    putchar('\n');
    return 0;
}
