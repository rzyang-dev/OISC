#include "oisc.h"

int main(void)
{
    if (oisc_stream_id() == 1) {
        if (oisc_send_channel(10, 0, 0) != 10)
            return 1;
        if (oisc_send_channel(20, 0, 3) != 20)
            return 2;
        oisc_halt();
        return 3;
    }
    if (oisc_recv_channel(1, 3) != 20)
        return 4;
    if (oisc_recv_channel(1, 0) != 10)
        return 5;
    return 42;
}
