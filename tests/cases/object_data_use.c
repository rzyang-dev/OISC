extern int values[4];
extern int global_value;
extern int get_value(void);

int *middle = &values[1];
int (*getter)(void) = get_value;

int apply_data_relocs(void)
{
    *middle = *middle + 3;
    global_value = global_value + 4;
    return *middle + getter() + global_value;
}
