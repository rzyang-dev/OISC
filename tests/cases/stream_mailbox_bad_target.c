#include "oisc.h"

int main(void)
{
    if (oisc_stream_id() == 0) {
        for (;;)
            ;
    }
    oisc_send(1, 2);
    return 0;
}
