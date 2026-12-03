#include "oisc.h"

unsigned oisc_strlen(const char *s)
{
    unsigned n = 0;
    while (s[n])
        n = n + 1;
    return n;
}

void *oisc_memcpy(void *dst, const void *src, unsigned n)
{
    char *d = (char *)dst;
    const char *s = (const char *)src;
    while (n > 0) {
        *d = *s;
        d = d + 1;
        s = s + 1;
        n = n - 1;
    }
    return dst;
}

void *oisc_memset(void *dst, int value, unsigned n)
{
    char *d = (char *)dst;
    while (n > 0) {
        *d = value;
        d = d + 1;
        n = n - 1;
    }
    return dst;
}

int oisc_strcmp(const char *a, const char *b)
{
    while (*a && *a == *b) {
        a = a + 1;
        b = b + 1;
    }
    return (unsigned char)*a - (unsigned char)*b;
}

char *oisc_strcpy(char *dst, const char *src)
{
    char *result = dst;
    while ((*dst = *src) != 0) {
        dst = dst + 1;
        src = src + 1;
    }
    return result;
}

int puts(const char *s)
{
    while (*s)
        putchar(*s++);
    putchar('\n');
    return 0;
}

int putint(int value)
{
    char digits[12];
    int n = 0;
    unsigned v;

    if (value < 0) {
        putchar('-');
        v = (unsigned)(-value);
    } else {
        v = (unsigned)value;
    }

    do {
        digits[n++] = '0' + (v % 10);
        v = v / 10;
    } while (v);

    while (n > 0)
        putchar(digits[--n]);
    return 0;
}
