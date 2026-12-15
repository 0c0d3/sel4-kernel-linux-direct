/* pthread_test.c -- 4 threads increment a shared counter under a mutex,
 * then join.  Criterion line: PTHREAD_OK 4 400000 (default 100000 iters
 * per thread; an optional argv[1] overrides the iteration count for
 * quicker bring-up runs).
 * Build: gcc -O2 -pthread -o pthread_test pthread_test.c   (dynamic glibc)
 */
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>

#define NTHREADS 4
#define NITER    100000

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static volatile long counter;
static long niter = NITER;

static void *worker(void *arg)
{
    long id = (long)arg;
    for (long i = 0; i < niter; i++) {
        pthread_mutex_lock(&lock);
        counter++;
        pthread_mutex_unlock(&lock);
    }
    return (void *)(id * 10);
}

int main(int argc, char **argv)
{
    pthread_t th[NTHREADS];
    int created = 0, badjoin = 0;

    if (argc > 1) niter = atol(argv[1]);
    for (long i = 0; i < NTHREADS; i++) {
        int rc = pthread_create(&th[i], NULL, worker, (void *)(i + 1));
        if (rc != 0) { printf("PTHREAD_CREATE_FAIL idx=%ld rc=%d\n", i, rc); return 2; }
        created++;
    }
    for (int i = 0; i < NTHREADS; i++) {
        void *rv = NULL;
        int rc = pthread_join(th[i], &rv);
        long expect = (long)(i + 1) * 10;
        if (rc != 0 || (long)rv != expect) {
            printf("PTHREAD_JOIN_BAD idx=%d rc=%d rv=%ld expect=%ld\n", i, rc, (long)rv, expect);
            badjoin = 1;
        }
    }
    printf("PTHREAD_OK %d %ld\n", created, counter);
    if (counter != (long)NTHREADS * niter || badjoin) {
        printf("PTHREAD_VERIFY_FAIL counter=%ld badjoin=%d\n", counter, badjoin);
        return 3;
    }
    return 0;
}
