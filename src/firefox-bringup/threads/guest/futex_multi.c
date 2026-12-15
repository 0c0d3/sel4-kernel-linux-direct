/* futex_multi.c -- raw futex parking with several waiters.
 * 3 threads increment `arrived` then FUTEX_WAIT on `word`; main yields
 * until they are in, sets word=1 and FUTEX_WAKE(3); threads then join.
 */
#define _GNU_SOURCE
#include <linux/futex.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <stdio.h>
#include <pthread.h>

static volatile int word;
static volatile int arrived[3];

static void *waiter(void *arg)
{
    long i = (long)arg;
    __sync_fetch_and_add((int *)&arrived[i], 1);
    int r = syscall(SYS_futex, &word, FUTEX_WAIT, 0, 0, 0, 0);
    printf("FUTEX_WAITER %ld r=%d\n", i, r);
    return 0;
}

int main(void)
{
    pthread_t t[3];
    for (long i = 0; i < 3; i++) pthread_create(&t[i], 0, waiter, (void *)i);
    for (int spin = 0; spin < 300; spin++) {
        int all = 1;
        for (int i = 0; i < 3; i++) if (!arrived[i]) all = 0;
        if (all && spin > 60) break;
        syscall(SYS_sched_yield);
    }
    __sync_lock_test_and_set(&word, 1);
    int n = (int)syscall(SYS_futex, &word, FUTEX_WAKE, 3, 0, 0, 0);
    printf("FUTEX_WOKE %d\n", n);
    for (int i = 0; i < 3; i++) pthread_join(t[i], 0);
    printf("FUTEX_MULTI_OK %d\n", n);
    return n == 3 ? 0 : 4;
}
