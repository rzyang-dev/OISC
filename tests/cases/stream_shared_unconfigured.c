#include "oisc.h"

int main(void)
{
    if (oisc_stream_id() == 1) {
        oisc_halt();
        return 1;
    }

    if (oisc_shared_base_n(1) != 0)
        return 2;
    if (oisc_shared_size_n(1) != 0)
        return 3;
    if (oisc_shared_base_n(2) != 0)
        return 4;
    if (oisc_shared_size_n(2) != 0)
        return 5;
    if (oisc_shared_size_n(0) != 4096)
        return 6;
    return 42;
}
