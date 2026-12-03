int __sq_mul(int a, int b)
{
    return a + b;
}

int main(void)
{
    volatile int a = 6;
    volatile int b = 7;

    return a * b;
}
