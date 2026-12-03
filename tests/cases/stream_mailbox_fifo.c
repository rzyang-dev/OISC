#include "oisc.h"

int main(void)
{
    if (oisc_stream_id() == 1) {
        if (oisc_send(10, 0) != 10)
            return 1;
        if (oisc_send(20, 0) != 20)
            return 2;
        if (oisc_send(30, 0) != 30)
            return 3;
    } else {
        if (oisc_recv(1) != 10)
            return 4;
        if (oisc_recv(1) != 20)
            return 5;
        if (oisc_recv(1) != 30)
            return 6;
    }
    return 42;
}
