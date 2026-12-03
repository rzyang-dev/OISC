#include "oisc.h"

int main(void)
{
    int *values = (int *)malloc(2 * sizeof(int));
    if (!values)
        return 1;
    values[0] = 20;
    values[1] = 22;
    free(values);
    return values[0] + values[1];
}
