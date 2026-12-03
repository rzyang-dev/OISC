struct S {
    char value;
};

int second_after_struct(struct S s, int value)
{
    return s.value == 1 ? value : 0;
}

int main(void)
{
    struct S s;
    s.value = 1;
    return second_after_struct(s, 41);
}
