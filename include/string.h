#ifndef OISC_STRING_H
#define OISC_STRING_H

#ifndef NULL
#define NULL ((void *)0)
#endif

unsigned strlen(const char *s);
int strcmp(const char *a, const char *b);
int strncmp(const char *a, const char *b, unsigned n);
char *strcpy(char *dst, const char *src);
char *strncpy(char *dst, const char *src, unsigned n);
char *strcat(char *dst, const char *src);
char *strchr(const char *s, int ch);
char *strrchr(const char *s, int ch);
void *memcpy(void *dst, const void *src, unsigned n);
void *memmove(void *dst, const void *src, unsigned n);
void *memset(void *dst, int value, unsigned n);
int memcmp(const void *a, const void *b, unsigned n);

#endif
