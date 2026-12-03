#ifndef OISC_ASSERT_H
#define OISC_ASSERT_H

void abort(void);

#define assert(expr) ((expr) ? (void)0 : abort())

#endif
