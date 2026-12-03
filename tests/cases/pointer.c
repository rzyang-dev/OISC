#include "oisc.h"

int global_value = 7;

int sum2(int *p)
{
    return p[0] + p[1];
}

int main(void)
{
    int a[2];
    int *p = a;
    a[0] = 20;
    p[1] = 15;
    return sum2(a) + global_value;
}
