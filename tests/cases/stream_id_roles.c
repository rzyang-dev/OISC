#include "oisc.h"

static int burn(int value)
{
    if (value == 0)
        return 0;
    return burn(value - 1) + 1;
}

int main(void)
{
    int id = oisc_stream_id();
    putchar('0' + id);
    if (id == 0) {
        burn(64);
        return 0;
    }
    return 42;
}
