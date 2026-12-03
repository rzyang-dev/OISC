#include "oisc.h"

int main(void)
{
    volatile long long left = 1;
    volatile long long right = 2;
    return left < right;
}
