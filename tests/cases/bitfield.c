#include "oisc.h"

struct bits {
    unsigned low : 3;
    unsigned high : 5;
};

int main(void)
{
    struct bits value;
    value.low = 5;
    value.high = 17;
    return value.low + value.high;
}
