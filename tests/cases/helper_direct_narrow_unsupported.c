int __sq_ld8u(void *address);

int main(void)
{
    char value = 42;
    return __sq_ld8u(&value);
}
