#include "oisc.h"

#ifndef ITEM_COUNT
#define ITEM_COUNT 8
#endif

int main(void)
{
    unsigned *shared = (unsigned *)oisc_shared_base();
    int id = oisc_stream_id();
    int i;

    if (id == 1) {
        for (i = 0; i < ITEM_COUNT; i = i + 1) {
            unsigned value = (unsigned)i + 1u;
            shared[i] = value;
            if (oisc_send_channel(i + 1, 0, 0) != i + 1)
                return 1;
        }
        for (i = 0; i < ITEM_COUNT; i = i + 1) {
            if (oisc_recv_channel(0, 1) != i + 1)
                return 2;
        }
        return 42;
    }

    for (i = 0; i < ITEM_COUNT; i = i + 1) {
        int token = oisc_recv_channel(1, 0);
        int index = token - 1;
        unsigned expected = (unsigned)index + 1u;
        if (token < 1 || token > ITEM_COUNT)
            return 3;
        if (shared[index] != expected)
            return 4;
        if (oisc_send_channel(token, 1, 1) != token)
            return 5;
    }
    oisc_halt();
    return 6;
}
