#include "oisc.h"

int main(void)
{
    int *values = (int *)malloc(6 * sizeof(int));
    int i;
    int j;
    int tmp;
    int sum;

    if (!values)
        return 1;
    values[0] = 9;
    values[1] = 2;
    values[2] = 7;
    values[3] = 1;
    values[4] = 8;
    values[5] = 3;

    for (i = 0; i < 5; i = i + 1) {
        for (j = 0; j < 5 - i; j = j + 1) {
            if (values[j] > values[j + 1]) {
                tmp = values[j];
                values[j] = values[j + 1];
                values[j + 1] = tmp;
            }
        }
    }

    sum = 0;
    for (i = 0; i < 6; i = i + 1)
        sum = sum * 10 + values[i];
    free(values);
    return sum % 256;
}
