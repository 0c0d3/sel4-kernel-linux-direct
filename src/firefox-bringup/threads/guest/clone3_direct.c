/* clone3_direct.c -- raw clone3(CLONE_THREAD|CLONE_VM|CLONE_SETTLS) test.
 * Static build (no F4 loader): isolates the thread syscall from ld.so.
 * Child enters child_entry on its own stack, sets a flag and exits (syscall 60).
 * Parent polls with usleep, then prints CLONE3_OK tid=<tid>.
 */
#define _GNU_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <unistd.h>
#include <sys/syscall.h>

#define CLONE_VM             0x00000100ULL
#define CLONE_FS             0x00000200ULL
#define CLONE_FILES          0x00000400ULL
#define CLONE_SIGHAND        0x00000800ULL
#define CLONE_THREAD         0x00010000ULL
#define CLONE_SYSVSEM        0x00040000ULL
#define CLONE_SETTLS         0x00080000ULL
#define CLONE_PARENT_SETTID  0x00100000ULL
#define CLONE_CHILD_CLEARTID 0x00200000ULL

struct clone_args {
    uint64_t flags, pidfd, child_tid, parent_tid, exit_signal;
    uint64_t stack, stack_size, tls, set_tid, set_tid_size, cgroup;
};

static volatile int child_ran;
static volatile int child_tid;
static unsigned char child_stack[65536] __attribute__((aligned(16)));

static void child_entry(void)
{
    child_ran = 1;
    syscall(SYS_exit, 0);
    for (;;) {}
}

/* child returns from clone3 with rax=0 and rsp=stack+stack_size;
 * [rsp] was pre-filled with child_entry, jump there (never returns). */
__attribute__((naked, noinline)) static long raw_clone3(void *args, unsigned long size)
{
    __asm__ volatile(
        "movl $435, %eax\n\t"
        "syscall\n\t"
        "testq %rax, %rax\n\t"
        "jne 1f\n\t"
        "jmp *(%rsp)\n\t"
        "1:\tret\n\t");
}

int main(void)
{
    unsigned long fs = 0;
    syscall(SYS_arch_prctl, 0x1003 /*ARCH_GET_FS*/, &fs, 0);

    int stack_words = (int)(sizeof(child_stack) / 8);
    *(uint64_t *)&child_stack[sizeof(child_stack) - 8] = (uint64_t)(uintptr_t)child_entry;

    struct clone_args a;
    for (unsigned i = 0; i < sizeof(a); i++) ((unsigned char *)&a)[i] = 0;
    a.flags = CLONE_VM | CLONE_FS | CLONE_FILES | CLONE_SIGHAND | CLONE_THREAD |
              CLONE_SYSVSEM | CLONE_SETTLS | CLONE_PARENT_SETTID | CLONE_CHILD_CLEARTID;
    a.child_tid  = (uint64_t)(uintptr_t)&child_tid;
    a.parent_tid = (uint64_t)(uintptr_t)&child_tid;
    a.stack      = (uint64_t)(uintptr_t)child_stack;
    a.stack_size = sizeof(child_stack) - 8;
    a.tls        = fs;

    long r = raw_clone3(&a, sizeof(a));
    if (r < 0) {
        printf("CLONE3_FAIL %ld\n", r);
        return 2;
    }
    for (int i = 0; i < 2000 && !child_ran; i++) usleep(1000);
    if (!child_ran) {
        printf("CLONE3_TIMEOUT tid=%ld\n", r);
        return 3;
    }
    printf("CLONE3_OK tid=%ld ctid=%d\n", r, child_tid);
    (void)stack_words;
    return 0;
}
