#include "oisc.h"

int calls;

int f(int x)
{
    calls = calls + 1;
    return x;
}

int main(void)
{
    calls = 0;
    if (f(0) && f(1))
        return 1;
    if (f(1) || f(1)) {
        if (calls == 2)
            return 42;
    }
    return calls;
}
