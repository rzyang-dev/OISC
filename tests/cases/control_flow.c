#include "oisc.h"

int main(void)
{
    int i = 0;
    int sum = 0;

    do {
        i = i + 1;
        if (i == 3)
            continue;
        sum = sum + i;
    } while (i < 5);

    if (sum != 12)
        goto bad;
    return 42;
bad:
    return sum;
}
