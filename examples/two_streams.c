#include "oisc.h"

int main(void)
{
    int message;

    if (oisc_stream_id() == 1)
    {
        oisc_send(42, 0);
        oisc_halt();
        return 0;
    }

    message = oisc_recv(1);
    printf("stream 1 sent %d to stream 0\n", message);
    return message;
}
