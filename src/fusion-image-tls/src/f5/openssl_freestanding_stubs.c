/*
 * openssl_freestanding_stubs.c - libc/OS stubs to link Ubuntu's static
 * OpenSSL (libssl.a/libcrypto.a) into a freestanding Microkit PD.
 *
 * WHY: the host libcrypto.a is built for glibc Linux, not bare metal.
 * Linking it -nostdlib leaves 113 unique undefined symbols (921 refs,
 * measured iter-TLS1): pthread_*, dlopen/dlsym, mmap, socket/file syscalls,
 * ucontext, ... This file provides single-threaded, one-shot semantics:
 *   - malloc/calloc/realloc: bump allocator over a static arena, free() is
 *     a no-op (the PD is one-shot; leaks are bounded by arena size).
 *   - pthread_mutex/rwlock/once/key: no-ops / single global slots (the PD
 *     runs OpenSSL from one thread only).
 *   - fopen/socket/connect/...: fail cleanly (OpenSSL treats config-file
 *     and provider-.so loads as optional; the default provider IS built
 *     into Ubuntu's libcrypto.a - ossl_default_provider_init - and our
 *     transport is memory BIOs, never sockets/files).
 *   - dlopen/dlsym: NULL (no dynamic modules in a PD).
 *   - getcontext/makecontext/swapcontext: fail (ASYNC off).
 *   - time()/clock_gettime: F5_FIXED_TIME (build-time, set by the run
 *     script to `date +%s`) so X.509 date checks see a sane clock.
 *   - entropy (syscall SYS_getrandom): rdtsc-mixed xorshift. *** NOT
 *     cryptographically secure *** - demonstration only; a production PD
 *     must wire a real entropy source (e.g. a dedicated entropy PD over
 *     an IPC channel, Intel RDRAND via RDSEED-capable CPU + seL4 policy,
 *     or virtio-rng). Nothing here is suitable for real keys.
 *
 * Compiled ONLY for the guest-TLS PD build (F5_WITH_TLS=1). Host builds
 * link glibc OpenSSL and never see this file.
 * SPDX-License-Identifier: MIT (stubs; OpenSSL Apache-2.0 for the libs)
 */
#define _GNU_SOURCE 1
#include <stddef.h>
#include <termios.h>
#include <stdint.h>
#include <stdarg.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <pthread.h>
#include <dlfcn.h>
#include <unistd.h>
#include <fcntl.h>
#include <dirent.h>
#include <poll.h>
#include <signal.h>
#include <time.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <sys/utsname.h>
#include <sys/select.h>
#include <sys/ioctl.h>
#include <sys/syscall.h>
#include <ucontext.h>
#include <netdb.h>
#include <errno.h>

#ifndef F5_FIXED_TIME
#define F5_FIXED_TIME 1735689600L /* 2025-01-01Z fallback; scripts override */
#endif

static uint64_t rdtsc64(void){ uint32_t lo,hi; __asm__ volatile("rdtsc":"=a"(lo),"=d"(hi)); return ((uint64_t)hi<<32)|lo; }

/* ---- malloc arena ---- */
#define ARENA_SIZE (3u*1024u*1024u) /* FUSION-TLS: host-measured handshake+dynld peak 1.34MiB; 3MiB covers cumulative one-shot use */
static uint8_t arena[ARENA_SIZE];
static size_t arena_off;
static size_t arena_hw;   /* INSTRUMENTATION: peak bytes handed out */
size_t f5_arena_hw(void){ return arena_hw; }
size_t f5_arena_size(void){ return ARENA_SIZE; }
int f5_arena_fail(void){ static int fails; return ++fails; }
void *malloc(size_t n){
    size_t tot = ((n + 16 + 15) & ~(size_t)15);
    if (arena_off + tot > ARENA_SIZE) { (void)f5_arena_fail(); return NULL; }
    uint8_t *p = arena + arena_off; arena_off += tot;
    if (arena_off > arena_hw) arena_hw = arena_off;
    *(uint64_t*)p = (uint64_t)n;
    return p + 16;
}
static void *memzero(void *p, size_t n){ uint8_t *b=p; for(size_t i=0;i<n;i++) b[i]=0; return p; }
void *calloc(size_t nm, size_t sz){
    if (sz && nm > (size_t)-1/sz) return NULL;
    void *p = malloc(nm*sz); if(p) memzero(p, nm*sz); return p;
}
void free(void *p){ (void)p; /* one-shot PD: arena leaks by design */ }
void *realloc(void *p, size_t n){
    if (!p) return malloc(n);
    if (n==0) return p;
    size_t old = *(uint64_t*)((uint8_t*)p - 16);
    if (n <= old) return p;
    void *q = malloc(n); if(!q) return NULL;
    memcpy(q, p, old); return q;
}
char *strdup(const char *s){ size_t n=strlen(s)+1; char *p=malloc(n); if(p) memcpy(p,s,n); return p; }
void *memchr(const void *s, int c, size_t n){ const uint8_t *b=s; for(size_t i=0;i<n;i++) if(b[i]==(uint8_t)c) return (void*)(b+i); return NULL; }
size_t strspn(const char *s, const char *accept){ size_t n=0; while(s[n] && strchr(accept,s[n])) n++; return n; }
size_t strcspn(const char *s, const char *reject){ size_t n=0; while(s[n] && !strchr(reject,s[n])) n++; return n; }
char *strrchr(const char *s, int c){ const char *last=NULL; for(size_t i=0;;i++){ if(s[i]==(char)c) last=s+i; if(!s[i]) break; } return (char*)last; }
char *strtok(char *str, const char *delim){
    static char *saved;
    if (!str) str = saved; if (!str) return NULL;
    str += strspn(str, delim); if (!*str){ saved=str; return NULL; }
    char *tok = str; str += strcspn(str, delim);
    if (*str){ *str=0; saved=str+1; } else saved=str;
    return tok;
}
long __isoc23_strtol(const char *s, char **e, int b){ return strtol(s,e,b); }
static int errno_stub;
int *__errno_location(void){ return &errno_stub; }
const unsigned short **__ctype_b_loc(void){
    static const unsigned short *tab; static unsigned short table[384];
    if (!tab){
        for (int i=0;i<384;i++){
            int c=i-128; unsigned short v=0;
            if (c>='A'&&c<='Z'){ v|=0x100; v|=0x400; v|=0x8; }
            if (c>='a'&&c<='z'){ v|=0x200; v|=0x400; v|=0x8; }
            if (c>='0'&&c<='9') v|=0x800|0x8;
            if ((c>='A'&&c<='F')||(c>='a'&&c<='f')||(c>='0'&&c<='9')) v|=0x1000;
            if (c==' '||c=='\t'||c=='\n'||c=='\v'||c=='\f'||c=='\r') v|=0x2000;
            if (c==' '||c=='\t') v|=1;
            if (c>=33&&c<=126){ v|=0x4000; v|=0x8000; }
            if (c>=33&&c<=126&&!((c>='A'&&c<='Z'))&&!((c>='a'&&c<='z'))&&!((c>='0'&&c<='9'))) v|=4;
            if (c<32||c==127) v|=2;
            table[i]=v;
        }
        tab=table+128;
    }
    return &tab;
}
const int **__ctype_tolower_loc(void){
    static const int *tab; static int table[384];
    if(!tab){ for(int i=0;i<384;i++){ int c=i-128; table[i]=(c>='A'&&c<='Z')?c+32:c; } tab=table+128; }
    return &tab;
}
void __stack_chk_fail(void){ for(;;) __asm__ volatile("pause"); }
void *__memcpy_chk(void *d,const void *s,size_t n,size_t m){(void)m; return memcpy(d,s,n);}
void *__memset_chk(void *d,int v,size_t n,size_t m){(void)m; return memset(d,v,n);}
int __sprintf_chk(char *buf,int flag,size_t sz,const char *fmt,...){(void)buf;(void)flag;(void)sz;(void)fmt; return 0;}
int __fprintf_chk(FILE *fp,int flag,const char *fmt,...){(void)fp;(void)flag;(void)fmt; return 0;}
int __vfprintf_chk(FILE *fp,int flag,const char *fmt,va_list ap){(void)fp;(void)flag;(void)fmt;(void)ap; return 0;}
long __fdelt_chk(long fd){ return fd; }
int __xpg_strerror_r(int e,char *buf,size_t n){ (void)e; if(n){buf[0]=0;} return 0; }
void qsort(void *base,size_t nm,size_t sz,int (*cmp)(const void*,const void*)){
    uint8_t *b=base; uint8_t tmp[64];
    for(size_t i=1;i<nm;i++){ size_t j=i; while(j>0 && cmp(b+(j-1)*sz,b+j*sz)>0){
        if(sz<=sizeof(tmp)){ memcpy(tmp,b+(j-1)*sz,sz); memcpy(b+(j-1)*sz,b+j*sz,sz); memcpy(b+j*sz,tmp,sz); }
        j--; } }
}

/* ---- pthread (single-thread no-ops) ---- */
int pthread_once(pthread_once_t *once, void (*init)(void)){ if(*once==0){ *once=1; init(); } return 0; }
pthread_t pthread_self(void){ return (pthread_t)1; }
#define MAXKEYS 64
static void *key_slots[MAXKEYS]; static int key_count;
int pthread_key_create(pthread_key_t *k, void (*d)(void*)){ (void)d; if(key_count>=MAXKEYS) return -1; *k=key_count++; key_slots[*k]=NULL; return 0; }
int pthread_key_delete(pthread_key_t k){ (void)k; return 0; }
void *pthread_getspecific(pthread_key_t k){ return (k<MAXKEYS)?key_slots[k]:NULL; }
int pthread_setspecific(pthread_key_t k, const void *v){ if(k>=MAXKEYS) return -1; key_slots[k]=(void*)v; return 0; }
int pthread_rwlock_init(pthread_rwlock_t *l,const pthread_rwlockattr_t *a){(void)l;(void)a;return 0;}
int pthread_rwlock_destroy(pthread_rwlock_t *l){(void)l;return 0;}
int pthread_rwlock_rdlock(pthread_rwlock_t *l){(void)l;return 0;}
int pthread_rwlock_wrlock(pthread_rwlock_t *l){(void)l;return 0;}
int pthread_rwlock_unlock(pthread_rwlock_t *l){(void)l;return 0;}

/* ---- time / entropy ---- */
static uint64_t rng_state;
static uint8_t rng_byte(void){
    if(!rng_state) rng_state = rdtsc64() ^ 0x9e3779b97f4a7c15ULL ^ (uint64_t)F5_FIXED_TIME;
    uint64_t x=rng_state; x^=x<<13; x^=x>>7; x^=x<<17; rng_state=x;
    return (uint8_t)(x>>32);
}
long syscall(long n, ...){
    va_list ap; va_start(ap,n);
    long r=-1;
    if (n==SYS_getrandom){ void *buf=va_arg(ap,void*); size_t len=va_arg(ap,size_t); (void)va_arg(ap,int);
        uint8_t *b=buf; for(size_t i=0;i<len;i++) b[i]=rng_byte(); r=(long)len; }
    else if (n==SYS_getpid) r=1;
    else if (n==SYS_time){ long *t=va_arg(ap,long*); if(t)*t=F5_FIXED_TIME; r=F5_FIXED_TIME; }
    va_end(ap); return r;
}
time_t time(time_t *t){ if(t)*t=F5_FIXED_TIME; return F5_FIXED_TIME; }
int clock_gettime(clockid_t id, struct timespec *tp){ (void)id; if(!tp) return -1; tp->tv_sec=F5_FIXED_TIME; tp->tv_nsec=(long)(rdtsc64()%1000000000ULL); return 0; }
int gettimeofday(struct timeval *tv, void *tz){ (void)tz; if(!tv) return -1; tv->tv_sec=F5_FIXED_TIME; tv->tv_usec=(long)(rdtsc64()%1000000ULL); return 0; }
struct tm *gmtime_r(const time_t *t, struct tm *out){
    if(!t||!out) return NULL;
    long days = (long)(*t/86400); long secs=(long)(*t%86400); if(secs<0){secs+=86400;days--;}
    out->tm_sec=secs%60; out->tm_min=(secs/60)%60; out->tm_hour=secs/3600;
    out->tm_wday=(int)((days+4)%7); if(out->tm_wday<0)out->tm_wday+=7;
    /* civil from days (Howard Hinnant algorithm) */
    long z = days + 719468;
    long era = (z>=0?z:z-146096)/146097;
    unsigned doe=(unsigned)(z-era*146097);
    unsigned yoe=(doe-doe/1460+doe/36524-doe/146096)/365;
    long y=(long)yoe+era*400;
    unsigned doy=doe-(365*yoe+yoe/4-yoe/100);
    unsigned mp=(5*doy+2)/153;
    unsigned d=doy-(153*mp+2)/5+1;
    unsigned m=mp+(mp<10?3:-9);
    y += (m<=2);
    out->tm_mday=(int)d; out->tm_mon=(int)m-1; out->tm_year=(int)(y-1900); out->tm_yday=0;
    return out;
}
int usleep(useconds_t u){ (void)u; return 0; }

/* ---- process / env ---- */
FILE *stdin; FILE *stdout; FILE *stderr;
void abort(void){ for(;;) __asm__ volatile("pause"); }
int atexit(void (*f)(void)){(void)f; return 0;}
char *getenv(const char *n){(void)n; return NULL;}
char *secure_getenv(const char *n){(void)n; return NULL;}
pid_t getpid(void){ return 1; }
long sysconf(int name){ (void)name; return 4096; }
int uname(struct utsname *u){ if(u) memset(u,0,sizeof(*u)); return 0; }

/* ---- file / dir (all fail: no filesystem in PD) ---- */
FILE *fopen(const char *p,const char *m){(void)p;(void)m; return NULL;}
FILE *fopen64(const char *p,const char *m){(void)p;(void)m; return NULL;}
int fclose(FILE *f){(void)f; return 0;}
size_t fread(void *p,size_t s,size_t n,FILE *f){(void)p;(void)s;(void)n;(void)f; return 0;}
size_t fwrite(const void *p,size_t s,size_t n,FILE *f){(void)p;(void)s;(void)n;(void)f; return 0;}
int fseek(FILE *f,long o,int w){(void)f;(void)o;(void)w; return -1;}
long ftell(FILE *f){(void)f; return -1;}
int feof(FILE *f){(void)f; return 1;}
int ferror(FILE *f){(void)f; return 1;}
int fflush(FILE *f){(void)f; return 0;}
char *fgets(char *s,int n,FILE *f){(void)s;(void)n;(void)f; return NULL;}
int fputc(int c,FILE *f){(void)c;(void)f; return EOF;}
int fputs(const char *s,FILE *f){(void)s;(void)f; return EOF;}
int fileno(FILE *f){(void)f; return -1;}
void perror(const char *s){(void)s;}
DIR *opendir(const char *n){(void)n; return NULL;}
struct dirent *readdir(DIR *d){(void)d; return NULL;}
int closedir(DIR *d){(void)d; return 0;}
int stat(const char *p,struct stat *b){(void)p;(void)b; errno_stub=2; return -1;}
int fstat(int fd,struct stat *b){(void)fd;(void)b; errno_stub=9; return -1;}

/* ---- sockets (fail: transport is net_api, never OS sockets) ---- */
int socket(int a,int b,int c){(void)a;(void)b;(void)c; return -1;}
int connect(int f,const struct sockaddr *a,socklen_t l){(void)f;(void)a;(void)l; return -1;}
int bind(int f,const struct sockaddr *a,socklen_t l){(void)f;(void)a;(void)l; return -1;}
int listen(int f,int b){(void)f;(void)b; return -1;}
int accept(int f,struct sockaddr *a,socklen_t *l){(void)f;(void)a;(void)l; return -1;}
ssize_t sendmsg(int f,const struct msghdr *m,int fl){(void)f;(void)m;(void)fl; return -1;}
ssize_t recvmsg(int f,struct msghdr *m,int fl){(void)f;(void)m;(void)fl; return -1;}
int setsockopt(int f,int l,int o,const void *v,socklen_t n){(void)f;(void)l;(void)o;(void)v;(void)n; return -1;}
int getsockopt(int f,int l,int o,void *v,socklen_t *n){(void)f;(void)l;(void)o;(void)v;(void)n; return -1;}
int getsockname(int f,struct sockaddr *a,socklen_t *l){(void)f;(void)a;(void)l; return -1;}
int shutdown(int f,int h){(void)f;(void)h; return -1;}
int getaddrinfo(const char *n,const char *s,const struct addrinfo *h,struct addrinfo **r){(void)n;(void)s;(void)h; if(r)*r=NULL; return -2;}
void freeaddrinfo(struct addrinfo *r){(void)r;}
struct hostent *gethostbyname(const char *n){(void)n; return NULL;}
int getnameinfo(const struct sockaddr *a,socklen_t l,char *h,socklen_t hl,char *s,socklen_t sl,int fl){(void)a;(void)l;(void)h;(void)hl;(void)s;(void)sl;(void)fl; return -1;}
const char *gai_strerror(int e){(void)e; return "stub gai_strerror";}
int select(int nf,fd_set *r,fd_set *w,fd_set *e,struct timeval *t){(void)nf;(void)r;(void)w;(void)e;(void)t; errno_stub=38; return -1;}
int ioctl(int f,unsigned long req,...){(void)f;(void)req; return -1;}
int fcntl(int f,int cmd,...){(void)f;(void)cmd; return -1;}
ssize_t sendfile(int o,int i,off_t *off,size_t c){(void)o;(void)i;(void)off;(void)c; return -1;}
int open(const char *p,int fl,...){(void)p;(void)fl; errno_stub=2; return -1;}
int close(int f){(void)f; return 0;}
ssize_t read(int f,void *b,size_t n){(void)f;(void)b;(void)n; errno_stub=9; return -1;}
ssize_t write(int f,const void *b,size_t n){(void)f;(void)b;(void)n; errno_stub=9; return -1;}

/* ---- mmap / signals / misc ---- */
void *mmap(void *a,size_t l,int p,int fl,int fd,off_t o){(void)a;(void)l;(void)p;(void)fl;(void)fd;(void)o; return (void*)-1;}
int munmap(void *a,size_t l){(void)a;(void)l; return -1;}
int mprotect(void *a,size_t l,int p){(void)a;(void)l;(void)p; return -1;}
int madvise(void *a,size_t l,int adv){(void)a;(void)l;(void)adv; return 0;}
int mlock(const void *a,size_t l){(void)a;(void)l; return -1;}
int shmget(key_t k,size_t s,int f){(void)k;(void)s;(void)f; return -1;}
void *shmat(int id,const void *a,int f){(void)id;(void)a;(void)f; return (void*)-1;}
int shmdt(const void *a){(void)a; return -1;}
int tcgetattr(int f,struct termios *t){(void)f;(void)t; return -1;}
int tcsetattr(int f,int a,const struct termios *t){(void)f;(void)a;(void)t; return -1;}
void (*signal(int sig,void (*fn)(int)))(int){(void)sig;(void)fn; return (void*)0;}
int sigaction(int sig,const struct sigaction *act,struct sigaction *old){(void)sig;(void)act;(void)old; return -1;}
int getcontext(ucontext_t *uc){(void)uc; return -1;}
void makecontext(ucontext_t *uc,void (*fn)(void),int argc,...){(void)uc;(void)fn;(void)argc;}
int swapcontext(ucontext_t *a,const ucontext_t *b){(void)a;(void)b; return -1;}

/* ---- dlopen family (no dynamic modules in a PD) ---- */
void *dlopen(const char *f,int fl){(void)f;(void)fl; return NULL;}
int dlclose(void *h){(void)h; return 0;}
void *dlsym(void *h,const char *s){(void)h;(void)s; return NULL;}
char *dlerror(void){ return ""; }
int dladdr(const void *a,Dl_info *info){(void)a; if(info) memset(info,0,sizeof(*info)); return 0;}
