#include "oisc.h"

_Bool global_bool;

int main(void)
{
    unsigned char *byte = (unsigned char *)&global_bool;
    _Bool local = 0;

    global_bool = 2;
    if (global_bool != 1 || *byte != 1)
        return 1;
    global_bool = 256;
    if (global_bool != 1 || *byte != 1)
        return 2;
    global_bool = 0;
    if (global_bool != 0 || *byte != 0)
        return 3;
    local = 2;
    if (local != 1)
        return 4;
    return 42;
}
