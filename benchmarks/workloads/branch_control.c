/*
 * Branch-heavy control flow through the Collatz trajectory of 27.
 *
 * All values remain below 10000, so 32-bit arithmetic is ample.
 */

int main(void)
{
    volatile unsigned runtime_seed = 27u;
    unsigned value = runtime_seed;
    unsigned peak = value;
    unsigned steps = 0u;

    while (value != 1u) {
        if (value % 2u == 0u)
            value = value / 2u;
        else
            value = value * 3u + 1u;

        if (value > peak)
            peak = value;
        steps = steps + 1u;
        if (steps > 1000u)
            return 1;
    }

    if (steps != 111u)
        return 2;
    if (peak != 9232u)
        return 3;
    return 42;
}
