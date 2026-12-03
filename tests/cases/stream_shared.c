#include "oisc.h"

int main(void)
{
    unsigned *shared = (unsigned *)oisc_shared_base();

    if (oisc_shared_size() != 4096)
        return 1;
    if (oisc_stream_id() == 1) {
        shared[0] = 0x12345678;
        shared[1] = 0x9abcdef0;
        oisc_send(1, 0);
        oisc_halt();
        return 2;
    }
    if (oisc_recv(1) != 1)
        return 3;
    if (shared[0] != 0x12345678 || shared[1] != 0x9abcdef0)
        return 4;
    return 42;
}
