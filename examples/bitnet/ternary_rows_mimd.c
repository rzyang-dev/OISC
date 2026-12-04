#include "oisc.h"

static const unsigned char packed_weights[4][2] = {
    { 0x61u, 0x60u },
    { 0x06u, 0x49u },
    { 0x94u, 0x24u },
    { 0x49u, 0x92u }
};

static const signed char activations[8] = {
    1, -2, 3, -4, 5, -6, 7, -8
};

static int compute_row(int row)
{
    int column;
    int sum = 0;
    volatile int runtime_bias = 0;

    for (column = 0; column < 8; column++)
    {
        unsigned packed = packed_weights[row][column >> 2];
        unsigned code = (packed >> (2 * (column & 3))) & 3u;
        int weight = code == 1u ? 1 : code == 2u ? -1 : 0;
        int activation = activations[column] + runtime_bias;

        if (weight > 0)
            sum += activation;
        else if (weight < 0)
            sum -= activation;
    }
    return sum;
}

int main(void)
{
    static const int expected[4] = { -21, 0, -8, 9 };
    int id = oisc_stream_id();
    int result[4];

    if (id != 0)
    {
        result[id] = compute_row(id);
        if (result[id] != expected[id])
            return 1;
        if (oisc_send(result[id], 0) != result[id])
            return 2;
        oisc_halt();
        return 3;
    }

    result[0] = compute_row(0);
    result[1] = oisc_recv(1);
    result[2] = oisc_recv(2);
    result[3] = oisc_recv(3);
    if (result[0] != expected[0] ||
        result[1] != expected[1] ||
        result[2] != expected[2] ||
        result[3] != expected[3])
        return 4;

    printf("bitnet mimd rows: %d %d %d %d\n",
           result[0], result[1], result[2], result[3]);
    return 42;
}
