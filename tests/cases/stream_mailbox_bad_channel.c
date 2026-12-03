#include "oisc.h"

int main(void)
{
    if (oisc_stream_id() == 0) {
        for (;;)
            ;
    }
    oisc_send_channel(1, 0, 4);
    return 0;
}
