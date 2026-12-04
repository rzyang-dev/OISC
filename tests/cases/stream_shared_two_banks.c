#include "oisc.h"

int main(void)
{
    unsigned *p_bank0;
    unsigned *p_bank1;
    int id;

    if (oisc_shared_base_n(2) != 0 || oisc_shared_size_n(2) != 0)
        return 1;

    p_bank0 = (unsigned *)oisc_shared_base_n(0);
    p_bank1 = (unsigned *)oisc_shared_base_n(1);
    if (p_bank0 == 0 || p_bank1 == 0)
        return 2;
    if (oisc_shared_size_n(0) != 4096 || oisc_shared_size_n(1) != 2048)
        return 3;
    if (p_bank0 == p_bank1)
        return 4;

    id = oisc_stream_id();
    if (id == 1) {
        p_bank1[0] = 0x13572468u;
        p_bank1[1] = 0x0badf00du;
        if (oisc_send(1, 0) != 1)
            return 5;
        if (oisc_recv(0) != 7)
            return 6;
        if (p_bank0[0] != 0x24681357u ||
            p_bank0[1] != 0x0c0ffee0u)
            return 7;
        if (oisc_send(9, 0) != 9)
            return 8;
        oisc_halt();
        return 9;
    }

    if (id != 0)
        return 10;
    if (oisc_recv(1) != 1)
        return 11;
    if (p_bank1[0] != 0x13572468u ||
        p_bank1[1] != 0x0badf00du)
        return 12;
    p_bank0[0] = 0x24681357u;
    p_bank0[1] = 0x0c0ffee0u;
    if (p_bank0[0] == p_bank1[0] || p_bank0[1] == p_bank1[1])
        return 13;
    if (oisc_send(7, 1) != 7)
        return 14;
    if (oisc_recv(1) != 9)
        return 15;
    if (p_bank0[0] != 0x24681357u ||
        p_bank1[0] != 0x13572468u)
        return 16;
    return 42;
}
