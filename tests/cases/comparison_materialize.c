#include "oisc.h"

static int both(int left, int right)
{
    return left == 1 && right == 4;
}

int main(void)
{
    volatile int truth = 42;
    volatile int zero = 0;
    volatile int small = 1;
    volatile int big = 2;
    int boolean = !!truth;
    int false_boolean = !!zero;
    int negated = !truth;
    int negated_compare = !(truth == 0);
    int boolean_compare = !!(truth == 42);
    int boolean_less = !!(small < big);
    int negated_less = !(small < big);

    if (boolean != 1)
        return 1;
    if (false_boolean != 0)
        return 2;
    if (negated != 0)
        return 3;
    if (negated_compare != 1)
        return 4;
    if (boolean_compare != 1)
        return 5;
    if (boolean_less != 1)
        return 6;
    if (negated_less != 0)
        return 7;
    if (!both(!!truth, 4))
        return 8;
    return 42;
}
