#include "oisc.h"

int main(void)
{
    int id = oisc_stream_id();
    putchar('0' + id);
    if (id == 1) {
        oisc_send(42, 0);
        oisc_halt();
        return 1;
    }
    return oisc_recv(1);
}
