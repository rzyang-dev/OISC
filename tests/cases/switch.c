#include "oisc.h"

int main(void)
{
    int x = 3;
    int sum = 0;

    switch (x) {
    case 1:
        sum = 1;
        break;
    case 3:
        sum = 30;
        /* fall through */
    case 4:
        sum = sum + 12;
        break;
    default:
        sum = 99;
    }
    return sum;
}
