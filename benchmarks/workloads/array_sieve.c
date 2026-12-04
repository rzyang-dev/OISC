/*
 * Array and scalar-memory traffic through a small Sieve of Eratosthenes.
 */

#define LIMIT 160u

int main(void)
{
    unsigned char composite[LIMIT];
    unsigned sum = 0u;
    unsigned count = 0u;
    unsigned i;
    unsigned j;
    volatile unsigned runtime_limit = LIMIT;

    for (i = 0u; i < runtime_limit; i = i + 1u)
        composite[i] = 0u;

    for (i = 2u; i < runtime_limit; i = i + 1u) {
        if (composite[i] == 0u) {
            sum = sum + i;
            count = count + 1u;
            for (j = i * i; j < runtime_limit; j = j + i)
                composite[j] = 1u;
        }
    }

    if (composite[0] != 0u || composite[4] != 1u || composite[157] != 0u)
        return 1;
    if (count != 37u)
        return 2;
    if (sum != 2584u)
        return 3;
    return 42;
}
