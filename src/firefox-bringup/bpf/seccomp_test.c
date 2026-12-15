/* seccomp_test.c -- seccomp-BPF actions on the seL4 Linux personality.
 *
 * Every filter runs in a forked child so the parent test harness stays
 * unfiltered; the parent prints the OK marker after reaping the child.
 * Build: gcc -O2 -static -no-pie -pthread -o seccomp_test seccomp_test.c
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <signal.h>
#include <stdint.h>
#include <stddef.h>
#include <sys/wait.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <pthread.h>
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <linux/audit.h>

static void say(const char *s) { (void)!write(1, s, strlen(s)); }
/* glibc's getpid wrapper is an "infallible" syscall: it does not set errno,
 * so go through syscall() (which does) to observe negative returns. */
static long sc_getpid(void) { return syscall(SYS_getpid); }
static long sc_getppid(void) { return syscall(SYS_getppid); }
static void esay(const char *s) { (void)!write(2, s, strlen(s)); }

/* install: PR_SET_NO_NEW_PRIVS then seccomp(SET_MODE_FILTER, 0, prog) */
static int install(struct sock_filter *f, unsigned n)
{
    struct sock_fprog prog = { .len = (unsigned short)n, .filter = f };
    if (prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) != 0) return -1;
    return (int)syscall(SYS_seccomp, SECCOMP_SET_MODE_FILTER, 0, &prog);
}

/* ---- filters ---- */
/* A: default ALLOW, getpid -> ERRNO(EPERM) */
static struct sock_filter filt_getpid_errno[] = {
    BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, nr)),
    BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_getpid, 0, 1),
    BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | (EPERM & SECCOMP_RET_DATA)),
    BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
};
/* B: arch guard (wrong arch -> KILL_PROCESS), write(fd==1) -> ERRNO(EPERM) */
static struct sock_filter filt_arch_arg[] = {
    BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, arch)),
    BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, AUDIT_ARCH_X86_64, 1, 0),
    BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS),
    BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, nr)),
    BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_write, 0, 3),
    BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, args[0])),
    BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, 1, 0, 1),
    BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | (EPERM & SECCOMP_RET_DATA)),
    BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
};
/* C/ckill: getppid -> KILL_PROCESS (SIGSYS) */
static struct sock_filter filt_getppid_kill[] = {
    BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, nr)),
    BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_getppid, 0, 1),
    BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS),
    BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
};
/* KT: getppid -> KILL_THREAD */
static struct sock_filter filt_getppid_kthread[] = {
    BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, nr)),
    BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_getppid, 0, 1),
    BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_THREAD),
    BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
};
/* D: getppid -> LOG (allowed, logged by the dispatcher) */
static struct sock_filter filt_getppid_log[] = {
    BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, nr)),
    BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_getppid, 0, 1),
    BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_LOG),
    BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
};
/* TR: getppid -> TRAP (SIGSYS; handler delivery unsupported -> fatal) */
static struct sock_filter filt_getppid_trap[] = {
    BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, nr)),
    BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_getppid, 0, 1),
    BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_TRAP),
    BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
};
/* TR: getppid -> TRACE (no tracer -> ENOSYS) and UNK: unknown action */
static struct sock_filter filt_getppid_trace[] = {
    BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, nr)),
    BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_getppid, 0, 1),
    BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_TRACE),
    BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
};
static struct sock_filter filt_getppid_unknown[] = {
    BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, nr)),
    BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_getppid, 0, 1),
    BPF_STMT(BPF_RET | BPF_K, 0x00010000),          /* unknown action */
    BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
};
/* second getpid filter: same action class, different data (stacking) */
static struct sock_filter filt_getpid_errno2[] = {
    BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, nr)),
    BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_getpid, 0, 1),
    BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | (EACCES & SECCOMP_RET_DATA)),
    BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
};
/* LEN: A = sizeof(seccomp_data) must be 64 */
static struct sock_filter filt_len[] = {
    BPF_STMT(BPF_LD | BPF_W | BPF_LEN, 0),
    BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, (uint32_t)sizeof(struct seccomp_data), 0, 1),
    BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
    BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS),
};
/* ALU: for getpid(39) run the whole ALU chain, result must be 0; any other
 * syscall is allowed.  Exercises LSH RSH ADD SUB MUL DIV MOD OR AND XOR NEG. */
static struct sock_filter filt_alu[] = {
    BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, nr)),
    BPF_STMT(BPF_ALU | BPF_LSH | BPF_K, 1),
    BPF_STMT(BPF_ALU | BPF_RSH | BPF_K, 1),
    BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, 39, 0, 10),   /* not getpid -> 14 ALLOW */
    BPF_STMT(BPF_ALU | BPF_ADD | BPF_K, 1),
    BPF_STMT(BPF_ALU | BPF_SUB | BPF_K, 1),
    BPF_STMT(BPF_ALU | BPF_MUL | BPF_K, 2),
    BPF_STMT(BPF_ALU | BPF_DIV | BPF_K, 2),
    BPF_STMT(BPF_ALU | BPF_MOD | BPF_K, 40),
    BPF_STMT(BPF_ALU | BPF_OR  | BPF_K, 0x100),
    BPF_STMT(BPF_ALU | BPF_AND | BPF_K, 0xff),
    BPF_STMT(BPF_ALU | BPF_XOR | BPF_K, 0x27),
    BPF_STMT(BPF_ALU | BPF_NEG, 0),
    BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, 0, 0, 1),     /* != 0 -> 15 KILL */
    BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
    BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS),
};
/* JMP: for getpid exercise JGT/JGE/JSET (all must take jt); else ALLOW. */
static struct sock_filter filt_jmp[] = {
    BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, nr)),
    BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, 39, 0, 5),    /* not getpid -> 7 ALLOW */
    BPF_JUMP(BPF_JMP | BPF_JGT | BPF_K, 38, 0, 3),    /* 39 > 38 -> 3 else 6 KILL */
    BPF_JUMP(BPF_JMP | BPF_JGE | BPF_K, 39, 0, 2),    /* 39 >= 39 -> 4 else 6 KILL */
    BPF_JUMP(BPF_JMP | BPF_JSET | BPF_K, 1, 0, 1),    /* 39 & 1 -> 5 else 6 KILL */
    BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
    BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS),
    BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
};
#define NFILT(f) ((unsigned)(sizeof(f) / sizeof(f[0])))

static int wait_ok(pid_t pid, int want_sig)
{
    int st = 0;
    pid_t r;
    if (pid < 0) { printf("bad fork %d\n", (int)pid); return 0; }
    /* the personality's wait4 returns EINTR after its yield budget */
    do { r = waitpid(pid, &st, 0); } while (r == -1 && errno == EINTR);
    if (r != pid) { printf("wait failed pid=%d r=%d errno=%d\n", (int)pid, (int)r, errno); return 0; }
    if (want_sig) return WIFSIGNALED(st) && WTERMSIG(st) == want_sig;
    return WIFEXITED(st) && WEXITSTATUS(st) == 0;
}

/* ---- SECCOMP_INVALID_OK: EACCES without NNP; EINVAL for malformed filters ---- */
static void test_invalid(void)
{
    int ok = 1;
    struct sock_filter badjump[] = {
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, 0),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, 1, 0, 200),   /* jf out of range */
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
    };
    struct sock_fprog pg = { .len = 3, .filter = badjump };
    errno = 0;
    long r = syscall(SYS_seccomp, SECCOMP_SET_MODE_FILTER, 0, &pg);
    if (!(r == -1 && errno == EACCES)) { printf("invalid/nonnp r=%ld errno=%d want EACCES\n", r, errno); ok = 0; }

    if (prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) != 0) { printf("NNP failed\n"); ok = 0; }
    errno = 0; r = syscall(SYS_seccomp, SECCOMP_SET_MODE_FILTER, 0, &pg);
    if (!(r == -1 && errno == EINVAL)) { printf("invalid/jump r=%ld errno=%d want EINVAL\n", r, errno); ok = 0; }

    struct sock_filter noret[] = { BPF_STMT(BPF_LD | BPF_W | BPF_ABS, 0) };
    struct sock_fprog pg2 = { .len = 1, .filter = noret };
    errno = 0; r = syscall(SYS_seccomp, SECCOMP_SET_MODE_FILTER, 0, &pg2);
    if (!(r == -1 && errno == EINVAL)) { printf("invalid/noret r=%ld errno=%d want EINVAL\n", r, errno); ok = 0; }

    struct sock_filter badop[] = { BPF_STMT(0xff, 0), BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW) };
    struct sock_fprog pg3 = { .len = 2, .filter = badop };
    errno = 0; r = syscall(SYS_seccomp, SECCOMP_SET_MODE_FILTER, 0, &pg3);
    if (!(r == -1 && errno == EINVAL)) { printf("invalid/op r=%ld errno=%d want EINVAL\n", r, errno); ok = 0; }

    uint32_t act = SECCOMP_RET_ERRNO;
    errno = 0; r = syscall(SYS_seccomp, SECCOMP_GET_ACTION_AVAIL, 0, &act);
    if (r != 0) { printf("action-avail errno=%d\n", errno); ok = 0; }
    act = 0x12345000;
    errno = 0; r = syscall(SYS_seccomp, SECCOMP_GET_ACTION_AVAIL, 0, &act);
    if (!(r == -1 && errno == EOPNOTSUPP)) { printf("action-unknown r=%ld errno=%d want EOPNOTSUPP\n", r, errno); ok = 0; }

    if (ok) say("SECCOMP_INVALID_OK\n");
}

/* ---- A ---- */
static void child_a(void)
{
    if (install(filt_getpid_errno, NFILT(filt_getpid_errno)) < 0) _exit(2);
    errno = 0;
    long r = sc_getpid();
    if (!(r == -1 && errno == EPERM)) { printf("A getpid r=%ld errno=%d\n", r, errno); _exit(3); }
    errno = 0;
    long pp = sc_getppid();                    /* other syscalls keep working */
    if (pp <= 0) { printf("A getppid r=%ld errno=%d\n", pp, errno); _exit(4); }
    { const char *m = "A: write works under ERRNO filter\n";
      if (write(1, m, strlen(m)) != (ssize_t)strlen(m)) _exit(5); }
    _exit(0);
}
static void test_a(void)
{
    pid_t pid = fork();
    if (pid == 0) child_a();
    if (wait_ok(pid, 0)) say("SECCOMP_A_OK\n");
}

/* ---- B ---- */
static void child_b(void)
{
    if (install(filt_arch_arg, NFILT(filt_arch_arg)) < 0) _exit(2);
    errno = 0;
    ssize_t w = write(1, "x", 1);                /* fd 1 valid, filter says EPERM */
    if (!(w == -1 && errno == EPERM)) { printf("B write(1) w=%ld errno=%d\n", (long)w, errno); _exit(3); }
    { const char *m = "B: write(1)->EPERM by filter, write(2) works\n";
      if (write(2, m, strlen(m)) != (ssize_t)strlen(m)) _exit(4); }
    _exit(0);
}
static void test_b(void)
{
    pid_t pid = fork();
    if (pid == 0) child_b();
    if (wait_ok(pid, 0)) say("SECCOMP_B_OK\n");
}

/* ---- C: KILL_PROCESS ---- */
static void test_kill(void)
{
    pid_t pid = fork();
    if (pid == 0) {
        if (install(filt_getppid_kill, NFILT(filt_getppid_kill)) < 0) _exit(2);
        getppid();                              /* never returns */
        _exit(5);
    }
    if (wait_ok(pid, SIGSYS)) say("SECCOMP_C_OK\n");
}

/* ---- KT: KILL_THREAD (single thread -> process dies) ---- */
static void test_kill_thread(void)
{
    pid_t pid = fork();
    if (pid == 0) {
        if (install(filt_getppid_kthread, NFILT(filt_getppid_kthread)) < 0) _exit(2);
        getppid();
        _exit(5);
    }
    if (wait_ok(pid, SIGSYS)) say("SECCOMP_KT_OK\n");
}

/* ---- TRAP ---- */
static void test_trap(void)
{
    pid_t pid = fork();
    if (pid == 0) {
        if (install(filt_getppid_trap, NFILT(filt_getppid_trap)) < 0) _exit(2);
        getppid();
        _exit(5);
    }
    if (wait_ok(pid, SIGSYS)) say("SECCOMP_TRAP_OK\n");
}

/* ---- LOG ---- */
static void test_log(void)
{
    pid_t pid = fork();
    if (pid == 0) {
        if (install(filt_getppid_log, NFILT(filt_getppid_log)) < 0) _exit(2);
        if (sc_getppid() <= 0) _exit(3);         /* allowed */
        _exit(0);
    }
    if (wait_ok(pid, 0)) say("SECCOMP_LOG_OK\n");
}

/* ---- TRACE without tracer -> ENOSYS ---- */
static void test_trace(void)
{
    pid_t pid = fork();
    if (pid == 0) {
        if (install(filt_getppid_trace, NFILT(filt_getppid_trace)) < 0) _exit(2);
        errno = 0;
        if (!(sc_getppid() == -1 && errno == ENOSYS)) _exit(3);
        _exit(0);
    }
    if (wait_ok(pid, 0)) say("SECCOMP_TRACE_OK\n");
}

/* ---- unknown action -> KILL_PROCESS ---- */
static void test_unknown(void)
{
    pid_t pid = fork();
    if (pid == 0) {
        if (install(filt_getppid_unknown, NFILT(filt_getppid_unknown)) < 0) _exit(2);
        sc_getppid();
        _exit(5);
    }
    if (wait_ok(pid, SIGSYS)) say("SECCOMP_UNK_OK\n");
}

/* ---- stacking: newest filter wins for equal action precedence ---- */
static void test_stack(void)
{
    pid_t pid = fork();
    if (pid == 0) {
        if (install(filt_getpid_errno, NFILT(filt_getpid_errno)) < 0) _exit(2);
        if (install(filt_getpid_errno2, NFILT(filt_getpid_errno2)) < 0) _exit(3);
        errno = 0;
        if (!(sc_getpid() == -1 && errno == EACCES)) _exit(4);
        _exit(0);
    }
    if (wait_ok(pid, 0)) say("SECCOMP_STACK_OK\n");
}

/* ---- LEN / ALU / JMP interpreter coverage ---- */
static void test_len(void)
{
    pid_t pid = fork();
    if (pid == 0) {
        if (install(filt_len, NFILT(filt_len)) < 0) _exit(2);
        if (sc_getpid() <= 0) _exit(3);
        _exit(0);
    }
    if (wait_ok(pid, 0)) say("SECCOMP_LEN_OK\n");
}
static void test_alu(void)
{
    pid_t pid = fork();
    if (pid == 0) {
        if (install(filt_alu, NFILT(filt_alu)) < 0) _exit(2);
        if (sc_getpid() <= 0) _exit(3);           /* runs the ALU chain */
        _exit(0);
    }
    if (wait_ok(pid, 0)) say("SECCOMP_ALU_OK\n");
}
static void test_jmp(void)
{
    pid_t pid = fork();
    if (pid == 0) {
        if (install(filt_jmp, NFILT(filt_jmp)) < 0) _exit(2);
        if (sc_getpid() <= 0) _exit(3);           /* runs JGT/JGE/JSET */
        _exit(0);
    }
    if (wait_ok(pid, 0)) say("SECCOMP_JMP_OK\n");
}

/* ---- PRCTL: PR_SET_SECCOMP(FILTER) route + fork inheritance ---- */
static void test_prctl(void)
{
    pid_t pid = fork();
    if (pid == 0) {
        struct sock_fprog prog = { .len = (unsigned short)NFILT(filt_getpid_errno), .filter = filt_getpid_errno };
        if (prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) != 0) _exit(2);
        if (prctl(PR_SET_SECCOMP, SECCOMP_MODE_FILTER, &prog) != 0) _exit(3);
        errno = 0;
        if (!(sc_getpid() == -1 && errno == EPERM)) _exit(4);
        pid_t g = fork();                        /* child inherits the stack */
        if (g == 0) {
            errno = 0;
            _exit((sc_getpid() == -1 && errno == EPERM) ? 0 : 5);
        }
        int gs = 0, gr;
        do { gr = waitpid(g, &gs, 0); } while (gr == -1 && errno == EINTR);
        if (gr != g) _exit(6);
        _exit(WIFEXITED(gs) ? WEXITSTATUS(gs) : 7);
    }
    if (wait_ok(pid, 0)) say("SECCOMP_PRCTL_OK\n");
}

/* ---- T: a filter installed in one thread does not affect another ---- */
static volatile int thr_seen;
static void *thr_worker(void *arg)
{
    (void)arg;
    if (install(filt_getpid_errno, NFILT(filt_getpid_errno)) < 0) { thr_seen = -1; return NULL; }
    errno = 0;
    long r = sc_getpid();
    thr_seen = (r == -1 && errno == EPERM) ? 1 : (-(int)errno);
    return NULL;
}
static void test_thread_isolate(void)
{
    pthread_t th;
    thr_seen = 0;
    if (pthread_create(&th, NULL, thr_worker, NULL) != 0) { esay("T create failed\n"); return; }
    pthread_join(th, NULL);
    errno = 0;
    long m = sc_getpid();                       /* main thread: unaffected */
    if (thr_seen == 1 && m > 0) say("SECCOMP_T_OK\n");
    else printf("T worker=%d main=%ld errno=%d\n", thr_seen, m, errno);
}

/* ---- T2: CLONE_THREAD inherits the caller's filter stack ---- */
static volatile int thr_inh;
static void *thr_inh_worker(void *arg)
{
    (void)arg;
    errno = 0;
    long r = sc_getpid();
    thr_inh = (r == -1 && errno == EPERM) ? 1 : (-(int)errno);
    return NULL;
}
static void test_thread_inherit(void)
{
    pid_t pid = fork();
    if (pid == 0) {
        if (install(filt_getpid_errno, NFILT(filt_getpid_errno)) < 0) _exit(2);
        pthread_t th;
        thr_inh = 0;
        if (pthread_create(&th, NULL, thr_inh_worker, NULL) != 0) _exit(3);
        pthread_join(th, NULL);
        _exit(thr_inh == 1 ? 0 : 4);
    }
    if (wait_ok(pid, 0)) say("SECCOMP_T2_OK\n");
}

int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    if (argc > 1 && strcmp(argv[1], "ckill") == 0) {
        say("CKILL_START\n");
        if (install(filt_getppid_kill, NFILT(filt_getppid_kill)) < 0) _exit(2);
        getppid();                              /* process dies -> shell sees 159 */
        _exit(0);
    }
    say("SECCOMP_TEST_START\n");
    test_invalid();
    test_a();
    test_b();
    test_kill();
    test_kill_thread();
    test_trap();
    test_log();
    test_trace();
    test_unknown();
    test_stack();
    test_len();
    test_alu();
    test_jmp();
    test_prctl();
    test_thread_isolate();
    test_thread_inherit();
    say("SECCOMP_ALL_DONE\n");
    return 0;
}
