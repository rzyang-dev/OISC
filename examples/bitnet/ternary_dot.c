#include "oisc.h"

static int ternary_weight(unsigned packed, int index)
{
    unsigned code = (packed >> (2 * index)) & 3u;

    if (code == 1u)
        return 1;
    if (code == 2u)
        return -1;
    return 0;
}

int main(void)
{
    static const unsigned char packed_weights[4][2] = {
        { 0x61u, 0x60u },
        { 0x06u, 0x49u },
        { 0x94u, 0x24u },
        { 0x49u, 0x92u }
    };
    static const signed char activations[8] = {
        1, -2, 3, -4, 5, -6, 7, -8
    };
    static const int expected[4] = { -21, 0, -8, 9 };
    int result[4];
    int row;
    volatile int runtime_bias = 0;

    for (row = 0; row < 4; row++)
    {
        int column;
        int sum = 0;

        for (column = 0; column < 8; column++)
        {
            unsigned packed = packed_weights[row][column >> 2];
            int weight = ternary_weight(packed, column & 3);
            int activation = activations[column] + runtime_bias;

            if (weight > 0)
                sum += activation;
            else if (weight < 0)
                sum -= activation;
        }
        result[row] = sum;
        if (sum != expected[row])
            return 1;
    }

    printf("bitnet ternary dot: %d %d %d %d\n",
           result[0], result[1], result[2], result[3]);
    return 42;
}
