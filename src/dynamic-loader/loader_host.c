/*
 * loader_host.c -- nostdlib static harness for dynamic_loader.c (F4).
 *
 * Runs on the host and as /init in a scaffold initramfs (the scaffold
 * kernel is Linux, used ONLY to prove the loader logic end-to-end until
 * F2's seL4 dispatcher exists; see RESULT.md for the honest split).
 *
 * Flow: parse own argv -> fork.  Parent wait4()s and logs the exit code
 * (and powers off if it is PID 1).  Child: loads the target program with
 * dynld_load() (host ops: open/mmap/mprotect), then switches %rsp to the
 * freshly built Linux initial stack and jumps to the interpreter entry
 * (LD_SO mode, %rdx=rtld_fini=NULL) or the main entry (SELF_RELOC mode).
 *
 * Usage: dynld_run [--self-reloc] [guest-args... are passed after --]
 *        dynld_run <main_path> [args...]
 * Env:   DYNL_ROOTFS=<prefix>  read_file falls back to prefix+path.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include "dynamic_loader.h"

/* ---- tiny libc replacements (nostdlib) ---- */
void *memcpy(void *d, const void *s, unsigned long n){ unsigned char*p=d; const unsigned char*q=s; while(n--)*p++=*q++; return d; }
void *memset(void *d, int v, unsigned long n){ unsigned char*p=d; while(n--)*p++=(unsigned char)v; return d; }
void *memmove(void *d, const void *s, unsigned long n){ unsigned char*p=d; const unsigned char*q=s;
    if(p<q){ while(n--)*p++=*q++; } else { p+=n; q+=n; while(n--)*--p=*--q; } return d; }
static unsigned long x_strlen(const char*s){ unsigned long n=0; while(s&&s[n])n++; return n; }
static int x_streq(const char*a,const char*b){ while(*a&&*a==*b){a++;b++;} return *a==*b; }

/* ---- raw syscalls ---- */
static long sys6(long nr,long a,long b,long c,long d,long e,long f){
    long ret; register long r10 asm("r10")=d; register long r8 asm("r8")=e; register long r9 asm("r9")=f;
    asm volatile("syscall":"=a"(ret):"a"(nr),"D"(a),"S"(b),"d"(c),"r"(r10),"r"(r8),"r"(r9):"rcx","r11","memory");
    return ret;
}
#define SYS_read 0
#define SYS_write 1
#define SYS_open 2
#define SYS_close 3
#define SYS_mmap 9
#define SYS_mprotect 10
#define SYS_arch_prctl 158
#define SYS_exit_group 231
#define SYS_fork 57
#define SYS_wait4 61
#define SYS_getpid 39
#define SYS_getuid 102
#define SYS_geteuid 107
#define SYS_getgid 106
#define SYS_getegid 108
#define SYS_getrandom 318
#define SYS_reboot 169
#define SYS_mknod 133
#define SYS_dup3 292

static void k_write_str(const char*s){ sys6(SYS_write,1,(long)s,(long)x_strlen(s),0,0,0); }
static void k_write_line(const char*s){ k_write_str(s); k_write_str("\n"); }

typedef struct { const char *root; } host_ctx_t;
static int prot_linux(int prot){ int p=0; if(prot&DYNL_PROT_READ)p|=1; if(prot&DYNL_PROT_WRITE)p|=2; if(prot&DYNL_PROT_EXEC)p|=4; return p; }
static int h_read_file(void*ctx,const char*path,const unsigned char**buf,size_t*len,void**owner){
    host_ctx_t*h=(host_ctx_t*)ctx; long fd=-1;
    fd=sys6(SYS_open,(long)path,0,0,0,0,0); /* O_RDONLY */
    if(fd<0&&h->root){
        static char cand[1024]; unsigned long i=0; const char*r=h->root;
        while(r[i]&&i<sizeof(cand)-1){ cand[i]=r[i]; i++; }
        unsigned long j=0; while(path[j]&&i<sizeof(cand)-1) cand[i++]=path[j++];
        cand[i]=0; fd=sys6(SYS_open,(long)cand,0,0,0,0,0);
    }
    if(fd<0) return -1;
    long sz=sys6(8/*lseek*/,fd,0,2,0,0,0); /* SEEK_END */
    if(sz<=0){ sys6(SYS_close,fd,0,0,0,0,0); return -1; }
    sys6(8,fd,0,0,0,0,0);
    long addr=sys6(SYS_mmap,0,sz,1,2/*MAP_PRIVATE*/,fd,0);
    sys6(SYS_close,fd,0,0,0,0,0);
    if(addr<0&&addr>=-4095) return -1;
    *buf=(const unsigned char*)(uintptr_t)addr; *len=(size_t)sz;
    if(owner) *owner=(void*)(uintptr_t)addr; /* leaked until process image replaced; fine */
    return 0;
}
static int h_reserve2(void*ctx,uint64_t want,uint64_t sz,int prot,uint64_t*out){
    (void)ctx; long flags=2|0x20; /* PRIVATE|ANONYMOUS */
    if(want) flags|=0x10; /* MAP_FIXED_NOREPLACE */
    long a=sys6(SYS_mmap,(long)want,(long)sz,prot_linux(prot),flags,-1,0);
    if(a<0&&a>=-4095) return -1; *out=(uint64_t)a; return 0;
}
static int h_write(void*ctx,uint64_t dst,const void*src,size_t len){ (void)ctx; if(len) memcpy((void*)(uintptr_t)dst,src,len); return 0; }
static int h_read(void*ctx,uint64_t src,void*dst,size_t len){ (void)ctx; if(len) memcpy(dst,(void*)(uintptr_t)src,len); return 0; }
static int h_protect(void*ctx,uint64_t a,uint64_t sz,int prot){ (void)ctx; return sys6(SYS_mprotect,(long)a,(long)sz,prot_linux(prot),0,0,0)<0?-1:0; }
static int h_set_fs(void*ctx,uint64_t fs){ (void)ctx; return sys6(SYS_arch_prctl,0x1002,(long)fs,0,0,0,0)<0?-1:0; }
static int h_random(void*ctx,unsigned char*b,size_t n){ (void)ctx; long r=sys6(SYS_getrandom,(long)b,(long)n,0,0,0,0); return r==(long)n?0:-1; }
static void h_log(void*ctx,const char*line){ (void)ctx; k_write_line(line); }

static host_ctx_t g_ctx;
static dynld_t g_ld;
static dynld_ops_t g_ops;
static dynld_result_t g_res;

static void jump_to(uint64_t entry,uint64_t sp){
    asm volatile(
        "mov %0, %%rax\n\t"
        "xor %%rdx, %%rdx\n\t"
        "xor %%rbp, %%rbp\n\t"
        "mov %1, %%rsp\n\t"
        "jmp *%%rax\n\t"
        :: "r"(entry), "r"(sp) : "rax","rdx","rbp","memory");
    __builtin_unreachable();
}

void c_start(long *stack){
    long argc=stack[0]; char **argv=(char**)(stack+1); char **envp=argv+argc+1;
    const char*root=0;
    for(int i=0;envp[i];i++){ if(envp[i][0]=='D'&&envp[i][1]=='Y'&&envp[i][2]=='N'&&envp[i][3]=='L'&&envp[i][4]=='_'&&envp[i][5]=='R'&&envp[i][6]=='O'&&envp[i][7]=='O'&&envp[i][8]=='T'&&envp[i][9]=='F'&&envp[i][10]=='S'&&envp[i][11]=='=') root=envp[i]+12; }
    long pid=sys6(SYS_getpid,0,0,0,0,0,0);
    if(pid==1){
        /* initramfs may lack /dev/console; PID1 (root in guest) creates it */
        /* mknod: mode S_IFCHR|0600, dev=(5<<8)|1 */
        sys6(SYS_mknod,(long)"/dev/console",(long)(0020600), (long)((5<<8)|1),0,0,0);
        long fd=sys6(SYS_open,(long)"/dev/console",2,0,0,0,0);
        if(fd>=0){ sys6(SYS_dup3,fd,0,0,0,0,0); sys6(SYS_dup3,fd,1,0,0,0,0); sys6(SYS_dup3,fd,2,0,0,0,0); }
        k_write_line("[dynld_run] PID1: console opened");
    }
    k_write_line("[dynld_run] start");
    int mode=DYNL_MODE_LD_SO; int argi=1;
    if(argc>1&&x_streq(argv[1],"--self-reloc")){ mode=DYNL_MODE_SELF_RELOC; argi=2; }
    const char*main_path;
    if(argc>argi) main_path=argv[argi];
    else if(pid==1) main_path="/hello_dyn"; /* scaffold /init default */
    else { k_write_line("[dynld_run] usage: dynld_run [--self-reloc] <main> [args...]"); sys6(SYS_exit_group,2,0,0,0,0,0); main_path=""; }
    /* guest argv: argv[0]=main_path, then remaining args */
    static const char* guest_argv[64]; int gargc=0;
    guest_argv[gargc++]=main_path;
    for(int i=argi+1;i<argc&&gargc<63;i++) guest_argv[gargc++]=argv[i];
    guest_argv[gargc]=0;

    long child=sys6(SYS_fork,0,0,0,0,0,0);
    if(child>0){
        int status=0; sys6(SYS_wait4,child,(long)&status,0,0,0,0);
        int code=(status>>8)&0xff; int sig=status&0x7f;
        char buf[160]; /* manual decimal */
        const char*pre="[dynld_run] child exited code=";
        k_write_str(pre);
        char num[16]; int ni=0; int v=code; if(!v)num[ni++]='0'; char rev[16]; int ri=0; while(v){rev[ri++]='0'+v%10;v/=10;} while(ri)num[ni++]=rev[--ri]; num[ni]=0; k_write_str(num);
        if(sig){ k_write_str(" signal="); ni=0; v=sig; ri=0; while(v){rev[ri++]='0'+v%10;v/=10;} while(ri)num[ni++]=rev[--ri]; num[ni]=0; k_write_str(num); }
        k_write_str("\n"); (void)buf;
        if(pid==1){ sys6(SYS_reboot,0xfee1dead,672274793,0x4321fedc,0,0,0); }
        sys6(SYS_exit_group,(long)(code?code:0),0,0,0,0,0);
    }
    /* child */
    g_ctx.root=root;
    g_ops.ctx=&g_ctx; g_ops.read_file=h_read_file; g_ops.release_file=0;
    g_ops.reserve=h_reserve2; g_ops.write_mem=h_write; g_ops.read_mem=h_read;
    g_ops.protect=h_protect; g_ops.set_fs=h_set_fs; g_ops.get_random=h_random; g_ops.log=h_log;
    g_ops.uid=(uint32_t)sys6(SYS_getuid,0,0,0,0,0,0); g_ops.euid=(uint32_t)sys6(SYS_geteuid,0,0,0,0,0,0);
    g_ops.gid=(uint32_t)sys6(SYS_getgid,0,0,0,0,0,0); g_ops.egid=(uint32_t)sys6(SYS_getegid,0,0,0,0,0,0);
    g_ops.hwcap=0; g_ops.secure=0;
    dynld_opts_t opts; memset(&opts,0,sizeof(opts));
    opts.main_path=(const char*)main_path; opts.argv=guest_argv; opts.argc=gargc;
    opts.envp=(const char*const*)envp; opts.mode=mode;
    int rc=dynld_load(&g_ld,&g_ops,&opts,&g_res);
    if(rc!=DYNL_OK){
        k_write_str("[dynld_run] dynld_load FAILED rc="); char b[16]; int i=0,v=-rc; char r2[16]; int j=0; while(v){r2[j++]='0'+v%10;v/=10;} while(j)b[i++]=r2[--j]; b[i]='-'; b[i+1]=0; k_write_str(b); k_write_str(" detail="); k_write_line(g_res.error_detail);
        sys6(SYS_exit_group,3,0,0,0,0,0);
    }
    k_write_str("[dynld_run] jumping to entry=0x"); /* hex manual */ { uint64_t e=g_res.entry; char hb[20]; int hi=19; hb[hi]=0; if(!e)hb[--hi]='0'; while(e){int dig=e&15; hb[--hi]=dig<10?'0'+dig:'a'+dig-10; e>>=4;} k_write_str(hb+hi); }
    k_write_str(" sp=0x"); { uint64_t e=g_res.stack_top; char hb[20]; int hi=19; hb[hi]=0; if(!e)hb[--hi]='0'; while(e){int dig=e&15; hb[--hi]=dig<10?'0'+dig:'a'+dig-10; e>>=4;} k_write_str(hb+hi); }
    k_write_str("\n");
    jump_to(g_res.entry,g_res.stack_top);
    sys6(SYS_exit_group,127,0,0,0,0,0);
}

__attribute__((used, naked, section(".text.start")))
void _start(void){
    __asm__ volatile(
        "mov %%rsp, %%rdi\n\t"
        "and $-16, %%rsp\n\t"
        "call c_start\n\t"
        "mov $231, %%eax\n\t"
        "mov $127, %%edi\n\t"
        "syscall\n\t"
        ::: "memory");
    __builtin_unreachable();
}
