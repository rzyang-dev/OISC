#include "oisc.h"

int compare_int(const void *a, const void *b)
{
    return *(const int *)a - *(const int *)b;
}

int main(void)
{
    int *values = (int *)malloc(6 * sizeof(int));
    int i;
    int sum;

    if (!values)
        return 1;
    values[0] = 9;
    values[1] = 2;
    values[2] = 7;
    values[3] = 1;
    values[4] = 8;
    values[5] = 3;
    qsort(values, 6, sizeof(int), compare_int);

    sum = 0;
    for (i = 0; i < 6; i = i + 1)
        sum = sum * 10 + values[i];
    free(values);
    return sum % 256;
}
