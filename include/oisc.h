#ifndef OISC_H
#define OISC_H

#define OISC_SHARED_BANK_COUNT_MAX 2u
#define OISC_SHARED_BANK_SIZE 0x01000000u
#define OISC_SHARED_DIRECTORY_MAGIC 0x4f495343u
#define OISC_SHARED_DIRECTORY_WORDS 4u
#define OISC_SHARED_DIRECTORY_INDEX 1u
#define OISC_SHARED_SECOND_BANK_INDEX 2u
#define OISC_SHARED_DIRECTORY_COUNT 1u
#define OISC_SHARED_DIRECTORY_SIZE0 2u
#define OISC_SHARED_DIRECTORY_SIZE1 3u

int putchar(int c);
int getchar(void);
void exit(int status);
int oisc_stream_id(void);
int oisc_send(int value, int target);
int oisc_recv(int source);
int oisc_send_channel(int value, int target, int channel);
int oisc_recv_channel(int source, int channel);
void *oisc_shared_base(void);
int oisc_shared_size(void);
void *oisc_shared_base_n(unsigned index);
int oisc_shared_size_n(unsigned index);
void oisc_halt(void);
unsigned oisc_strlen(const char *s);
void *oisc_memcpy(void *dst, const void *src, unsigned n);
void *memmove(void *dst, const void *src, unsigned n);
void *oisc_memset(void *dst, int value, unsigned n);
int oisc_strcmp(const char *a, const char *b);
int atoi(const char *s);
char *oisc_strcpy(char *dst, const char *src);

int puts(const char *s);
int putint(int value);
int putuint(unsigned value);
int puthex(unsigned value);
int printf(const char *fmt, ...);
void *malloc(unsigned size);
void free(void *ptr);
void *calloc(unsigned count, unsigned size);
void qsort(void *base, unsigned count, unsigned size,
           int (*compare)(const void *, const void *));

#endif
