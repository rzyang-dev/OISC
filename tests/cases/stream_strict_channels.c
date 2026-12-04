#include "oisc.h"

int main(void)
{
    int id = oisc_stream_id();

    if (id == 1)
    {
        if (oisc_send_channel(42, 0, 2) != 42)
            return 1;
        oisc_halt();
        return 2;
    }
    if (oisc_recv_channel(1, 2) != 42)
        return 3;
    return 42;
}
