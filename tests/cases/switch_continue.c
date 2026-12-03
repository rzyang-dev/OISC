int scan(const char *s)
{
    int sum = 0;
    while (*s) {
        if (*s == 'x') {
            s = s + 1;
            continue;
        }
        switch (*s) {
        case 'a':
            sum = sum + 1;
            break;
        case 'd':
            sum = sum + 2;
            break;
        default:
            sum = sum + 4;
        }
        s = s + 1;
    }
    return sum;
}

int main(void)
{
    return scan("adx");
}
