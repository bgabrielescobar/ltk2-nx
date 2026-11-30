/* Thread labels are host diagnostics; Switch's pthread implementation has no
   GNU getname/setname exports. Scheduling still uses the real pthread API. */
#pragma once
#ifndef __ASSEMBLER__
#include <pthread.h>
#include <string.h>
#include <errno.h>
static inline int fb_pthread_getname(pthread_t thread, char* name, size_t size) {
    (void)thread;
    if (size < sizeof("falsebound")) return ERANGE;
    memcpy(name, "falsebound", sizeof("falsebound"));
    return 0;
}
static inline int fb_pthread_setname(pthread_t thread, const char* name) {
    (void)thread; (void)name;
    return 0;
}
#define pthread_getname_np fb_pthread_getname
#define pthread_setname_np fb_pthread_setname
#endif
