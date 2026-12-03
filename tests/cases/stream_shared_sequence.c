#include "oisc.h"

int main(void)
{
    static const unsigned values[4] = {
        0u,
        0xffffffffu,
        0x7fffffffu,
        0x80000000u,
    };
    unsigned *shared = (unsigned *)oisc_shared_base();
    int id = oisc_stream_id();
    int i;

    if (id == 1) {
        for (i = 0; i < 4; i = i + 1) {
            shared[0] = values[i];
            if (oisc_send(i + 1, 0) != i + 1)
                return 1;
            if (oisc_recv(0) != 100 + i)
                return 2;
        }
        oisc_halt();
        return 3;
    }

    for (i = 0; i < 4; i = i + 1) {
        if (oisc_recv(1) != i + 1)
            return 4;
        if (shared[0] != values[i])
            return 5;
        if (oisc_send(100 + i, 1) != 100 + i)
            return 6;
    }
    return 42;
}
