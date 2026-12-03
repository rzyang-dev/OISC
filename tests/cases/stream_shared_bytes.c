#include "oisc.h"

int main(void)
{
    unsigned char *bytes = (unsigned char *)oisc_shared_base();
    unsigned short *words = (unsigned short *)(bytes + 80);
    int id = oisc_stream_id();

    if (id == 1) {
        bytes[64] = 'S';
        bytes[65] = 'U';
        bytes[66] = 'B';
        bytes[67] = 'L';
        bytes[68] = 'E';
        bytes[69] = 'Q';
        bytes[70] = 0;
        words[0] = 0xbeef;
        words[1] = 0x1234;
        oisc_send(1, 0);
        oisc_halt();
        return 1;
    }
    if (oisc_recv(1) != 1)
        return 2;
    if (bytes[64] != 'S' || bytes[65] != 'U' ||
        bytes[66] != 'B' || bytes[67] != 'L' ||
        bytes[68] != 'E' || bytes[69] != 'Q' ||
        bytes[70] != 0)
        return 3;
    if (words[0] != 0xbeef || words[1] != 0x1234)
        return 4;
    return 42;
}
