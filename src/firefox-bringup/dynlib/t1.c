/* t1 -- generic glibc dynamic app: libm + libpthread + libdl + libz + libc.
 * All four non-libc objects are served from the FF-FS disk image. */
#include <stdio.h>
#include <math.h>
#include <pthread.h>
#include <dlfcn.h>
static void *thr(void *a) { return a; }
int main(void)
{
    pthread_t t; pthread_create(&t, 0, thr, 0); pthread_join(t, 0);
    void *h = dlopen("libm.so.6", RTLD_LAZY);
    printf("T1 multi-lib app: sqrt(144)=%g dlopen(libm)=%p\n", sqrt(144.0), h);
    fflush(stdout);
    return 0;
}
