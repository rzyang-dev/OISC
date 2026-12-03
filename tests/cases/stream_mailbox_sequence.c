#include "oisc.h"

int main(void)
{
    int id = oisc_stream_id();

    if (id == 1) {
        if (oisc_send(20, 0) != 20)
            return 1;
        if (oisc_recv(0) != 22)
            return 2;
        if (oisc_send(0, 0) != 0)
            return 3;
        if (oisc_recv(0) != -7)
            return 4;
        if (oisc_send(99, 0) != 99)
            return 5;
        return 42;
    }

    if (oisc_recv(1) != 20)
        return 6;
    if (oisc_send(22, 1) != 22)
        return 7;
    if (oisc_recv(1) != 0)
        return 8;
    if (oisc_send(-7, 1) != -7)
        return 9;
    if (oisc_recv(1) != 99)
        return 10;
    return 42;
}
