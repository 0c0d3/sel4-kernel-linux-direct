/* syscall_core.h -- shared types between seL4 root task (root_main.c)
 * and the Linux-syscall personality core (syscall_core.c).
 * The core implements Linux x86_64 syscalls over ramfs/devfs/serial
 * using platform hooks implemented by root_main.c (guest memory copy
 * via dual-mapped frames, ELF load, fork, VM operations).
 */
#pragma once
#include <stdint.h>
#include <stddef.h>

#define MAX_PROC   6   /* FUSION-TLS cnode/BSS budget: peak live procs in this image is 3-4 */
#define MAX_FD     64
#define MAX_PAGES  4096  /* FUSION-TLS cnode/BSS budget: largest guest (static 4.4MB+) needs ~1500 */
#define PAGE_SIZE  4096ULL
#define PAGE_MASK  (~(PAGE_SIZE - 1))
#define WINDOW_VA 0x8000100000ULL /* PML4 idx1: root image PDPT occupies idx0 */
#define IPC_VA    0x60000000ULL
#define STACK_TOP 0x28000000ULL
#define STACK_LIMIT_BOTTOM (STACK_TOP - 8ULL * 1024 * 1024)
#define MMAP_REGION_LOW  0x30000000ULL
#define MMAP_REGION_HIGH 0x38000000ULL

enum node_type { NODE_DIR = 0, NODE_FILE = 1, NODE_SYMLINK = 2, NODE_DEV = 3 };
enum fd_kind { FD_NONE = 0, FD_REG, FD_DIR, FD_SYMLINK, FD_SERIAL_IN, FD_SERIAL_OUT,
               FD_DEVNULL, FD_DEVZERO, FD_PIPE_R, FD_PIPE_W, FD_EPOLL, FD_TMPFILE,
               FD_SOCK /* W2: F5 net bridge socket (stream=TCP, dgram=DNS emu) */,
               FD_FB }; /* W3: /dev/fb0 backed by the userspace gfx driver (FUSION: after FD_SOCK) */

struct ramnode {
    const char *path;          /* absolute without leading '/', "" = root */
    uint32_t type;
    const unsigned char *data;
    uint32_t len;
    const char *target;        /* symlink target */
    uint32_t maj, minor;
    uint32_t mode;             /* permission bits only */
    uint64_t ino;
};

#define MAX_DYN_NODES 96
struct dynnode {
    char path[160];
    uint32_t type;
    unsigned char *data;       /* owned buffer for regular files */
    uint32_t len, cap;
    char target[160];
    uint32_t maj, minor, mode;
    uint64_t ino;
    int used;
};

#define MAX_OPENFILES 256
struct openfile {
    uint32_t kind;
    const struct ramnode *node;   /* static node (may be NULL for dyn) */
    struct dynnode *dyn;          /* dynamic node (may be NULL) */
    uint64_t pos;
    uint32_t flags;               /* open flags (access mode low bits) */
    uint32_t refcount;
    uint32_t pipe_id;
    uint64_t dir_index;           /* getdents cursor */
    int used;
};

#define MAX_PIPES 32
struct pipeobj {
    unsigned char buf[8192];
    uint32_t rpos, wpos, count;
    int readers, writers;
    int used;
};

/* saved guest register context (from UnknownSyscall fault MRs) */
struct uregs {
    uint64_t rax, rbx, rcx, rdx, rsi, rdi, rbp;
    uint64_t r8, r9, r10, r11, r12, r13, r14, r15;
    uint64_t rip, rsp, rflags;
};

struct pageent {
    uint64_t va;        /* page-aligned guest VA, 0 = free */
    uint32_t frame_cap; /* root CSpace slot of frame */
    uint32_t kind;      /* PG_* below */
    uint32_t mapped;    /* currently mapped in guest vspace */
};
enum { PG_FREE = 0, PG_ELF = 1, PG_STACK = 2, PG_HEAP = 3, PG_MMAP = 4, PG_IPC = 5, PG_ZERO = 6 };

#define MAX_PTCACHE 256
struct ptcache {
    uint64_t key;       /* level*2^40 | index fields packed: see vm code */
    uint32_t cap;
    int used;
};

struct sigaction_rec {
    uint64_t handler, flags, restorer, mask0;
};

struct proc;
typedef struct proc {
    int pid;
    int ppid;
    int state;          /* PR_* below */
    int exit_status;    /* Linux wait status */
    int used;
    /* seL4 objects (root CSpace slots) */
    uint32_t tcb_cap, cnode_cap, pml4_cap, ipc_frame_cap, fault_ep_cap;
    uint32_t asid;
    struct ptcache ptcache[MAX_PTCACHE];
    int nptcache;
    struct pageent pages[MAX_PAGES];
    int npages;
    /* address space layout */
    uint64_t brk_base, brk_cur;
    uint64_t mmap_cursor;
    uint64_t stack_top, stack_bottom_limit;
    uint64_t fs_base, gs_base;
    uint64_t tid_addr;
    /* W3 graphics: guest VA/length of the mmap'ed /dev/fb0 window */
    uint64_t gfx_fb_va, gfx_fb_len;
    /* identity / cwd */
    uint32_t uid, gid, euid, egid;
    char cwd[160];
    char exe_path[160];
    const struct ramnode *exe_node;
    struct dynnode *exe_dyn;
    /* fds */
    struct openfile *fds[MAX_FD];
    uint32_t fd_flags[MAX_FD];   /* FD_CLOEXEC bit */
    int fd_max;
    /* signals */
    struct sigaction_rec sigacts[65];
    uint64_t sigmask;
    uint64_t umask;
    char comm[32];
    /* exec pending context (set by plat_exec) */
    struct uregs exec_regs;
    int has_exec_regs;
    /* last fault regs (for fork child initialisation) */
    struct uregs last_regs;
    uint64_t clone_ctid_ptr;
} proc_t;

enum { PR_FREE = 0, PR_RUNNABLE = 1, PR_ZOMBIE = 2, PR_DEAD = 3 };
enum act { ACT_RESUME = 0, ACT_EXIT = 1, ACT_EXEC = 2 };

/* ---- platform hooks implemented in root_main.c ---- */
void plat_log(const char *fmt, ...);
int  gmem_read(struct proc *p, uint64_t addr, void *buf, uint64_t len);
int  gmem_write(struct proc *p, uint64_t addr, const void *buf, uint64_t len);
uint64_t gmem_read_str(struct proc *p, uint64_t addr, char *buf, uint64_t maxlen); /* len or (uint64_t)-1 */
int  vm_map_zero_page(struct proc *p, uint64_t va_page);
int  vm_map_page_at(struct proc *p, uint64_t va_page);              /* alloc zero frame, map */
int  vm_unmap_page(struct proc *p, uint64_t va_page);
int  vm_page_exists(struct proc *p, uint64_t va_page);
int  vm_copy_page(struct proc *dst, uint64_t dva, struct proc *src, uint64_t sva); /* alloc+copy */
void plat_serial_write(const unsigned char *buf, uint64_t len);
int  plat_serial_read_byte_noblock(void);   /* -1 if none */
int  plat_serial_read_byte_blocking(void);  /* blocks polling UART */
int  plat_serial_data_ready(void);
/* W3 graphics/keyboard hooks (root_main.c gfx section) */
int  plat_kbd_read_byte_noblock(void);    /* PS/2 byte queue, -1 if empty */
int  plat_kbd_data_ready(void);           /* polls PS/2, then queue nonempty */
int  plat_gfx_flush(struct proc *p);      /* copy guest fb pages to real LFB */
int  plat_gfx_mode(int *w, int *h);       /* 0 if a display mode is active */
void plat_yield(void);
int  plat_fork(struct proc *parent, struct uregs *regs, uint64_t clone_flags,
               uint64_t child_stack, uint64_t ptid_ptr, uint64_t ctid_ptr, int *child_pid_out);
int  plat_exec(struct proc *p, const char *path,
               char argv[][256], int argc, char envp[][256], int envc);
/* implemented in syscall_core.c */
int  core_resolve_file(struct proc *p, const char *path, int follow,
                       const struct ramnode **node_out, struct dynnode **dyn_out,
                       char norm_out[160]);
int  vm_demand_page(struct proc *p, uint64_t addr); /* root_main.c */
void core_on_proc_exit(struct proc *p);              /* close refs etc (core) */
/* ---- W2/F5 network bridge (implemented in root_main.c, F5 stack) ---- *
 * All plat_net_* return >=0 on success or a negative Linux errno.
 * slot indexes bridge-side socket objects (openfile.pipe_id carries it).
 * type: 1=SOCK_STREAM (TCP via virtio-net/tcpip_min), 2=SOCK_DGRAM
 * (DNS-emulation only: sendto parses a DNS query, bridge resolves it
 * with F5 dns_resolve_a over the same virtio link and queues the reply
 * for recvfrom). ip args are host-order IPv4 (10.0.2.2 style). */
int plat_net_reserve_dma(void);   /* boot-time contiguous DMA + caps; -1 = net unavailable (nonfatal) */
int plat_net_sock_open(int type, int nonblock, int *slot_out);
int plat_net_sock_release(int slot); /* last fd ref gone: close TCP if this slot owns it */
int plat_net_connect(int slot, uint32_t ip, uint16_t port);
int plat_net_bind(int slot, uint32_t ip, uint16_t port);
int plat_net_sendto(int slot, const unsigned char *buf, uint64_t len,
                    uint32_t ip, uint16_t port, int has_dest, int nonblock);
int plat_net_recvfrom(int slot, unsigned char *buf, uint64_t len, int nonblock,
                      uint32_t *src_ip, uint16_t *src_port);
int plat_net_shutdown(int slot, int how); /* 0=RD 1=WR 2=RDWR */
int plat_net_poll(int slot, int *readable, int *writable, int *hup); /* pumps RX once */
int plat_net_getpeer(int slot, uint32_t *ip, uint16_t *port);
int plat_net_getsockname(int slot, uint32_t *ip, uint16_t *port);
/* W2 TLS private syscall 9999 backend: HTTPS GET via F5 tls_client/OpenSSL
 * in the root task. Returns 0 + HTTP status/blen, or -errno. DEMO ENTROPY. */
int plat_net_tls_http_get(uint32_t ip, uint16_t port, const char *sni, const char *path,
                          char *out, uint64_t cap, int *status_out, int *blen_out);
void plat_mark_exit(struct proc *p, int status);
extern uint64_t plat_tick_ms;

/* ---- core entry ---- */
long syscall_dispatch(struct proc *p, struct uregs *regs, int *action);
void core_init(void);
void enosys_dump(void);
extern struct dynnode dyn_nodes[MAX_DYN_NODES];
extern const struct ramnode *ramfs_lookup(const char *normpath, int *is_dyn, struct dynnode **dyn_out);
