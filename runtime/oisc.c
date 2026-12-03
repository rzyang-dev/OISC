#include "oisc.h"

static unsigned heap_next = 0x00400000u;
static unsigned heap_limit = 0x00800000u;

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

void *memmove(void *dst, const void *src, unsigned n)
{
    char *d = (char *)dst;
    const char *s = (const char *)src;
    if (d < s) {
        while (n > 0) {
            *d = *s;
            d = d + 1;
            s = s + 1;
            n = n - 1;
        }
    } else {
        while (n > 0) {
            n = n - 1;
            d[n] = s[n];
        }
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

int atoi(const char *s)
{
    int sign = 1;
    int value = 0;

    while (*s == ' ' || *s == '\t' || *s == '\n')
        s = s + 1;
    if (*s == '-') {
        sign = -1;
        s = s + 1;
    } else if (*s == '+') {
        s = s + 1;
    }
    while (*s >= '0' && *s <= '9') {
        value = value * 10 + (*s - '0');
        s = s + 1;
    }
    return value * sign;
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

int putuint(unsigned value)
{
    char digits[12];
    int n = 0;

    do {
        digits[n++] = '0' + (value % 10);
        value = value / 10;
    } while (value);
    while (n > 0)
        putchar(digits[--n]);
    return 0;
}

int puthex(unsigned value)
{
    static const char hex[] = "0123456789abcdef";
    char digits[8];
    int i;

    for (i = 0; i < 8; i = i + 1) {
        digits[7 - i] = hex[value & 15];
        value = value >> 4;
    }
    for (i = 0; i < 8; i = i + 1)
        putchar(digits[i]);
    return 0;
}

int __oisc_arg(int index);

int printf(const char *fmt, ...)
{
    int arg = 1;

    while (*fmt) {
        if (*fmt != '%') {
            putchar(*fmt++);
            continue;
        }
        fmt = fmt + 1;
        if (!*fmt)
            break;
        if (*fmt == 'd' || *fmt == 'i') {
            putint(__oisc_arg(arg));
            arg = arg + 1;
        } else if (*fmt == 'u') {
            putuint((unsigned)__oisc_arg(arg));
            arg = arg + 1;
        } else if (*fmt == 'x') {
            puthex((unsigned)__oisc_arg(arg));
            arg = arg + 1;
        } else if (*fmt == 'c') {
            putchar(__oisc_arg(arg));
            arg = arg + 1;
        } else if (*fmt == 's') {
            const char *s = (const char *)__oisc_arg(arg);
            while (*s)
                putchar(*s++);
            arg = arg + 1;
        } else if (*fmt == '%') {
            putchar('%');
        } else {
            putchar('?');
        }
        fmt = fmt + 1;
    }
    return 0;
}

void *malloc(unsigned size)
{
    unsigned result;

    if (size == 0)
        size = 1;
    size = (size + 3u) & ~3u;
    if (size > heap_limit - heap_next)
        return 0;
    result = heap_next;
    heap_next = heap_next + size;
    return (void *)result;
}

void free(void *ptr)
{
    (void)ptr;
}

void *calloc(unsigned count, unsigned size)
{
    unsigned total = count * size;
    void *ptr = malloc(total);
    if (ptr)
        oisc_memset(ptr, 0, total);
    return ptr;
}

void qsort(void *base, unsigned count, unsigned size,
           int (*compare)(const void *, const void *))
{
    char *data = (char *)base;
    unsigned i;
    unsigned j;
    unsigned k;

    if (count < 2 || size == 0)
        return;

    for (i = 0; i < count; i = i + 1) {
        for (j = 0; j + 1 < count - i; j = j + 1) {
            char *a = data + j * size;
            char *b = a + size;
            if (compare(a, b) > 0) {
                for (k = 0; k < size; k = k + 1) {
                    char tmp = a[k];
                    a[k] = b[k];
                    b[k] = tmp;
                }
            }
        }
    }
}
