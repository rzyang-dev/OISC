/*
 * In-place array sorting with nested loops and indexed memory traffic.
 */

#define COUNT 16u

int main(void)
{
    int values[COUNT];
    unsigned i;
    unsigned sum = 0u;
    volatile unsigned runtime_count = COUNT;
    volatile int runtime_first = 31;

    values[0] = runtime_first;
    values[1] = -7;
    values[2] = 19;
    values[3] = 3;
    values[4] = 44;
    values[5] = 0;
    values[6] = -18;
    values[7] = 25;
    values[8] = 12;
    values[9] = 9;
    values[10] = -3;
    values[11] = 36;
    values[12] = 5;
    values[13] = -11;
    values[14] = 28;
    values[15] = 1;

    for (i = 1u; i < runtime_count; i = i + 1u) {
        int key = values[i];
        unsigned j = i;

        while (j > 0u && values[j - 1u] > key) {
            values[j] = values[j - 1u];
            j = j - 1u;
        }
        values[j] = key;
    }

    for (i = 0u; i < runtime_count; i = i + 1u) {
        if (i > 0u && values[i - 1u] > values[i])
            return 1;
        sum = sum + (unsigned)values[i];
    }

    if (values[0] != -18 || values[COUNT - 1u] != 44)
        return 2;
    if (sum != 174u)
        return 3;
    return 42;
}
