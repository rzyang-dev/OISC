/*
 * Integer arithmetic and loop throughput.
 *
 * The loop mixes addition, multiplication, division, and remainder while
 * keeping every intermediate value well inside 32-bit unsigned range.
 */

#define ITERATIONS 96u

int main(void)
{
    unsigned accumulator = 1u;
    unsigned checksum = 0u;
    unsigned i;
    volatile unsigned runtime_iterations = ITERATIONS;

    for (i = 1u; i <= runtime_iterations; i = i + 1u) {
        unsigned square_plus_bias = i * i + 17u;

        accumulator = (accumulator + square_plus_bias) % 997u;
        accumulator = (accumulator * 33u + i) % 1009u;
        accumulator = accumulator / 3u + accumulator % 7u;
        checksum = checksum + accumulator;
    }

    if (accumulator != 111u)
        return 1;
    if (checksum != 16173u)
        return 2;
    return 42;
}
