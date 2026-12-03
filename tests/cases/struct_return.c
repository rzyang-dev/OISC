#include "oisc.h"

struct pair {
    int x;
    int y;
};

struct pair make_pair(void)
{
    struct pair value;
    value.x = 20;
    value.y = 22;
    return value;
}

int main(void)
{
    struct pair value = make_pair();
    return value.x + value.y;
}
