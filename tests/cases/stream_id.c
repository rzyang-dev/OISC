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
    if (id == 0)
        return burn(64);
    return 42;
}
