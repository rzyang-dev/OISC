#include "oisc.h"

int main(void)
{
    int id = oisc_stream_id();

    if (id == 0)
    {
        oisc_halt();
        return 1;
    }
    if (oisc_send_channel(42, 0, 2) != 42)
        return 2;
    oisc_halt();
    return 3;
}
