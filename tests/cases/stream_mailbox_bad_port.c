#include "oisc.h"

#ifndef BAD_PORT
#define BAD_PORT 0x02000000
#endif

int main(void)
{
    if (oisc_stream_id() == 0) {
        for (;;)
            ;
    }
#ifdef TEST_RECV
    oisc_recv(BAD_PORT);
#else
    oisc_send(1, BAD_PORT);
#endif
    return 0;
}
