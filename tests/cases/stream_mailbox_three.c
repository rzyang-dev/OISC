#include "oisc.h"

int main(void)
{
    int id = oisc_stream_id();

    if (id == 0) {
        if (oisc_send(10, 1) != 10)
            return 1;
        if (oisc_recv(2) != 30)
            return 2;
    } else if (id == 1) {
        if (oisc_recv(0) != 10)
            return 3;
        if (oisc_send(20, 2) != 20)
            return 4;
    } else {
        if (oisc_recv(1) != 20)
            return 5;
        if (oisc_send(30, 0) != 30)
            return 6;
    }
    return 42;
}
