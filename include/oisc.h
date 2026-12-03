#ifndef OISC_H
#define OISC_H

int putchar(int c);
int getchar(void);
void exit(int status);

unsigned oisc_strlen(const char *s);
void *oisc_memcpy(void *dst, const void *src, unsigned n);
void *oisc_memset(void *dst, int value, unsigned n);
int oisc_strcmp(const char *a, const char *b);
char *oisc_strcpy(char *dst, const char *src);

int puts(const char *s);
int putint(int value);
void *malloc(unsigned size);
void free(void *ptr);
void *calloc(unsigned count, unsigned size);

#endif
