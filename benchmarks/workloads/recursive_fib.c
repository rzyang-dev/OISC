/*
 * Recursive call, stack-frame, and return-value throughput.
 */

static unsigned fibonacci(unsigned n)
{
    if (n < 2u)
        return n;
    return fibonacci(n - 1u) + fibonacci(n - 2u);
}

int main(void)
{
    volatile unsigned small_n = 10u;
    volatile unsigned larger_n = 15u;
    unsigned small = fibonacci(small_n);
    unsigned larger = fibonacci(larger_n);

    if (small != 55u)
        return 1;
    if (larger != 610u)
        return 2;
    return 42;
}
