#include "oisc.h"

struct pair {
    int x;
    int y;
};

int combine(int before, struct pair value, int after)
{
    return before + value.x + value.y + after;
}

int main(void)
{
    struct pair value;
    value.x = 20;
    value.y = 22;
    return combine(1, value, 2);
}
