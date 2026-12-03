#include "oisc.h"

int main(void)
{
    if (oisc_stream_id() == 1) {
        if (oisc_send_channel(10, 0, 3) != 10)
            return 1;
        if (oisc_send_channel(20, 0, 3) != 20)
            return 2;
        if (oisc_send_channel(30, 0, 3) != 30)
            return 3;
    } else {
        if (oisc_recv_channel(1, 3) != 10)
            return 4;
        if (oisc_recv_channel(1, 3) != 20)
            return 5;
        if (oisc_recv_channel(1, 3) != 30)
            return 6;
    }
    return 42;
}
