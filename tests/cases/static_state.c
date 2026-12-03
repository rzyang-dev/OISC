#include "oisc.h"

static int global = 5;

int bump(void)
{
    static int local = 7;
    local = local + 1;
    global = global + 1;
    return global + local;
}

int main(void)
{
    int a = bump();
    int b = bump();
    return (a + b) & 255;
}
