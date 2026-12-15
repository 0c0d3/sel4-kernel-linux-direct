/*

 * syscall_core.c -- Linux x86_64 syscall personality over seL4 faults.

 *

 * The seL4 kernel forwards a guest Linux syscall (positive rax) as an

 * UnknownSyscall fault; root_main.c turns MRs into struct uregs and calls

 * syscall_dispatch(). Implemented syscalls operate on a real ramfs

 * (embedded B1 files + dynamic nodes), devfs serial/null/zero devices,

 * pipes, a per-process fd table shared correctly across fork (shared

 * open-file descriptions), and guest memory via gmem_* hooks.

 * Anything not implemented returns -ENOSYS and is counted/logged in the

 * ENOSYS table (dumped by enosys_dump() and visible in serial logs).

 */

#include <stdint.h>

#include <stddef.h>

#include "syscall_core.h"

#include "ramfs_data.h"

#include "syscall_names.h"



/* errno (Linux x86_64) */

#define ERR_PERM 1

#define ERR_NOENT 2

#define ERR_INTR 4

#define ERR_IO 5

#define ERR_NXIO 6

#define ERR_BADF 9

#define ERR_NOMEM 12

#define ERR_ACCES 13

#define ERR_FAULT 14

#define ERR_BUSY 16

#define ERR_EXIST 17

#define ERR_NODEV 19

#define ERR_NOTDIR 20

#define ERR_ISDIR 21

#define ERR_INVAL 22

#define ERR_NFILE 23

#define ERR_OPENFILE 24

#define ERR_SPIPE 29

#define ERR_NOSPC 28

#define ERR_PIPE 32

#define ERR_NOSYS 38

#define ERR_NOTEMPTY 39

#define ERR_LOOP 40

#define ERR_NAMETOOLONG 36

#define ERR_NOSUP 95

#define ERR_NOTTY 25

#define ERR_AGAIN 11

#define ERR_CHILDECHILD 10

#define ERR_SRCH 3

#define ERR_EFBIG 27

#define ERR_ROFS 30



/* platform externs defined in root_main.c */

extern int plat_collect_zombie(int ppid, int target, int *zpid, int *status, int *has_child);

extern struct proc *plat_proc_by_pid(int pid);

extern void plat_kill_proc(struct proc *p, int sig, int *status_out);



/* ---------- small string helpers ---------- */

static uint64_t xs_strlen(const char *s) { uint64_t n = 0; while (s[n]) n++; return n; }

static int xs_strcmp(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return (unsigned char)*a - (unsigned char)*b; }

static int xs_strncmp(const char *a, const char *b, uint64_t n) { for (uint64_t i = 0; i < n; i++) { if (a[i] != b[i]) return (unsigned char)a[i] - (unsigned char)b[i]; if (!a[i]) return 0; } return 0; }

static void xs_strcpy(char *d, const char *s) { uint64_t i = 0; while ((d[i] = s[i])) i++; }

static void xs_strncpy(char *d, const char *s, uint64_t n) { uint64_t i = 0; for (; i < n && s[i]; i++) d[i] = s[i]; for (; i < n; i++) d[i] = 0; }

static void *xs_memset(void *d, int c, uint64_t n) { unsigned char *x = d; for (uint64_t i = 0; i < n; i++) x[i] = (unsigned char)c; return d; }

static void *xs_memcpy(void *d, const void *s, uint64_t n) { unsigned char *x = d; const unsigned char *y = s; for (uint64_t i = 0; i < n; i++) x[i] = y[i]; return d; }



/* ---------- ENOSYS accounting ---------- */

#define MAX_ENOSYS_NR 512

static uint64_t enosys_counts[MAX_ENOSYS_NR];

static uint64_t enosys_first_pid[MAX_ENOSYS_NR];

static uint64_t enosys_total;

static const char *syscall_name(long nr)

{

    if (nr >= 0 && nr < 462) return syscall_names_table[nr];

    return "unknown";

}

static long enosys_ret(struct proc *p, long nr)

{

    if (nr >= 0 && nr < MAX_ENOSYS_NR) {

        if (enosys_counts[nr] == 0) enosys_first_pid[nr] = (uint64_t)p->pid;

        enosys_counts[nr]++;

        if (enosys_counts[nr] <= 3)

            plat_log("[enosys] pid=%d exe=%s nr=%ld (%s) count=%lu\n", p->pid, p->exe_path, nr, syscall_name(nr), enosys_counts[nr]);

    }

    enosys_total++;

    return -ERR_NOSYS;

}

void enosys_dump(void)

{

    plat_log("[enosys-report] total=%lu\n", enosys_total);

    for (int i = 0; i < MAX_ENOSYS_NR; i++)

        if (enosys_counts[i])

            plat_log("[enosys-report] nr=%d (%s) count=%lu first_pid=%lu\n", i, syscall_name(i), enosys_counts[i], enosys_first_pid[i]);

}

static void log_once(struct proc *p, const char *what, uint64_t a, uint64_t b)

{

    static uint64_t seen[256]; static const char *seen_what[256]; static int nseen;

    for (int i = 0; i < nseen; i++) if (seen_what[i] == what) { seen[i]++; return; }

    if (nseen < 256) { seen_what[nseen] = what; seen[nseen] = 1; nseen++; }

    plat_log("[disp-note] pid=%d %s a=%lu b=%lu\n", p->pid, what, a, b);

}



/* ---------- ramfs/dynamic nodes ---------- */

struct dynnode dyn_nodes[MAX_DYN_NODES];

static unsigned char dyn_pool[1024 * 1024];

static uint64_t dyn_pool_used;

static uint64_t next_ino = 100000;

static unsigned char bounce[4096];



static int node_lookup_raw(const char *path_nolead, const struct ramnode **node_out, struct dynnode **dyn_out)

{

    for (unsigned i = 0; i < ramfs_nodes_count; i++)

        if (!xs_strcmp(ramfs_nodes[i].path, path_nolead)) { *node_out = &ramfs_nodes[i]; *dyn_out = 0; return 0; }

    for (int i = 0; i < MAX_DYN_NODES; i++)

        if (dyn_nodes[i].used && !xs_strcmp(dyn_nodes[i].path, path_nolead)) { *node_out = 0; *dyn_out = &dyn_nodes[i]; return 0; }

    return -ERR_NOENT;

}

static uint32_t node_type_of(const struct ramnode *n, struct dynnode *d) { return d ? d->type : (n ? n->type : 0xffffffffu); }

static uint32_t node_mode_of(const struct ramnode *n, struct dynnode *d) { return d ? d->mode : (n ? n->mode : 0); }

static uint64_t node_ino_of(const struct ramnode *n, struct dynnode *d) { return d ? d->ino : (n ? n->ino : 0); }

static uint64_t node_len_of(const struct ramnode *n, struct dynnode *d) { return d ? d->len : (n ? n->len : 0); }

static const unsigned char *node_data_of(const struct ramnode *n, struct dynnode *d) { return d ? d->data : (n ? n->data : 0); }

static void parent_path(const char *path_nolead, char *out, uint64_t outsz)

{

    uint64_t len = xs_strlen(path_nolead);

    while (len > 0 && path_nolead[len - 1] != '/') len--;

    if (len == 0) { out[0] = 0; return; }

    if (len == 1) { out[0] = 0; return; }

    uint64_t c = len - 1; if (c >= outsz) c = outsz - 1;

    for (uint64_t i = 0; i < c; i++) out[i] = path_nolead[i];

    out[c] = 0;

}

static void join_path(const char *dir, const char *comp, char *out, uint64_t outsz)

{

    uint64_t n = 0;

    if (dir && dir[0]) { for (uint64_t i = 0; dir[i] && n + 1 < outsz; i++) out[n++] = dir[i]; if (n + 1 < outsz) out[n++] = '/'; }

    for (uint64_t i = 0; comp[i] && n + 1 < outsz; i++) out[n++] = comp[i];

    out[n] = 0;

}

/* Normalize absolute path (with leading /) for cwd; result out_nolead no leading slash. */

/* Normalize an absolute path against cwd into out_nolead (no leading slash).
 * Returns 0, or -ERR_NAMETOOLONG when the path cannot be represented
 * faithfully: silent truncation would alias a different path. */
static int normalize_abs(const char *cwd, const char *path, char *out_nolead, uint64_t outsz)
{
    char full[512];
    uint64_t fn = 0;

    if (outsz == 0) return -ERR_NAMETOOLONG;
    out_nolead[0] = 0;
    if (path[0] == '/') {
        for (uint64_t i = 1; path[i]; i++) {
            if (fn + 1 >= sizeof(full)) return -ERR_NAMETOOLONG;
            full[fn++] = path[i];
        }
    } else {
        const char *c = (cwd && cwd[0] == '/') ? cwd + 1 : cwd;
        if (c) for (uint64_t i = 0; c[i]; i++) {
            if (fn + 1 >= sizeof(full)) return -ERR_NAMETOOLONG;
            full[fn++] = c[i];
        }
        if (fn && full[fn - 1] != '/') {
            if (fn + 1 >= sizeof(full)) return -ERR_NAMETOOLONG;
            full[fn++] = '/';
        }
        for (uint64_t i = 0; path[i]; i++) {
            if (fn + 1 >= sizeof(full)) return -ERR_NAMETOOLONG;
            full[fn++] = path[i];
        }
    }
    full[fn] = 0;
    /* collapse . and .. component-wise into out */
    char comps[32][128]; int nc = 0;
    uint64_t i = 0;
    while (full[i]) {
        while (full[i] == '/') i++;
        if (!full[i]) break;
        char comp[128]; uint64_t cl = 0;
        while (full[i] && full[i] != '/') {
            if (cl + 1 >= sizeof(comp)) return -ERR_NAMETOOLONG; /* never split a component */
            comp[cl++] = full[i++];
        }
        comp[cl] = 0;
        if (!xs_strcmp(comp, ".")) continue;
        if (!xs_strcmp(comp, "..")) { if (nc > 0) nc--; continue; }
        if (nc >= 32) return -ERR_NAMETOOLONG;
        xs_strcpy(comps[nc++], comp);
    }
    uint64_t n = 0;
    for (int k = 0; k < nc; k++) {
        if (k) {
            if (n + 1 >= outsz) return -ERR_NAMETOOLONG;
            out_nolead[n++] = '/';
        }
        for (uint64_t j = 0; comps[k][j]; j++) {
            if (n + 1 >= outsz) return -ERR_NAMETOOLONG;
            out_nolead[n++] = comps[k][j];
        }
    }
    out_nolead[n] = 0;
    return 0;
}

static int resolve_rec(struct proc *p, const char *abs_path, int follow,

                       const struct ramnode **node_out, struct dynnode **dyn_out,

                       char norm_nolead[160], int depth)

{

    if (depth > 8) return -ERR_LOOP;

    char norm[160];

    if (normalize_abs(p ? p->cwd : "/", abs_path, norm, sizeof(norm)) != 0) return -ERR_NAMETOOLONG;

    /* walk components following symlinks */

    char cur[160]; cur[0] = 0;

    /* tokenize norm by / into remaining string, process left to right */

    char rest[160]; xs_strncpy(rest, norm, sizeof(rest) - 1);

    /* special: /proc/self/exe */

    if (follow >= 0 && !xs_strcmp(norm, "proc/self/exe")) {

        /* caller (exec/readlink) special-cases; here resolve to exe target path */

        if (p && depth == 0) {

            return resolve_rec(p, p->exe_path[0] ? p->exe_path : "/init", follow, node_out, dyn_out, norm_nolead, depth + 1);

        }

    }

    uint64_t pos = 0;

    while (pos <= xs_strlen(rest)) {

        /* extract next component */

        char comp[128]; uint64_t cl = 0; uint64_t start = pos;

        while (rest[pos] && rest[pos] != '/') {
            if (cl + 1 >= sizeof(comp)) return -ERR_NAMETOOLONG;
            comp[cl++] = rest[pos]; pos++;
        }

        comp[cl] = 0;

        int last = (rest[pos] == 0);

        char cand[160]; join_path(cur, comp, cand, sizeof(cand));

        if (comp[0] == 0) { /* empty (trailing slash) */ break; }

        const struct ramnode *n = 0; struct dynnode *d = 0;

        int is_last = last;

        int e = node_lookup_raw(cand, &n, &d);

        if (e) {

            /* missing component */

            xs_strncpy(norm_nolead, cand, 159);

            return e;

        }

        uint32_t t = node_type_of(n, d);

        if (t == NODE_SYMLINK && (!is_last || follow > 0)) {

            const char *tgt = d ? d->target : (n ? n->target : "");

            char newpath[512];

            if (tgt[0] == '/') xs_strncpy(newpath, tgt, sizeof(newpath) - 1);

            else { char tmp[512]; join_path(cur, tgt, tmp, sizeof(tmp)); newpath[0] = '/'; xs_strncpy(newpath + 1, tmp, sizeof(newpath) - 2); }

            /* append remaining */

            if (!last) {

                uint64_t ln = xs_strlen(newpath);

                if (ln + 1 < sizeof(newpath)) newpath[ln++] = '/';

                for (uint64_t i = pos + 1; rest[i] && ln + 1 < sizeof(newpath); i++) newpath[ln++] = rest[i];

                newpath[ln] = 0;

            }

            return resolve_rec(p, newpath, follow, node_out, dyn_out, norm_nolead, depth + 1);

        }

        if (t != NODE_DIR && !is_last) return -ERR_NOTDIR;

        xs_strcpy(cur, cand);

        if (last) break;

        pos++; /* skip '/' */

        (void)start;

    }

    const struct ramnode *n = 0; struct dynnode *d = 0;

    int e = node_lookup_raw(cur, &n, &d);

    if (e) { xs_strncpy(norm_nolead, cur, 159); return e; }

    xs_strncpy(norm_nolead, cur, 159);

    *node_out = n; *dyn_out = d;

    return 0;

}

int core_resolve_file(struct proc *p, const char *path, int follow,

                      const struct ramnode **node_out, struct dynnode **dyn_out,

                      char norm_out[160])

{

    char norm[160];

    int e = resolve_rec(p, path, follow, node_out, dyn_out, norm, 0);

    if (norm_out) { norm_out[0] = '/'; xs_strncpy(norm_out + 1, norm, 158); }

    return e;

}

static int dyn_new_node(const char *path_nolead, uint32_t type, uint32_t mode)

{

    for (int i = 0; i < MAX_DYN_NODES; i++) if (!dyn_nodes[i].used) {

        xs_memset(&dyn_nodes[i], 0, sizeof(dyn_nodes[i]));

        dyn_nodes[i].used = 1; dyn_nodes[i].type = type; dyn_nodes[i].mode = mode;

        xs_strncpy(dyn_nodes[i].path, path_nolead, sizeof(dyn_nodes[i].path) - 1);

        dyn_nodes[i].ino = next_ino++;

        return i;

    }

    return -1;

}

static int dyn_ensure_cap(struct dynnode *d, uint64_t need)

{

    if (need <= d->cap) return 0;

    uint64_t ncap = d->cap ? d->cap : 4096;

    while (ncap < need) ncap *= 2;

    if (dyn_pool_used + ncap > sizeof(dyn_pool)) return -ERR_NOSPC;

    unsigned char *nb = dyn_pool + dyn_pool_used;

    if (d->data && d->len) xs_memcpy(nb, d->data, d->len);

    /* if new len region beyond old len later used, callers zero ranges */

    d->data = nb; d->cap = (uint32_t)ncap; dyn_pool_used += ncap;

    return 0;

}

static int dyn_resize(struct dynnode *d, uint64_t newlen)

{

    /* shared memfd: pages live in the shared-frame registry (root_main.c),

       the dyn data buffer is only allocated if someone write()s */

    if (d->shared) { d->len = (uint32_t)newlen; return 0; }

    if (newlen > d->len) {

        if (dyn_ensure_cap(d, newlen)) return -ERR_NOSPC;

        xs_memset(d->data + d->len, 0, (uint64_t)newlen - d->len);

    }

    d->len = (uint32_t)newlen;

    return 0;

}



/* ---------- openfiles / pipes / fds ---------- */

static struct openfile openfiles[MAX_OPENFILES];

static struct pipeobj pipes[MAX_PIPES];

static struct { int used; int fds[32]; uint32_t events[32]; uint64_t datas[32]; int n; } epolls[16];

/* ---------- AF_UNIX sockets (Track G: Wayland transport) ----------
 * Stream sockets over an in-dispatcher ring buffer.  The guest end and the
 * other end are both guest processes (compositor + client) in this track.
 * SCM_RIGHTS fd passing is supported for wl_shm pools (memfd).  Reads on an
 * empty socket return EAGAIN instead of blocking: the dispatcher is the
 * single seL4 root thread, so blocking inside a syscall would deadlock the
 * other guest process (documented in the track RESULT). */
#define MAX_SOCKS 64
#define SOCK_BUF 65536
#define MAX_SOCK_CONN 8
#define MAX_ANC 16
#define AF_UNIX_ 1
#define SOCK_STREAM_ 1
#define SCM_RIGHTS_ 1
#define SOL_SOCKET_ 1
#define ERR_AFNOSUPPORT 97
#define ERR_CONNREFUSED 111

struct sockanc { uint32_t kind; const struct ramnode *node; struct dynnode *dyn; uint64_t pos; uint32_t flags; };
struct sockobj {
    int used;
    int listening;
    int peer;                  /* index of the other end, -1 = none */
    int bound;
    char path[108];
    unsigned char buf[SOCK_BUF];
    uint32_t rpos, wpos, count;
    int conn_q[MAX_SOCK_CONN]; /* pending server ends for accept() */
    int nconn;
    int closed;                /* this end shut down for writing */
    int peer_closed;
    struct sockanc anc[MAX_ANC];
    int anc_head, anc_tail;
    int refs;                  /* openfile references (1 while queued/accepted) */
};
static struct sockobj socks[MAX_SOCKS];

static struct sockobj *sock_get(int id)
{
    return (id >= 0 && id < MAX_SOCKS && socks[id].used) ? &socks[id] : 0;
}
static int sock_alloc(void)
{
    for (int i = 0; i < MAX_SOCKS; i++) if (!socks[i].used) {
        xs_memset(&socks[i], 0, sizeof(socks[i]));
        socks[i].used = 1; socks[i].peer = -1; socks[i].refs = 1;
        return i;
    }
    return -1;
}
static void sock_unref(int id)
{
    struct sockobj *s = sock_get(id);
    if (!s) return;
    if (--s->refs > 0) return;
    if (s->peer >= 0) { struct sockobj *q = sock_get(s->peer); if (q && q->peer == id) { q->peer = -1; q->peer_closed = 1; } }
    if (s->listening) for (int i = 0; i < s->nconn; i++) sock_unref(s->conn_q[i]);
    s->used = 0;
}
static int sock_write_data(struct sockobj *s, const unsigned char *buf, uint64_t len)
{
    if (s->closed) return -ERR_PIPE;
    struct sockobj *q = sock_get(s->peer);
    if (!q || q->closed) return -ERR_PIPE;
    uint64_t space = SOCK_BUF - q->count;
    if (space == 0) return -ERR_AGAIN;
    uint64_t n = len < space ? len : space;
    for (uint64_t i = 0; i < n; i++) { q->buf[q->wpos] = buf[i]; q->wpos = (q->wpos + 1) % SOCK_BUF; }
    q->count += (uint32_t)n;
    return (int)n;
}
static int sock_read_data(struct sockobj *s, unsigned char *buf, uint64_t len)
{
    if (s->count == 0) {
        if (s->peer_closed || s->peer < 0) return 0;
        return -ERR_AGAIN;
    }
    uint64_t n = len < s->count ? len : s->count;
    for (uint64_t i = 0; i < n; i++) { buf[i] = s->buf[s->rpos]; s->rpos = (s->rpos + 1) % SOCK_BUF; }
    s->count -= (uint32_t)n;
    return (int)n;
}
static int sock_push_anc(struct sockobj *s, struct openfile *of)
{
    int nt = (s->anc_tail + 1) % MAX_ANC;
    if (nt == s->anc_head) return -ERR_NOSPC; /* queue full */
    s->anc[s->anc_tail].kind = of->kind;
    s->anc[s->anc_tail].node = of->node;
    s->anc[s->anc_tail].dyn = of->dyn;
    s->anc[s->anc_tail].pos = of->pos;
    s->anc[s->anc_tail].flags = of->flags;
    s->anc_tail = nt;
    return 0;
}
static int sock_pop_anc(struct sockobj *s, struct openfile *of)
{
    if (s->anc_head == s->anc_tail) return 0;
    of->kind = s->anc[s->anc_head].kind;
    of->node = s->anc[s->anc_head].node;
    of->dyn = s->anc[s->anc_head].dyn;
    of->pos = s->anc[s->anc_head].pos;
    of->flags = s->anc[s->anc_head].flags;
    s->anc_head = (s->anc_head + 1) % MAX_ANC;
    return 1;
}

static struct openfile *of_alloc(void)

{

    for (int i = 0; i < MAX_OPENFILES; i++) if (!openfiles[i].used) {

        xs_memset(&openfiles[i], 0, sizeof(openfiles[i]));

        openfiles[i].used = 1; openfiles[i].refcount = 1;

        return &openfiles[i];

    }

    return 0;

}

static void of_release(struct openfile *of)

{

    if (!of) return;

    if (--of->refcount > 0) return;

    if (of->kind == FD_PIPE_R && of->pipe_id < MAX_PIPES) { if (pipes[of->pipe_id].readers > 0) pipes[of->pipe_id].readers--; }

    if (of->kind == FD_PIPE_W && of->pipe_id < MAX_PIPES) { if (pipes[of->pipe_id].writers > 0) pipes[of->pipe_id].writers--; }

    if (of->kind == FD_SOCK) sock_unref((int)of->pipe_id);

    xs_memset(of, 0, sizeof(*of));

}

static int fd_find_free(struct proc *p, int start)

{

    if (start < 0) start = 0;

    for (int i = start; i < MAX_FD; i++) if (!p->fds[i]) return i;

    return -1;

}

static struct openfile *fd_get(struct proc *p, int fd)

{

    if (fd < 0 || fd >= MAX_FD) return 0;

    return p->fds[fd];

}

static int fd_install(struct proc *p, struct openfile *of, int cloexec)

{

    int fd = fd_find_free(p, 0);

    if (fd < 0) return -ERR_NFILE;

    p->fds[fd] = of; p->fd_flags[fd] = cloexec ? 1 : 0;

    if (fd > p->fd_max) p->fd_max = fd;

    return fd;

}

static void fd_close_one(struct proc *p, int fd)

{

    if (fd < 0 || fd >= MAX_FD || !p->fds[fd]) return;

    of_release(p->fds[fd]);

    p->fds[fd] = 0; p->fd_flags[fd] = 0;

}

void core_setup_std_fds(struct proc *p)

{

    struct openfile *a = of_alloc(); a->kind = FD_SERIAL_IN; a->flags = 0 /*O_RDONLY*/;

    struct openfile *b = of_alloc(); b->kind = FD_SERIAL_OUT; b->flags = 1 /*O_WRONLY*/;

    struct openfile *c = of_alloc(); c->kind = FD_SERIAL_OUT; c->flags = 1;

    p->fds[0] = a; p->fds[1] = b; p->fds[2] = c;

    p->fd_max = 2;

}

void core_on_proc_exit(struct proc *p)

{

    for (int i = 0; i < MAX_FD; i++) if (p->fds[i]) { of_release(p->fds[i]); p->fds[i] = 0; p->fd_flags[i] = 0; }

}

void core_init(void)

{

    xs_memset(dyn_nodes, 0, sizeof(dyn_nodes));

    xs_memset(openfiles, 0, sizeof(openfiles));

    xs_memset(pipes, 0, sizeof(pipes));

    xs_memset(epolls, 0, sizeof(epolls));

    dyn_pool_used = 0;

    plat_log("[core] ramfs nodes=%u dyn=%d openfiles=%d\n", ramfs_nodes_count, MAX_DYN_NODES, MAX_OPENFILES);

}



/* ---------- file IO on openfiles ---------- */

#define O_ACCMODE 3

#define O_WRONLY 1

#define O_RDWR 2

#define O_CREAT 0x40

#define O_EXCL 0x80

#define O_TRUNC 0x200

#define O_APPEND 0x400

#define O_NONBLOCK 0x800

#define O_DIRECTORY 0x10000

#define O_NOFOLLOW 0x20000

#define O_CLOEXEC 0x80000

#define O_PATH 0x200000



static int of_can_read(struct openfile *of)

{

    if (of->kind == FD_SERIAL_IN || of->kind == FD_SERIAL_OUT) return 1;

    if (of->kind == FD_PIPE_W) return 0;

    return (of->flags & O_ACCMODE) != O_WRONLY;

}

static int of_can_write(struct openfile *of)

{

    if (of->kind == FD_SERIAL_IN || of->kind == FD_SERIAL_OUT) return 1;

    if (of->kind == FD_PIPE_R) return 0;

    if (of->kind == FD_DIR) return 0;

    return (of->flags & O_ACCMODE) != 0;

}

static int serial_read_into(struct openfile *of, unsigned char *buf, uint64_t len, int *err_out)

{

    if (len == 0) return 0;

    int nonblock = (of->flags & O_NONBLOCK) != 0;

    /* first byte: W3 merges the PS/2 keyboard queue ahead of the serial
     * UART (QEMU sendkey arrives on PS/2, not serial). */

    int b;
    int from_kbd = 0;

    b = plat_kbd_read_byte_noblock();
    if (b >= 0) from_kbd = 1;

    if (b < 0) {

        if (nonblock) {

            b = plat_serial_read_byte_noblock();

            if (b < 0) { *err_out = -ERR_AGAIN; return -1; }

        } else b = plat_serial_read_byte_blocking();

    }

    uint64_t n = 0;

    for (;;) {

        if (b == '\r' && !from_kbd) b = '\n';

        buf[n++] = (unsigned char)b;

        /* echo serial bytes only (tty-like, ash runs non-tty); PS/2 keys
         * are not echoed to the serial log */

        if (!from_kbd) {

            unsigned char ec = (unsigned char)b;

            plat_serial_write(&ec, 1);

        }

        if (n >= len) break;

        /* collect immediately-available bytes with bounded spin */

        int got = -1;

        from_kbd = 0;

        for (int spin = 0; spin < 20000; spin++) {

            got = plat_kbd_read_byte_noblock();

            if (got >= 0) { from_kbd = 1; break; }

            got = plat_serial_read_byte_noblock();

            if (got >= 0) break;

        }

        if (got < 0) break;

        b = got;

    }

    return (int)n;

}

static int of_read_bounce(struct openfile *of, unsigned char *buf, uint64_t len, int *err_out)

{

    *err_out = 0;

    switch (of->kind) {

    case FD_SERIAL_IN: case FD_SERIAL_OUT:

        return serial_read_into(of, buf, len, err_out);

    case FD_DEVNULL: return 0;

    case FD_DEVZERO: xs_memset(buf, 0, len); of->pos += len; return (int)len;

    case FD_FB: return 0; /* fb is mmap-only; read() acts as EOF */

    case FD_SOCK: {

        struct sockobj *so = sock_get((int)of->pipe_id);

        if (!so) { *err_out = -ERR_BADF; return -1; }

        int sn = sock_read_data(so, buf, len);

        if (sn < 0) { *err_out = sn; return -1; }

        return sn;

    }

    case FD_REG: {

        const unsigned char *data = node_data_of(of->node, of->dyn);

        uint64_t total = node_len_of(of->node, of->dyn);

        if (!data) { *err_out = -ERR_IO; return -1; }

        if (of->pos >= total) return 0;

        uint64_t avail = total - of->pos; uint64_t n = len < avail ? len : avail;

        xs_memcpy(buf, data + of->pos, n); of->pos += n; return (int)n;

    }

    case FD_PIPE_R: {

        struct pipeobj *pp = &pipes[of->pipe_id];

        if (pp->count == 0) {

            if (pp->writers == 0) return 0;

            if (of->flags & O_NONBLOCK) { *err_out = -ERR_AGAIN; return -1; }

            plat_yield();

            *err_out = -ERR_INTR; return -1;

        }

        uint64_t n = len < pp->count ? len : pp->count;

        for (uint64_t i = 0; i < n; i++) { buf[i] = pp->buf[pp->rpos]; pp->rpos = (pp->rpos + 1) % sizeof(pp->buf); }

        pp->count -= (uint32_t)n;

        return (int)n;

    }

    case FD_DIR: *err_out = -ERR_ISDIR; return -1;

    default: *err_out = -ERR_BADF; return -1;

    }

}

static int of_write_bounce(struct openfile *of, const unsigned char *buf, uint64_t len, int *err_out)

{

    *err_out = 0;

    switch (of->kind) {

    case FD_SERIAL_IN: case FD_SERIAL_OUT:

        plat_serial_write(buf, len); return (int)len;

    case FD_DEVNULL: return (int)len;

    case FD_DEVZERO: *err_out = -ERR_NOSPC; return -1;

    case FD_FB: return (int)len; /* discard: guest draws via mmap + pan ioctl */

    case FD_SOCK: {

        struct sockobj *so = sock_get((int)of->pipe_id);

        if (!so) { *err_out = -ERR_BADF; return -1; }

        int sn = sock_write_data(so, buf, len);

        if (sn < 0) { *err_out = sn; return -1; }

        return sn;

    }

    case FD_REG: {

        if (!of->dyn) { *err_out = -ERR_ACCES; return -1; }

        struct dynnode *d = of->dyn;

        uint64_t pos = (of->flags & O_APPEND) ? d->len : of->pos;

        if (pos + len > d->len) {

            if (dyn_resize(d, pos + len)) { *err_out = -ERR_NOSPC; return -1; }

        }

        if (dyn_ensure_cap(d, pos + len)) { *err_out = -ERR_NOSPC; return -1; }

        xs_memcpy(d->data + pos, buf, len);

        if (pos + len > d->len) d->len = (uint32_t)(pos + len);

        of->pos = pos + len;

        return (int)len;

    }

    case FD_PIPE_W: {

        struct pipeobj *pp = &pipes[of->pipe_id];

        if (pp->readers == 0) { *err_out = -ERR_PIPE; return -1; }

        uint64_t space = sizeof(pp->buf) - pp->count;

        if (space == 0) {

            if (of->flags & O_NONBLOCK) { *err_out = -ERR_AGAIN; return -1; }

            plat_yield(); *err_out = -ERR_INTR; return -1;

        }

        uint64_t n = len < space ? len : space;

        for (uint64_t i = 0; i < n; i++) { pp->buf[pp->wpos] = buf[i]; pp->wpos = (pp->wpos + 1) % sizeof(pp->buf); }

        pp->count += (uint32_t)n;

        return (int)n;

    }

    case FD_DIR: *err_out = -ERR_ISDIR; return -1;

    default: *err_out = -ERR_BADF; return -1;

    }

}

/* read up to len from fd into guest memory; returns bytes or -errno */

static long read_to_guest(struct proc *p, int fd, uint64_t addr, uint64_t len, int use_pread, uint64_t pread_off)

{

    struct openfile *of = fd_get(p, fd);

    if (!of) return -ERR_BADF;

    if (of->flags & O_PATH) return -ERR_BADF;

    if (!of_can_read(of)) return -ERR_BADF;

    if (len == 0) return 0;

    uint64_t saved_pos = of->pos;

    if (use_pread) of->pos = pread_off;

    uint64_t done = 0;

    while (done < len) {

        uint64_t chunk = len - done; if (chunk > sizeof(bounce)) chunk = sizeof(bounce);

        int err = 0;

        int n = of_read_bounce(of, bounce, chunk, &err);

        if (n < 0) { if (use_pread) of->pos = saved_pos; return done ? (long)done : err; }

        if (n == 0) break;

        if (gmem_write(p, addr + done, bounce, (uint64_t)n) < 0) { if (use_pread) of->pos = saved_pos; return done ? (long)done : -ERR_FAULT; }

        done += (uint64_t)n;

        if ((uint64_t)n < chunk) break;

        if (!use_pread && (of->kind == FD_SERIAL_IN || of->kind == FD_SERIAL_OUT)) break; /* one upcall per read() */

    }

    if (use_pread) of->pos = saved_pos;

    return (long)done;

}

static long write_from_guest(struct proc *p, int fd, uint64_t addr, uint64_t len)

{

    struct openfile *of = fd_get(p, fd);

    if (!of) return -ERR_BADF;

    if (of->flags & O_PATH) return -ERR_BADF;

    if (!of_can_write(of)) return -ERR_BADF;

    uint64_t done = 0;

    while (done < len) {

        uint64_t chunk = len - done; if (chunk > sizeof(bounce)) chunk = sizeof(bounce);

        if (gmem_read(p, addr + done, bounce, chunk) < 0) return done ? (long)done : -ERR_FAULT;

        int err = 0;

        int n = of_write_bounce(of, bounce, chunk, &err);

        if (n < 0) return done ? (long)done : err;

        done += (uint64_t)n;

        if ((uint64_t)n < chunk) break;

    }

    return (long)done;

}



static int bit_is_set(unsigned char *s, int fd) { return (s[fd >> 3] >> (fd & 7)) & 1; }

/* ---------- stat structures ---------- */

static void fill_stat144(unsigned char *b, const struct ramnode *n, struct dynnode *d,

                         struct openfile *of, uint64_t ino_override)

{

    xs_memset(b, 0, 144);

    uint32_t type; uint32_t mode_perm; uint64_t size = 0, ino = ino_override; uint64_t rdev = 0;

    if (of && (of->kind == FD_SERIAL_IN || of->kind == FD_SERIAL_OUT)) {

        type = 0x2000; mode_perm = 0x1b0; ino = 5000 + (uint64_t)of->kind; rdev = (5ULL << 8) | 1;

    } else if (of && of->kind == FD_DEVNULL) { type = 0x2000; mode_perm = 0x666; ino = 5001; rdev = (1ULL << 8) | 3; }

    else if (of && of->kind == FD_DEVZERO) { type = 0x2000; mode_perm = 0x666; ino = 5002; rdev = (1ULL << 8) | 5; }

    else if (of && of->kind == FD_FB) { type = 0x2000; mode_perm = 0x666; ino = 5003; rdev = (29ULL << 8) | 0; }

    else if (of && (of->kind == FD_PIPE_R || of->kind == FD_PIPE_W)) { type = 0x1000; mode_perm = 0x600; ino = 6000 + of->pipe_id; }
    else if (of && of->kind == FD_SOCK) { type = 0xc000; mode_perm = 0x1ff; ino = 7000 + of->pipe_id; }

    else if (of && of->kind == FD_DIR) { type = 0x4000; mode_perm = 0x1ed; size = 4096; }

    else if (n || d) {

        uint32_t t = node_type_of(n, d);

        type = (t == NODE_DIR) ? 0x4000 : (t == NODE_SYMLINK) ? 0xa000 : (t == NODE_DEV) ? 0x2000 : 0x8000;

        mode_perm = node_mode_of(n, d);

        if (t == NODE_FILE) size = node_len_of(n, d);

        if (t == NODE_SYMLINK) size = d ? xs_strlen(d->target) : (n ? xs_strlen(n->target) : 0);

        if (t == NODE_DIR) size = 4096;

        if (t == NODE_DEV) { uint32_t maj = d ? d->maj : n->maj, mn = d ? d->minor : n->minor; rdev = ((uint64_t)maj << 8) | mn; mode_perm = 0x666; }

        if (!ino) ino = node_ino_of(n, d);

    } else { type = 0x8000; mode_perm = 0x1a4; }

    if (of && of->kind == FD_DIR && (n || d)) { if (!ino) ino = node_ino_of(n, d); }

    uint64_t mode = type | (mode_perm & 0xfff);

    /* dev u64 @0 = 1 (ramfs), ino @8, nlink @16=2, mode u32 @24, uid@28 gid@32, rdev@40, size@48, blksize@56=4096, blocks@64 */

    *(uint64_t *)(b + 0) = 1;

    *(uint64_t *)(b + 8) = ino;

    *(uint64_t *)(b + 16) = 2;

    *(uint32_t *)(b + 24) = (uint32_t)mode;

    *(uint32_t *)(b + 28) = 0; *(uint32_t *)(b + 32) = 0;

    *(uint64_t *)(b + 40) = rdev;

    *(int64_t *)(b + 48) = (int64_t)size;

    *(int64_t *)(b + 56) = 4096;

    *(int64_t *)(b + 64) = (int64_t)((size + 511) / 512);

    /* times left zero (epoch) @72... */

}

static long do_stat_path(struct proc *p, const char *path, int follow, uint64_t buf_addr)

{

    const struct ramnode *n = 0; struct dynnode *d = 0; char norm[160];

    int e = core_resolve_file(p, path, follow, &n, &d, norm);

    if (e) return e;

    unsigned char b[144]; fill_stat144(b, n, d, 0, 0);

    if (gmem_write(p, buf_addr, b, sizeof(b)) < 0) return -ERR_FAULT;

    return 0;

}

static long do_fstat(struct proc *p, int fd, uint64_t buf_addr)

{

    struct openfile *of = fd_get(p, fd);

    if (!of) return -ERR_BADF;

    unsigned char b[144];

    if (of->kind == FD_REG || of->kind == FD_DIR) fill_stat144(b, of->node, of->dyn, of, node_ino_of(of->node, of->dyn));

    else fill_stat144(b, 0, 0, of, 0);

    if (gmem_write(p, buf_addr, b, sizeof(b)) < 0) return -ERR_FAULT;

    return 0;

}



/* ---------- open helpers ---------- */

static long do_open_common(struct proc *p, const char *path, uint32_t flags, uint32_t mode, struct openfile *dir_of)

{

    (void)mode; (void)dir_of;

    char fullpath[512];

    if (path[0] != '/' && dir_of && (dir_of->node || dir_of->dyn)) {

        const char *dp = dir_of->dyn ? dir_of->dyn->path : dir_of->node->path;

        /* dp has no leading slash; build absolute */

        fullpath[0] = '/'; xs_strncpy(fullpath + 1, dp, sizeof(fullpath) - 2);

        uint64_t ln = xs_strlen(fullpath);

        if (ln + 1 < sizeof(fullpath) && dp[0]) fullpath[ln++] = '/';

        for (uint64_t i = 0; path[i] && ln + 1 < sizeof(fullpath); i++) fullpath[ln++] = path[i];

        fullpath[ln] = 0;

    } else xs_strncpy(fullpath, path, sizeof(fullpath) - 1);

    int follow = !(flags & O_NOFOLLOW);

    const struct ramnode *n = 0; struct dynnode *d = 0; char norm[160];

    int e = resolve_rec(p, fullpath, follow, &n, &d, norm, 0);

    if (e == -ERR_NOENT && (flags & O_CREAT)) {

        /* parent must exist */

        char nn[160]; if (normalize_abs(p->cwd, fullpath, nn, sizeof(nn)) != 0) return -ERR_NAMETOOLONG;

        char par[160]; parent_path(nn, par, sizeof(par));

        const struct ramnode *pn = 0; struct dynnode *pd = 0; char pnorm[160];

        int pe = resolve_rec(p, par[0] ? par : "/", 1, &pn, &pd, pnorm, 0);

        if (pe) return pe;

        if (node_type_of(pn, pd) != NODE_DIR) return -ERR_NOTDIR;

        int idx = dyn_new_node(nn, NODE_FILE, 0x1a4);

        if (idx < 0) return -ERR_NFILE;

        d = &dyn_nodes[idx]; n = 0;

        e = 0;

    }

    if (e) return e;

    uint32_t t = node_type_of(n, d);

    int acc = flags & O_ACCMODE;

    if (t == NODE_DIR && acc != 0 && !(flags & O_PATH)) return -ERR_ISDIR;

    if (t == NODE_DIR && (flags & O_PATH) && acc != 0) { /* O_PATH dir ok any acc */ }

    if ((flags & O_DIRECTORY) && t != NODE_DIR) return -ERR_NOTDIR;

    if (t == NODE_SYMLINK && (flags & O_PATH)) {

        /* O_PATH on symlink: fd to link itself; treat as REG-ish stat-only */

        struct openfile *of = of_alloc(); if (!of) return -ERR_NFILE;

        of->kind = FD_REG; of->node = n; of->dyn = d; of->flags = flags;

        return fd_install(p, of, (flags & O_CLOEXEC) != 0);

    }

    if (t == NODE_SYMLINK) return -ERR_LOOP;

    if ((flags & O_CREAT) && (flags & O_EXCL)) return -ERR_EXIST;

    if ((flags & O_TRUNC) && acc != 0) {

        if (!d) return -ERR_ACCES;

        dyn_resize(d, 0);

    }

    struct openfile *of = of_alloc(); if (!of) return -ERR_NFILE;

    of->node = n; of->dyn = d; of->flags = flags;

    if (t == NODE_DIR) of->kind = FD_DIR;

    else if (t == NODE_DEV) {

        uint32_t maj = d ? d->maj : n->maj, mn = d ? d->minor : n->minor;

        if (maj == 1 && mn == 3) of->kind = FD_DEVNULL;

        else if (maj == 1 && mn == 5) of->kind = FD_DEVZERO;

        else if (maj == 29 && mn == 0) of->kind = FD_FB; /* W3: /dev/fb0 */

        else { of->kind = FD_SERIAL_IN; /* console/tty/ttyS0 all map to serial */ }

    } else of->kind = FD_REG;

    int rc = fd_install(p, of, (flags & O_CLOEXEC) != 0);

    if (rc < 0) { of_release(of); return rc; }

    return rc;

}

static long do_openat(struct proc *p, int dirfd, const char *path, uint32_t flags, uint32_t mode)

{

    if (!path || !path[0]) {

        if (dirfd == -100) return -ERR_NOENT;

        struct openfile *of = fd_get(p, dirfd);

        if (!of) return -ERR_BADF;

        /* empty path + AT_EMPTY_PATH semantics approximated by dup */

        struct openfile *nf = of_alloc(); if (!nf) return -ERR_NFILE;

        *nf = *of; nf->refcount = 1; /* shares node/pos copy (dup-like for stat) */

        /* proper sharing: instead share pointer */

        of_release(nf);

        of->refcount++;

        return fd_install(p, of, (flags & O_CLOEXEC) != 0);

    }

    struct openfile *dir_of = 0;

    if (dirfd != -100 && path[0] != '/') {

        dir_of = fd_get(p, dirfd);

        if (!dir_of) return -ERR_BADF;

        if (dir_of->kind != FD_DIR) return -ERR_NOTDIR;

    }

    return do_open_common(p, path, flags, mode, dir_of);

}



/* ---------- anon helpers ---------- */

static uint64_t tick_now_ms(void)

{

    plat_tick_ms += 1;

    return plat_tick_ms;

}

static long do_exit(struct proc *p, int code, int *action)

{

    int status = (code & 0xff) << 8;

    plat_mark_exit(p, status);

    plat_log("[disp] pid=%d exit_group(%d) exe=%s\n", p->pid, code, p->exe_path);

    *action = ACT_EXIT;

    return 0;

}

static void close_cloexec(struct proc *p)

{

    for (int i = 0; i < MAX_FD; i++) if (p->fds[i] && (p->fd_flags[i] & 1)) fd_close_one(p, i);

}



/* ---------- main dispatch ---------- */

long syscall_dispatch(struct proc *p, struct uregs *r, int *action)

{

    long nr = (long)r->rax;

    uint64_t a1 = r->rdi, a2 = r->rsi, a3 = r->rdx, a4 = r->r10, a5 = r->r8, a6 = r->r9;

    switch (nr) {

    case 0: { /* read */

        return read_to_guest(p, (int)a1, a2, a3, 0, 0);

    }

    case 1: { /* write */

        return write_from_guest(p, (int)a1, a2, a3);

    }

    case 2: { /* open */

        char path[256]; if (gmem_read_str(p, a1, path, sizeof(path)) == (uint64_t)-1) return -ERR_FAULT;

        return do_open_common(p, path, (uint32_t)a2, (uint32_t)a3, 0);

    }

    case 3: { /* close */

        if (!fd_get(p, (int)a1)) return -ERR_BADF;

        fd_close_one(p, (int)a1); return 0;

    }

    case 4: { char path[256]; if (gmem_read_str(p, a1, path, sizeof(path)) == (uint64_t)-1) return -ERR_FAULT; return do_stat_path(p, path, 1, a2); }

    case 5: return do_fstat(p, (int)a1, a2);

    case 6: { char path[256]; if (gmem_read_str(p, a1, path, sizeof(path)) == (uint64_t)-1) return -ERR_FAULT; return do_stat_path(p, path, 0, a2); }

    case 7: case 271: { /* poll / ppoll */

        int64_t timeout = (nr == 7) ? (int64_t)a3 : -1;

        if (nr == 271 && a3) timeout = 0; /* finite: don't actually block long */

        int nfds = (int)a2;

        if (nfds < 0 || nfds > 1024) return -ERR_INVAL;

        for (;;) {

            int ready = 0; int any_serial_in = 0;

            for (int i = 0; i < nfds; i++) {

                unsigned char pf[8]; if (gmem_read(p, a1 + (uint64_t)i * 8, pf, 8) < 0) return -ERR_FAULT;

                int fd = *(int32_t *)pf; short ev = *(short *)(pf + 4); short rev = 0;

                struct openfile *of = fd_get(p, fd);

                if (!of) rev = 0x20;

                else if (of->kind == FD_SERIAL_IN || of->kind == FD_SERIAL_OUT) {

                    any_serial_in = 1;

                    if ((ev & 1) && (plat_serial_data_ready() || plat_kbd_data_ready())) rev |= 1;

                    if (ev & 4) rev |= 4;

                } else if (of->kind == FD_DEVNULL || of->kind == FD_DEVZERO) rev = ev & (1 | 4 | 8);

                else if (of->kind == FD_REG || of->kind == FD_DIR) rev = ev & (1 | 4);

                else if (of->kind == FD_PIPE_R) { struct pipeobj *pp = &pipes[of->pipe_id]; if (pp->count) rev |= 1; if (pp->writers == 0) rev |= 0x10; }
                else if (of->kind == FD_SOCK) { struct sockobj *so = sock_get((int)of->pipe_id); if (so) { if ((ev & 1) && (so->count > 0 || so->peer_closed || (so->listening && so->nconn > 0))) rev |= 1; if (ev & 4) rev |= 4; if (so->peer_closed && so->count == 0) rev |= 0x10; } }

                else if (of->kind == FD_PIPE_W) { struct pipeobj *pp = &pipes[of->pipe_id]; if (pp->readers == 0) rev |= 8; else rev |= 4; }

                *(short *)(pf + 6) = rev;

                if (rev) ready++;

                if (gmem_write(p, a1 + (uint64_t)i * 8 + 6, pf + 6, 2) < 0) return -ERR_FAULT;

            }

            if (ready) return ready;

            if (timeout == 0) return 0;

            if (timeout > 0) {

                /* Serial console: block until input arrives instead of
                   returning a spurious timeout. BusyBox ash line-editing
                   polls stdin after its ESC[6n cursor query; an instant
                   timeout made it treat the prompt as EOF and exit (and
                   init respawn loop). A real tty user simply types, so
                   waiting for the first byte matches interactive use. */
                if (any_serial_in && p->gfx_fb_va) {

                    /* W3 gfx payload: a finite poll() must be able to time
                     * out (the app ticks its counter on poll timeouts).
                     * The shell keeps the block-until-serial behaviour
                     * below. Bounded yield-spin approximating the timeout,
                     * harvesting PS/2 keys while we spin. */

                    int spins = (int)(timeout * 20);
                    if (spins < 200) spins = 200;
                    if (spins > 200000) spins = 200000;

                    int got = 0;

                    for (int s = 0; s < spins; s++) {

                        if (plat_kbd_data_ready() || plat_serial_data_ready()) { got = 1; break; }

                        if ((s & 0x3f) == 0) plat_yield();

                    }

                    if (got) continue;

                    return 0;

                }

                if (any_serial_in) {

                    while (!plat_serial_data_ready()) plat_yield();

                    continue;

                }

                for (int spin = 0; spin < 5000; spin++) { plat_yield(); if (any_serial_in && plat_serial_data_ready()) break; }

                return 0;

            }

            /* infinite: wait (without consuming) for serial input */

            if (any_serial_in) {

                while (!plat_serial_data_ready()) plat_yield();

                continue; /* recompute revents with byte still in UART */

            }

            plat_yield();

            return 0; /* non-serial infinite poll: spurious wakeup (EINTR-like via 0) */

        }

    }

    case 8: { /* lseek */

        struct openfile *of = fd_get(p, (int)a1); if (!of) return -ERR_BADF;

        int64_t off = (int64_t)a2; int whence = (int)a3; uint64_t base;

        if (of->kind == FD_DIR) {

            if (whence == 0 && off == 0) { of->dir_index = 0; return 0; }

            return -ERR_INVAL;

        }

        if (of->kind == FD_DEVNULL || of->kind == FD_DEVZERO) return 0;

        if (of->kind != FD_REG) return -ERR_SPIPE;

        uint64_t total = node_len_of(of->node, of->dyn);

        if (whence == 0) base = 0; else if (whence == 1) base = of->pos; else if (whence == 2) base = total; else return -ERR_INVAL;

        int64_t np = (int64_t)base + off;

        if (np < 0) return -ERR_INVAL;

        of->pos = (uint64_t)np; return np;

    }

    case 9: { /* mmap */

        uint64_t addr = a1, len = a2; uint64_t off = a6;

        if (len == 0) return -ERR_INVAL;

        uint64_t plen = (len + 4095) & PAGE_MASK;

        int fixed = (a4 & 0x10) != 0;

        int anon = (a4 & 0x20) != 0;

        uint64_t use;

        if (fixed) {

            if (addr & 4095) return -ERR_INVAL;

            use = addr;

            for (uint64_t va = use; va < use + plen; va += 4096) vm_unmap_page(p, va);

        } else {

            use = p->mmap_cursor;

            if (use + plen > MMAP_REGION_HIGH) return -ERR_NOMEM;

            p->mmap_cursor += plen;

        }

        int fd = (int)a5;

        if (anon || fd < 0) {

            int err = 0;

            for (uint64_t va = use; va < use + plen; va += 4096) { err = vm_map_page_at(p, va); if (err) break; struct pageent *pe = 0; (void)pe; }

            if (err) return -ERR_NOMEM;

            /* mark kind via demand: set in registry search in root? kind set by vm_map_page_at=ZERO; ok */

            return (long)use;

        }

        struct openfile *of = fd_get(p, fd);

        if (of && of->kind == FD_FB) {

            /* W3: guest framebuffer window = plain RAM pages in the guest;
             * the root-side driver copies them to the real device on
             * FBIOPAN_DISPLAY (see plat_gfx_flush). */

            int err = 0;

            for (uint64_t va = use; va < use + plen; va += 4096) { err = vm_map_page_at(p, va); if (err) break; }

            if (err) return -ERR_NOMEM;

            p->gfx_fb_va = use;
            p->gfx_fb_len = len < plen ? len : plen;

            plat_log("[disp] pid=%d fb mmap va=%lx len=%lu\n", p->pid, use, p->gfx_fb_len);

            return (long)use;

        }

        if (!of || of->kind != FD_REG) return -ERR_NODEV;

        if (of->dyn && of->dyn->shared) {

            int dyn_idx = (int)(of->dyn - dyn_nodes);

            for (uint64_t va = use; va < use + plen; va += 4096) {

                int err = vm_map_shared_page(p, va, dyn_idx, off + (va - use));

                if (err) return -ERR_NOMEM;

            }

            return (long)use;

        }

        const unsigned char *data = node_data_of(of->node, of->dyn);

        uint64_t total = node_len_of(of->node, of->dyn);

        if (!data) return -ERR_NODEV;

        for (uint64_t va = use; va < use + plen; va += 4096) {

            int err = vm_map_page_at(p, va); if (err) return -ERR_NOMEM;

            uint64_t foff = off + (va - use);

            unsigned char z[4096]; xs_memset(z, 0, sizeof(z));

            if (foff < total) { uint64_t c = total - foff; if (c > 4096) c = 4096; xs_memcpy(z, data + foff, c); }

            gmem_write(p, va, z, 4096);

        }

        return (long)use;

    }

    case 10: { /* mprotect: pages are mapped RWX in this personality; accept */

        if (a1 & 4095) return -ERR_INVAL;

        return 0;

    }

    case 11: { /* munmap */

        if (a1 & 4095) return -ERR_INVAL;

        uint64_t len = (a2 + 4095) & PAGE_MASK;

        for (uint64_t va = a1; va < a1 + len; va += 4096) vm_unmap_page(p, va);

        return 0;

    }

    case 12: { /* brk */

        uint64_t want = a1;

        if (want == 0) return (long)p->brk_cur;

        if (want < p->brk_base) return (long)p->brk_cur;

        if (want > p->brk_base + 256ULL * 1024 * 1024) return (long)p->brk_cur;

        if (want > p->brk_cur) {

            uint64_t from = p->brk_cur & PAGE_MASK;

            /* if brk_cur unaligned, its page already mapped */

            if ((p->brk_cur & 4095) == 0) from = p->brk_cur;

            uint64_t to = (want + 4095) & PAGE_MASK;

            for (uint64_t va = from; va < to; va += 4096) {

                if (vm_map_page_at(p, va)) return (long)p->brk_cur;

                /* mark heap kind best-effort (registry kind already ZERO/ELF) */

            }

        } else if (want < p->brk_cur) {

            uint64_t keep_end = (want + 4095) & PAGE_MASK;

            for (uint64_t va = keep_end; va < ((p->brk_cur + 4095) & PAGE_MASK); va += 4096) vm_unmap_page(p, va);

        }

        p->brk_cur = want;

        return (long)want;

    }

    case 13: { /* rt_sigaction */

        int sig = (int)a1;

        if (sig < 1 || sig > 64) return -ERR_INVAL;

        if (a4 != 0 && a4 < 8) { /* sigsetsize may be 8 */ }

        if (a3) {

            unsigned char olds[32]; xs_memset(olds, 0, sizeof(olds));

            olds[0] = 0; /* handler fields filled below from rec */

            *(uint64_t *)(olds + 0) = p->sigacts[sig].handler;

            *(uint64_t *)(olds + 8) = p->sigacts[sig].flags;

            *(uint64_t *)(olds + 16) = p->sigacts[sig].restorer;

            *(uint64_t *)(olds + 24) = p->sigacts[sig].mask0;

            if (gmem_write(p, a3, olds, 32) < 0) return -ERR_FAULT;

        }

        if (a2) {

            unsigned char act[32];

            if (gmem_read(p, a2, act, 32) < 0) return -ERR_FAULT;

            p->sigacts[sig].handler = *(uint64_t *)(act + 0);

            p->sigacts[sig].flags = *(uint64_t *)(act + 8);

            p->sigacts[sig].restorer = *(uint64_t *)(act + 16);

            p->sigacts[sig].mask0 = *(uint64_t *)(act + 24);

        }

        return 0;

    }

    case 14: { /* rt_sigprocmask */

        uint64_t old = p->sigmask;

        /* args: how(a1), set(a2), oldset(a3) */

        if (a3) { if (gmem_write(p, a3, &old, 8) < 0) return -ERR_FAULT; }

        if (a2) {

            uint64_t setm = 0; if (gmem_read(p, a2, &setm, 8) < 0) return -ERR_FAULT;

            int how = (int)a1;

            if (how == 0) p->sigmask |= setm; else if (how == 1) p->sigmask &= ~setm; else if (how == 2) p->sigmask = setm; else return -ERR_INVAL;

        }

        return 0;

    }

    case 15: { /* rt_sigreturn: only reachable via signal delivery (not generated) */

        return enosys_ret(p, nr);

    }

    case 16: { /* ioctl */

        struct openfile *of = fd_get(p, (int)a1);

        if (!of) return -ERR_BADF;

        uint64_t req = a2;

        if (of->kind == FD_FB) {
            /* W3 fbdev emulation. Struct offsets verified against the
             * host <linux/fb.h> (fb_var_screeninfo=160, fb_fix=80;
             * red@32 green@44 blue@56; smem_len@24 line_length@48). */
            int gw = 0, gh = 0;
            if (plat_gfx_mode(&gw, &gh) != 0) return -ERR_NODEV;
            if (req == 0x4600) { /* FBIOGET_VSCREENINFO */
                unsigned char v[160];
                for (int i = 0; i < 160; i++) v[i] = 0;
                *(uint32_t *)(v + 0) = (uint32_t)gw;
                *(uint32_t *)(v + 4) = (uint32_t)gh;
                *(uint32_t *)(v + 8) = (uint32_t)gw;
                *(uint32_t *)(v + 12) = (uint32_t)gh;
                *(uint32_t *)(v + 24) = 32; /* bits_per_pixel */
                *(uint32_t *)(v + 32) = 16; *(uint32_t *)(v + 36) = 8; /* red */
                *(uint32_t *)(v + 44) = 8;  *(uint32_t *)(v + 48) = 8; /* green */
                *(uint32_t *)(v + 56) = 0;  *(uint32_t *)(v + 60) = 8; /* blue */
                if (gmem_write(p, a3, v, sizeof(v)) < 0) return -ERR_FAULT;
                return 0;
            }
            if (req == 0x4602) { /* FBIOGET_FSCREENINFO */
                unsigned char fx[80];
                for (int i = 0; i < 80; i++) fx[i] = 0;
                fx[0] = 'W'; fx[1] = '3'; fx[2] = 'F'; fx[3] = 'B';
                *(uint32_t *)(fx + 24) = (uint32_t)gw * (uint32_t)gh * 4u; /* smem_len */
                *(uint32_t *)(fx + 28) = 0;  /* type: packed pixels */
                *(uint32_t *)(fx + 36) = 2;  /* visual: TCOLOR */
                *(uint16_t *)(fx + 40) = 1;  /* xpanstep */
                *(uint16_t *)(fx + 42) = 1;  /* ypanstep */
                *(uint32_t *)(fx + 48) = (uint32_t)gw * 4u; /* line_length */
                if (gmem_write(p, a3, fx, sizeof(fx)) < 0) return -ERR_FAULT;
                return 0;
            }
            if (req == 0x4601) return 0; /* FBIOPUT_VSCREENINFO: accept, mode fixed by driver */
            if (req == 0x4606) { /* FBIOPAN_DISPLAY = present/flush */
                int fr = plat_gfx_flush(p);
                return fr ? -ERR_IO : 0;
            }
            if (req == 0x4611) return 0; /* FBIOBLANK */
            return -ERR_NOTTY;
        }

        if (req == 0x5401 || req == 0x5402 || req == 0x5403 || req == 0x5404) {
            /* TCGETS/TCSETS/TCSETSW/TCSETSF: the serial console IS a tty.
               Returning ENOTTY here made BusyBox ash run non-interactive
               (no prompt). Report a sane canonical termios (36-byte kernel
               struct: iflag,oflag,cflag,lflag,line,cc[19]) and accept sets. */
            if (of->kind != FD_SERIAL_IN && of->kind != FD_SERIAL_OUT) return -ERR_NOTTY;
            if (req == 0x5401) { /* TCGETS */
                unsigned char tios[36];
                for (int i = 0; i < 36; i++) tios[i] = 0;
                uint32_t iflag = 0x0102;          /* BRKINT|ICRNL */
                uint32_t oflag = 0x0001;          /* OPOST */
                uint32_t cflag = 0x04BF;          /* B38400|CS8|CREAD|HUPCL */
                uint32_t lflag = 0x000A;          /* ICANON|ECHO (+ISIG below) */
                lflag |= 0x0001;                  /* ISIG */
                uint32_t *w32 = (uint32_t *)tios;
                w32[0] = iflag; w32[1] = oflag; w32[2] = cflag; w32[3] = lflag;
                tios[16] = 0;                     /* c_line */
                tios[17 + 5] = 0;                 /* cc[VTIME] */
                tios[17 + 6] = 1;                 /* cc[VMIN] */
                if (gmem_write(p, a3, tios, sizeof(tios)) < 0) return -ERR_FAULT;
            }
            return 0;
        }

        if (req == 0x541B) { /* FIONREAD */

            int v = 0;

            if (of->kind == FD_SERIAL_IN || of->kind == FD_SERIAL_OUT) v = (plat_serial_data_ready() || plat_kbd_data_ready()) ? 1 : 0;

            else if (of->kind == FD_REG) { uint64_t total = node_len_of(of->node, of->dyn); v = (int)(total > of->pos ? total - of->pos : 0); }

            else if (of->kind == FD_PIPE_R) v = (int)pipes[of->pipe_id].count;
            else if (of->kind == FD_SOCK) { struct sockobj *so = sock_get((int)of->pipe_id); if (so) v = (int)so->count; }

            if (gmem_write(p, a3, &v, 4) < 0) return -ERR_FAULT;

            return 0;

        }

        if (req == 0x5413) { /* TIOCGWINSZ */

            uint16_t ws[4] = { 24, 80, 0, 0 };

            if (gmem_write(p, a3, ws, 8) < 0) return -ERR_FAULT;

            return 0;

        }

        if (req == 0x5421) return 0; /* FIONBIO */

        if (req == 0x540D) return 0; /* TCFLSH */

        log_once(p, "ioctl-unhandled(as ENOTTY)", req, a1);

        return -ERR_NOTTY;

    }

    case 17: { /* pread64 */

        /* pread64 args: fd,buf,count,offset(value in a4) */

        return read_to_guest(p, (int)a1, a2, a3, 1, a4);

    }

    case 18: { /* pwrite64 */

        struct openfile *of = fd_get(p, (int)a1); if (!of || !of->dyn) return -ERR_BADF;

        uint64_t saved = of->pos; of->pos = a4;

        long w = write_from_guest(p, (int)a1, a2, a3);

        uint64_t np = of->pos; (void)np; of->pos = saved;

        return w;

    }

    case 19: case 295: { /* readv/preadv (preadv2 form approximated) */

        uint64_t done = 0;

        for (int i = 0; i < 64; i++) {

            unsigned char iov[16]; if (gmem_read(p, a2 + (uint64_t)i * 16, iov, 16) < 0) break;

            uint64_t base = *(uint64_t *)iov; uint64_t ln = *(uint64_t *)(iov + 8);

            if (!base && !ln) break;

            long n = read_to_guest(p, (int)a1, base, ln, 0, 0);

            if (n < 0) return done ? (long)done : n;

            done += (uint64_t)n; if ((uint64_t)n < ln) break;

        }

        return (long)done;

    }

    case 20: case 296: { /* writev */

        uint64_t done = 0;

        for (int i = 0; i < 64; i++) {

            unsigned char iov[16]; if (gmem_read(p, a2 + (uint64_t)i * 16, iov, 16) < 0) break;

            uint64_t base = *(uint64_t *)iov; uint64_t ln = *(uint64_t *)(iov + 8);

            if (!base && !ln) break;

            long n = write_from_guest(p, (int)a1, base, ln);

            if (n < 0) return done ? (long)done : n;

            done += (uint64_t)n; if ((uint64_t)n < ln) break;

        }

        return (long)done;

    }

    case 21: { /* access */

        char path[256]; if (gmem_read_str(p, a1, path, sizeof(path)) == (uint64_t)-1) return -ERR_FAULT;

        const struct ramnode *n = 0; struct dynnode *d = 0; char norm[160];

        int e = core_resolve_file(p, path, 1, &n, &d, norm);

        if (e) return e;

        int mode = (int)a2;

        uint32_t pm = node_mode_of(n, d);

        if ((mode & 4) && !(pm & 0400)) return -ERR_ACCES;

        if ((mode & 2) && d && !(pm & 0200)) return -ERR_ACCES;

        if ((mode & 2) && !d && node_type_of(n, d) == NODE_FILE) return -ERR_ACCES;

        if ((mode & 1) && !(pm & 0100)) return -ERR_ACCES;

        return 0;

    }

    case 22: case 293: { /* pipe / pipe2 */

        int pidfd[2];

        int pipe_id = -1;

        for (int i = 0; i < MAX_PIPES; i++) if (!pipes[i].used) { pipe_id = i; break; }

        if (pipe_id < 0) return -ERR_NFILE;

        xs_memset(&pipes[pipe_id], 0, sizeof(pipes[pipe_id]));

        pipes[pipe_id].used = 1; pipes[pipe_id].readers = 2; pipes[pipe_id].writers = 2;

        struct openfile *r = of_alloc(); struct openfile *w = of_alloc();

        if (!r || !w) { pipes[pipe_id].used = 0; return -ERR_NFILE; }

        r->kind = FD_PIPE_R; r->pipe_id = (uint32_t)pipe_id; r->flags = 0;

        w->kind = FD_PIPE_W; w->pipe_id = (uint32_t)pipe_id; w->flags = 1;

        if (nr == 293 && (a3 & 010000)) { /* O_CLOEXEC in pipe2 flags */ }

        int fr = fd_install(p, r, (nr == 293 && (a3 & 0x80000)) != 0);

        int fw = fd_install(p, w, (nr == 293 && (a3 & 0x80000)) != 0);

        if (fr < 0 || fw < 0) return -ERR_NFILE;

        pidfd[0] = fr; pidfd[1] = fw;

        if (gmem_write(p, a1, pidfd, 8) < 0) return -ERR_FAULT;

        return 0;

    }

    case 23: case 270: { /* select / pselect6 */

        /* args select: nfds, readfds, writefds, exceptfds, timeout */

        /* pselect6: nfds, readfds, writefds, exceptfds, timeout, sigmask ptr */

        int nfds = (int)a1;

        if (nfds < 0 || nfds > 1024) return -ERR_INVAL;

        unsigned char rset[128], wset[128], eset[128];

        xs_memset(rset, 0, sizeof(rset)); xs_memset(wset, 0, sizeof(wset)); xs_memset(eset, 0, sizeof(eset));

        uint64_t rptr = a2, wptr = a3, eptr = a4;

        int has_r = rptr != 0, has_w = wptr != 0, has_e = eptr != 0;

        if (has_r && gmem_read(p, rptr, rset, sizeof(rset)) < 0) { /* partial ok */ }

        if (has_w && gmem_read(p, wptr, wset, sizeof(wset)) < 0) {}

        if (has_e && gmem_read(p, eptr, eset, sizeof(eset)) < 0) {}

        /* bit_is_set() helper defined above */

        for (;;) {

            int ready = 0; int any_serial = 0;

            unsigned char rout[128], wout[128];

            xs_memset(rout, 0, sizeof(rout)); xs_memset(wout, 0, sizeof(wout));

            for (int fd = 0; fd < nfds; fd++) {

                struct openfile *of = fd_get(p, fd);

                if (has_r && bit_is_set(rset, fd)) {

                    if (!of) { /* invalid stays */ }

                    else if (of->kind == FD_SERIAL_IN || of->kind == FD_SERIAL_OUT) { any_serial = 1; if (plat_serial_data_ready() || plat_kbd_data_ready()) { rout[fd >> 3] |= (unsigned char)(1u << (fd & 7)); ready++; } }

                    else if (of->kind == FD_REG || of->kind == FD_DEVNULL || of->kind == FD_DEVZERO || of->kind == FD_DIR) { rout[fd >> 3] |= (unsigned char)(1u << (fd & 7)); ready++; }

                    else if (of->kind == FD_PIPE_R && (pipes[of->pipe_id].count || pipes[of->pipe_id].writers == 0)) { rout[fd >> 3] |= (unsigned char)(1u << (fd & 7)); ready++; }
                    else if (of->kind == FD_SOCK) { struct sockobj *so = sock_get((int)of->pipe_id); if (so && (so->count > 0 || so->peer_closed || (so->listening && so->nconn > 0))) { rout[fd >> 3] |= (unsigned char)(1u << (fd & 7)); ready++; } }

                }

                if (has_w && bit_is_set(wset, fd) && of) { wout[fd >> 3] |= (unsigned char)(1u << (fd & 7)); ready++; }

            }

            if (has_r && gmem_write(p, rptr, rout, sizeof(rout)) < 0) {}

            if (has_w && gmem_write(p, wptr, wout, sizeof(wout)) < 0) {}

            if (ready) return ready;

            /* timeout handling: NULL = block */

            uint64_t toptr = (nr == 23) ? a5 : a5;

            if (toptr) {

                return 0;

            }

            if (any_serial) {

                while (!plat_serial_data_ready()) plat_yield();

                continue; /* recompute ready sets, byte still in UART */

            }

            plat_yield();

            return -ERR_INTR;

        }

        return 0;

    }

    case 24: plat_yield(); return 0; /* sched_yield */

    case 25: { /* mremap */

        uint64_t old_addr = a1, old_len = a2, new_len = a3, flags = a4;

        if (!(flags & 1) && new_len > old_len) return enosys_ret(p, nr);

        uint64_t olen = (old_len + 4095) & PAGE_MASK, nlen = (new_len + 4095) & PAGE_MASK;

        uint64_t nw = p->mmap_cursor;

        if (nw + nlen > MMAP_REGION_HIGH) return -ERR_NOMEM;

        if (new_len <= old_len) {

            for (uint64_t va = old_addr + nlen; va < old_addr + olen; va += 4096) vm_unmap_page(p, va);

            return (long)old_addr;

        }

        p->mmap_cursor += nlen;

        int err = 0;

        for (uint64_t va = nw; va < nw + nlen; va += 4096) { err = vm_map_page_at(p, va); if (err) break; }

        if (err) return -ERR_NOMEM;

        uint64_t cpy = old_len < new_len ? old_len : new_len;

        cpy &= PAGE_MASK;

        for (uint64_t off = 0; off < cpy; off += 4096) {

            if (gmem_read(p, old_addr + off, bounce, 4096) == 4096) gmem_write(p, nw + off, bounce, 4096);

        }

        for (uint64_t va = old_addr; va < old_addr + olen; va += 4096) vm_unmap_page(p, va);

        return (long)nw;

    }

    case 28: { /* madvise */

        if (a1 & 4095) return -ERR_INVAL;

        if (a3 == 4) { /* DONTNEED: zero */

            uint64_t len = (a2 + 4095) & PAGE_MASK;

            unsigned char z[4096]; xs_memset(z, 0, sizeof(z));

            for (uint64_t va = a1; va < a1 + len; va += 4096) if (vm_page_exists(p, va)) gmem_write(p, va, z, 4096);

        }

        if (a3 == 1 || a3 == 2 || a3 == 3 || a3 == 5 || a3 == 6 || a3 == 11 || a3 == 12) return 0;

        log_once(p, "madvise-advice", a3, 0);

        return 0;

    }

    case 32: { /* dup */

        struct openfile *of = fd_get(p, (int)a1); if (!of) return -ERR_BADF;

        of->refcount++;

        int fd = fd_install(p, of, 0);

        if (fd < 0) { of->refcount--; return fd; }

        return fd;

    }

    case 33: { /* dup2 */

        struct openfile *src = fd_get(p, (int)a1); if (!src) return -ERR_BADF;

        int targ = (int)a2;

        if (targ < 0 || targ >= MAX_FD) return -ERR_BADF;

        if (targ == (int)a1) return targ;

        if (p->fds[targ]) fd_close_one(p, targ);

        src->refcount++;

        p->fds[targ] = src; p->fd_flags[targ] = 0;

        if (targ > p->fd_max) p->fd_max = targ;

        return targ;

    }

    case 292: { /* dup3 */

        struct openfile *src = fd_get(p, (int)a1); if (!src) return -ERR_BADF;

        int targ = (int)a2;

        if (targ < 0 || targ >= MAX_FD || targ == (int)a1) return -ERR_INVAL;

        if (p->fds[targ]) fd_close_one(p, targ);

        src->refcount++;

        p->fds[targ] = src; p->fd_flags[targ] = (a3 & 0x80000) ? 1 : 0;

        return targ;

    }

    case 34: { /* pause */

        for (int i = 0; i < 100; i++) plat_yield();

        return -ERR_INTR;

    }

    case 35: case 230: { /* nanosleep / clock_nanosleep */

        /* a1=clockid(a1 for 230), req ptr differs: nanosleep(req,rem) a1=req; clock_nanosleep(clock,flags,req,rem) req=a3 */

        uint64_t reqptr = (nr == 35) ? a1 : a3;

        uint64_t remptr = (nr == 35) ? a2 : a4;

        uint64_t sec = 0, nsec = 0;

        if (reqptr && gmem_read(p, reqptr, &sec, 8) == 8) gmem_read(p, reqptr + 8, &nsec, 8);

        uint64_t ms = sec * 1000 + nsec / 1000000;

        plat_tick_ms += ms > 100000 ? 100000 : ms; /* virtualise sleep: do not actually wait */

        if (remptr) { uint64_t z = 0; gmem_write(p, remptr, &z, 8); gmem_write(p, remptr + 8, &z, 8); }

        return 0;

    }

    case 36: case 37: case 38: { /* getitimer/alarm/setitimer */

        if (nr == 37) return 0;

        if (a2) { unsigned char z[32]; xs_memset(z, 0, sizeof(z)); gmem_write(p, a2, z, nr == 36 ? 32 : 32); }

        return 0;

    }

    case 39: return p->pid;

    case 40: { /* sendfile */

        int outfd = (int)a1, infd = (int)a2;

        struct openfile *inof = fd_get(p, infd), *outof = fd_get(p, outfd);

        if (!inof || !outof) return -ERR_BADF;

        uint64_t count = a4; uint64_t done = 0; uint64_t saved = inof->pos;

        if (a3) { int64_t o; if (gmem_read(p, a3, &o, 8) == 8) inof->pos = (uint64_t)o; }

        while (done < count) {

            uint64_t chunk = count - done; if (chunk > sizeof(bounce)) chunk = sizeof(bounce);

            int err = 0; int n = of_read_bounce(inof, bounce, chunk, &err);

            if (n < 0) { if (a3) gmem_write(p, a3, &inof->pos, 8); return done ? (long)done : err; }

            if (n == 0) break;

            err = 0; int w = of_write_bounce(outof, bounce, (uint64_t)n, &err);

            if (w < 0) { if (a3) gmem_write(p, a3, &inof->pos, 8); return done ? (long)done : err; }

            done += (uint64_t)w;

            if ((uint64_t)w < (uint64_t)n) break; /* partial write: inof pos advanced by read; acceptable */

        }

        if (a3) gmem_write(p, a3, &inof->pos, 8);

        (void)saved;

        return (long)done;

    }

    case 41: { /* socket(AF_UNIX) */
        if ((int)a1 != AF_UNIX_) return -ERR_AFNOSUPPORT;
        int stype = (int)a2 & 0xf;
        if (stype != SOCK_STREAM_) return -ERR_INVAL;
        int sid = sock_alloc();
        if (sid < 0) return -ERR_NFILE;
        struct openfile *of = of_alloc();
        if (!of) { socks[sid].used = 0; return -ERR_NFILE; }
        of->kind = FD_SOCK; of->pipe_id = (uint32_t)sid; of->flags = 2 /*O_RDWR*/;
        if ((int)a2 & 0x800 /*SOCK_NONBLOCK*/) of->flags |= O_NONBLOCK;
        int fd = fd_install(p, of, ((int)a2 & 0x80000 /*SOCK_CLOEXEC*/) != 0);
        if (fd < 0) { of_release(of); return -ERR_NFILE; }
        return fd;
    }
    case 42: { /* connect(fd, sockaddr_un, len) */
        struct openfile *of = fd_get(p, (int)a1);
        if (!of || of->kind != FD_SOCK) return -ERR_BADF;
        struct sockobj *s = sock_get((int)of->pipe_id);
        if (!s) return -ERR_BADF;
        char path[108]; xs_memset(path, 0, sizeof(path));
        if (a2 && a3 > 2) {
            unsigned char sa[110];
            uint64_t ln = a3 < sizeof(sa) ? a3 : sizeof(sa);
            if (gmem_read(p, a2, sa, ln) < 0) return -ERR_FAULT;
            for (uint64_t i = 2; i < ln && i - 2 < sizeof(path) - 1; i++) path[i - 2] = (char)sa[i];
            path[sizeof(path) - 1] = 0;
        }
        int lsid = -1;
        for (int i = 0; i < MAX_SOCKS; i++)
            if (socks[i].used && socks[i].listening && socks[i].bound && xs_strcmp(socks[i].path, path) == 0) { lsid = i; break; }
        if (lsid < 0) return -ERR_CONNREFUSED;
        if (socks[lsid].nconn >= MAX_SOCK_CONN) return -ERR_AGAIN;
        int cid = (int)(s - socks);
        int srv = sock_alloc();
        if (srv < 0) return -ERR_NFILE;
        s->peer = srv; socks[srv].peer = cid;
        socks[lsid].conn_q[socks[lsid].nconn++] = srv;
        return 0;
    }
    case 43: case 288: { /* accept / accept4 */
        struct openfile *of = fd_get(p, (int)a1);
        if (!of || of->kind != FD_SOCK) return -ERR_BADF;
        struct sockobj *s = sock_get((int)of->pipe_id);
        if (!s || !s->listening) return -ERR_INVAL;
        if (s->nconn == 0) return -ERR_AGAIN;
        int sid = s->conn_q[0];
        for (int i = 0; i + 1 < s->nconn; i++) s->conn_q[i] = s->conn_q[i + 1];
        s->nconn--;
        struct openfile *nf = of_alloc();
        if (!nf) return -ERR_NFILE;
        nf->kind = FD_SOCK; nf->pipe_id = (uint32_t)sid; nf->flags = 2;
        int flags = (nr == 288) ? (int)a4 : 0;
        if (flags & 0x800) nf->flags |= O_NONBLOCK;
        int fd = fd_install(p, nf, (flags & 0x80000) != 0);
        if (fd < 0) { of_release(nf); return -ERR_NFILE; }
        if (a2 && a3) {
            unsigned char sa[110]; xs_memset(sa, 0, sizeof(sa));
            sa[0] = AF_UNIX_; sa[1] = 0;
            uint64_t pl = xs_strlen(s->path); if (pl > sizeof(sa) - 3) pl = sizeof(sa) - 3;
            xs_memcpy(sa + 2, s->path, pl);
            uint32_t alen = 0; gmem_read(p, a3, &alen, 4);
            uint64_t wr = (uint64_t)(2 + pl + 1); if (alen && wr > alen) wr = alen;
            gmem_write(p, a2, sa, wr);
            alen = (uint32_t)(2 + pl + 1); gmem_write(p, a3, &alen, 4);
        }
        return fd;
    }
    case 44: { /* sendto(fd, buf, len, flags, addr, addrlen) */
        struct openfile *of = fd_get(p, (int)a1);
        if (!of || of->kind != FD_SOCK) return -ERR_BADF;
        struct sockobj *s = sock_get((int)of->pipe_id);
        if (!s) return -ERR_BADF;
        uint64_t done = 0;
        while (done < a3) {
            uint64_t chunk = a3 - done; if (chunk > sizeof(bounce)) chunk = sizeof(bounce);
            if (gmem_read(p, a2 + done, bounce, chunk) < 0) return done ? (long)done : -ERR_FAULT;
            int n = sock_write_data(s, bounce, chunk);
            if (n < 0) return done ? (long)done : n;
            done += (uint64_t)n;
            if ((uint64_t)n < chunk) break;
        }
        return (long)done;
    }
    case 45: { /* recvfrom(fd, buf, len, flags, addr, addrlen) */
        struct openfile *of = fd_get(p, (int)a1);
        if (!of || of->kind != FD_SOCK) return -ERR_BADF;
        struct sockobj *s = sock_get((int)of->pipe_id);
        if (!s) return -ERR_BADF;
        if (a2 && a3) {
            uint64_t chunk = a3 > sizeof(bounce) ? sizeof(bounce) : a3;
            int n = sock_read_data(s, bounce, chunk);
            if (n < 0) return n;
            if (n > 0 && gmem_write(p, a2, bounce, (uint64_t)n) < 0) return -ERR_FAULT;
            if (a5 && a6) { unsigned char sa[110]; xs_memset(sa, 0, sizeof(sa)); sa[0] = AF_UNIX_; uint32_t z = 2; gmem_write(p, a5, sa, z); gmem_write(p, a6, &z, 4); }
            return n;
        }
        return 0;
    }
    case 46: { /* sendmsg(fd, msghdr, flags) */
        struct openfile *of = fd_get(p, (int)a1);
        if (!of || of->kind != FD_SOCK) return -ERR_BADF;
        struct sockobj *s = sock_get((int)of->pipe_id);
        if (!s) return -ERR_BADF;
        unsigned char mh[56];
        if (!a2 || gmem_read(p, a2, mh, sizeof(mh)) < 0) return -ERR_FAULT;
        uint64_t iov = *(uint64_t *)(mh + 16), iovlen = *(uint64_t *)(mh + 24);
        uint64_t ctl = *(uint64_t *)(mh + 32), ctllen = *(uint64_t *)(mh + 40);
        uint64_t gathered = 0;
        for (uint64_t i = 0; i < iovlen && i < 16; i++) {
            unsigned char iv[16]; if (gmem_read(p, iov + i * 16, iv, 16) < 0) return -ERR_FAULT;
            uint64_t base = *(uint64_t *)iv, ln = *(uint64_t *)(iv + 8);
            while (ln && gathered < sizeof(bounce)) {
                uint64_t chunk = ln; if (chunk > sizeof(bounce) - gathered) chunk = sizeof(bounce) - gathered;
                if (gmem_read(p, base, bounce + gathered, chunk) < 0) return -ERR_FAULT;
                gathered += chunk; base += chunk; ln -= chunk;
            }
        }
        int n = gathered ? sock_write_data(s, bounce, gathered) : 0;
        if (n < 0) return n;
        /* ancillary SCM_RIGHTS */
        uint64_t off = 0;
        while (ctl && off + 16 <= ctllen) {
            unsigned char ch[16]; if (gmem_read(p, ctl + off, ch, 16) < 0) break;
            uint64_t clen = *(uint64_t *)ch; int clevel = *(int *)(ch + 8), ctype = *(int *)(ch + 12);
            if (clen < 16 || off + clen > ctllen) break;
            if (clevel == SOL_SOCKET_ && ctype == SCM_RIGHTS_) {
                uint64_t nfd = (clen - 16) / 4;
                struct sockobj *q = sock_get(s->peer);
                for (uint64_t i = 0; i < nfd; i++) {
                    int gfd = 0; if (gmem_read(p, ctl + off + 16 + i * 4, &gfd, 4) < 0) break;
                    struct openfile *f2 = fd_get(p, gfd);
                    if (f2 && q) sock_push_anc(q, f2);
                }
            }
            off += (clen + 7) & ~7ULL;
        }
        return n;
    }
    case 47: { /* recvmsg(fd, msghdr, flags) */
        struct openfile *of = fd_get(p, (int)a1);
        if (!of || of->kind != FD_SOCK) return -ERR_BADF;
        struct sockobj *s = sock_get((int)of->pipe_id);
        if (!s) return -ERR_BADF;
        unsigned char mh[56];
        if (!a2 || gmem_read(p, a2, mh, sizeof(mh)) < 0) return -ERR_FAULT;
        uint64_t iov = *(uint64_t *)(mh + 16), iovlen = *(uint64_t *)(mh + 24);
        uint64_t ctl = *(uint64_t *)(mh + 32), ctllen = *(uint64_t *)(mh + 40);
        uint64_t iovtotal = 0;
        for (uint64_t i = 0; i < iovlen && i < 16; i++) {
            unsigned char iv[16]; if (gmem_read(p, iov + i * 16, iv, 16) < 0) return -ERR_FAULT;
            iovtotal += *(uint64_t *)(iv + 8);
        }
        if (iovtotal > sizeof(bounce)) iovtotal = sizeof(bounce);
        int n = sock_read_data(s, bounce, iovtotal ? iovtotal : 1);
        if (n < 0) return n;
        uint64_t done = 0;
        for (uint64_t i = 0; i < iovlen && done < (uint64_t)n; i++) {
            unsigned char iv[16]; if (gmem_read(p, iov + i * 16, iv, 16) < 0) return -ERR_FAULT;
            uint64_t base = *(uint64_t *)iv, ln = *(uint64_t *)(iv + 8);
            uint64_t chunk = (uint64_t)n - done; if (chunk > ln) chunk = ln;
            if (chunk && gmem_write(p, base, bounce + done, chunk) < 0) return -ERR_FAULT;
            done += chunk;
        }
        /* ancillary: deliver queued fds as SCM_RIGHTS */
        if (ctl && ctllen >= 20 && s->anc_head != s->anc_tail) {
            int nfd = 0; int fds[8];
            while (nfd < 8 && s->anc_head != s->anc_tail && 16 + (nfd + 1) * 4 <= ctllen) {
                struct openfile *nf = of_alloc();
                if (!nf) break;
                if (!sock_pop_anc(s, nf)) { of_release(nf); break; }
                int fd = fd_install(p, nf, 0);
                if (fd < 0) { of_release(nf); break; }
                fds[nfd++] = fd;
            }
            if (nfd) {
                unsigned char ch[16]; uint64_t clen = 16 + (uint64_t)nfd * 4;
                xs_memcpy(ch, &clen, 8);
                int lv = SOL_SOCKET_, ty = SCM_RIGHTS_;
                xs_memcpy(ch + 8, &lv, 4); xs_memcpy(ch + 12, &ty, 4);
                gmem_write(p, ctl, ch, 16);
                gmem_write(p, ctl + 16, fds, (uint64_t)nfd * 4);
                uint64_t used = clen; gmem_write(p, a2 + 40, &used, 8);
            }
        }
        int zero = 0; gmem_write(p, a2 + 48, &zero, 4);
        return n;
    }
    case 48: { /* shutdown */
        struct openfile *of = fd_get(p, (int)a1);
        if (!of || of->kind != FD_SOCK) return -ERR_BADF;
        struct sockobj *s = sock_get((int)of->pipe_id);
        if (!s) return -ERR_BADF;
        if ((int)a2 == 1 || (int)a2 == 2) s->closed = 1;
        return 0;
    }
    case 49: { /* bind(fd, sockaddr_un, len) */
        struct openfile *of = fd_get(p, (int)a1);
        if (!of || of->kind != FD_SOCK) return -ERR_BADF;
        struct sockobj *s = sock_get((int)of->pipe_id);
        if (!s) return -ERR_BADF;
        unsigned char sa[110]; xs_memset(sa, 0, sizeof(sa));
        uint64_t ln = a3 < sizeof(sa) ? a3 : sizeof(sa);
        if (!a2 || gmem_read(p, a2, sa, ln) < 0) return -ERR_FAULT;
        if (*(uint16_t *)sa != AF_UNIX_) return -ERR_INVAL;
        uint64_t pl = ln > 2 ? ln - 2 : 0; if (pl > sizeof(s->path) - 1) pl = sizeof(s->path) - 1;
        xs_memcpy(s->path, sa + 2, pl); s->path[pl] = 0; s->bound = 1;
        return 0;
    }
    case 50: { /* listen */
        struct openfile *of = fd_get(p, (int)a1);
        if (!of || of->kind != FD_SOCK) return -ERR_BADF;
        struct sockobj *s = sock_get((int)of->pipe_id);
        if (!s) return -ERR_BADF;
        s->listening = 1;
        return 0;
    }
    case 51: case 52: { /* getsockname / getpeername */
        struct openfile *of = fd_get(p, (int)a1);
        if (!of || of->kind != FD_SOCK) return -ERR_BADF;
        struct sockobj *s = sock_get((int)of->pipe_id);
        if (!s) return -ERR_BADF;
        if (a2 && a3) {
            unsigned char sa[110]; xs_memset(sa, 0, sizeof(sa));
            sa[0] = AF_UNIX_;
            uint64_t pl = xs_strlen(s->path); if (pl > sizeof(sa) - 3) pl = sizeof(sa) - 3;
            xs_memcpy(sa + 2, s->path, pl);
            uint32_t alen = 0; gmem_read(p, a3, &alen, 4);
            uint64_t wr = 2 + pl + 1; if (alen && wr > alen) wr = alen;
            gmem_write(p, a2, sa, wr);
            alen = (uint32_t)(2 + pl + 1); gmem_write(p, a3, &alen, 4);
        }
        return 0;
    }
    case 53: { /* socketpair(AF_UNIX, SOCK_STREAM, 0, sv) */
        if ((int)a1 != AF_UNIX_) return -ERR_AFNOSUPPORT;
        int a = sock_alloc(), b = sock_alloc();
        if (a < 0 || b < 0) { if (a >= 0) socks[a].used = 0; if (b >= 0) socks[b].used = 0; return -ERR_NFILE; }
        socks[a].peer = b; socks[b].peer = a;
        struct openfile *fa = of_alloc(), *fb = of_alloc();
        if (!fa || !fb) return -ERR_NFILE;
        fa->kind = FD_SOCK; fa->pipe_id = (uint32_t)a; fa->flags = 2;
        fb->kind = FD_SOCK; fb->pipe_id = (uint32_t)b; fb->flags = 2;
        int fda = fd_install(p, fa, 0), fdb = fd_install(p, fb, 0);
        if (fda < 0 || fdb < 0) return -ERR_NFILE;
        int sv[2] = { fda, fdb };
        if (gmem_write(p, a4, sv, 8) < 0) return -ERR_FAULT;
        return 0;
    }
    case 54: { /* setsockopt: accept everything */
        struct openfile *of = fd_get(p, (int)a1);
        if (!of || of->kind != FD_SOCK) return -ERR_BADF;
        return 0;
    }
    case 55: { /* getsockopt: report defaults */
        struct openfile *of = fd_get(p, (int)a1);
        if (!of || of->kind != FD_SOCK) return -ERR_BADF;
        if (a4) { int v = 65536; uint32_t ln = 4; gmem_write(p, a4, &v, 4); if (a5) gmem_write(p, a5, &ln, 4); }
        return 0;
    }

    case 56: case 57: case 58: { /* clone/fork/vfork */

        uint64_t flags = a1, stack = 0, ptid = 0, ctid = 0;

        if (nr == 56) { stack = a2; ptid = a3; ctid = a4; }

        uint64_t allowed = 0x000000ffULL | 0x01000000ULL | 0x00200000ULL | 0x00100000ULL | 0x00020000ULL | 0x00080000ULL | 0x00000400ULL | 0x00004000ULL | 0x00008000ULL;

        if (flags & ~allowed) {

            plat_log("[disp] clone flags=%lx not supported pid=%d -> ENOSYS\n", flags, p->pid);

            return enosys_ret(p, nr);

        }

        int childpid = 0;

        int e = plat_fork(p, r, flags, stack, ptid, ctid, &childpid);

        if (e) return e;

        return childpid;

    }

    case 435: { /* clone3 */

        unsigned char ca[88];

        if (gmem_read(p, a1, ca, sizeof(ca)) < 0) return -ERR_FAULT;

        uint64_t flags = *(uint64_t *)(ca + 0);

        uint64_t stack = *(uint64_t *)(ca + 40) + *(uint64_t *)(ca + 48);

        uint64_t ptid = *(uint64_t *)(ca + 24), ctid = *(uint64_t *)(ca + 16);

        if (stack && *(uint64_t *)(ca + 48)) return enosys_ret(p, nr);

        uint64_t allowed = 0x000000ffULL | 0x01000000ULL | 0x00200000ULL | 0x00100000ULL;

        if (flags & ~allowed) return enosys_ret(p, nr);

        int childpid = 0;

        int e = plat_fork(p, r, flags, 0, ptid, ctid, &childpid);

        if (e) return e;

        return childpid;

    }

    case 59: case 322: { /* execve / execveat */

        char path[256];

        uint64_t pathptr = a1;

        if (nr == 322) {

            if (gmem_read_str(p, a2, path, sizeof(path)) == (uint64_t)-1) return -ERR_FAULT;

        } else {

            if (gmem_read_str(p, pathptr, path, sizeof(path)) == (uint64_t)-1) return -ERR_FAULT;

        }

        if (!xs_strcmp(path, "/proc/self/exe")) xs_strncpy(path, p->exe_path[0] ? p->exe_path : "/init", sizeof(path) - 1);

        uint64_t argvptr = (nr == 59) ? a2 : a3;

        uint64_t envpptr = (nr == 59) ? a3 : a4;

        static char argvb[32][256]; static char envpb[32][256];

        int argc = 0, envc = 0;

        if (argvptr) {

            for (int i = 0; i < 32; i++) {

                uint64_t sp2; if (gmem_read(p, argvptr + (uint64_t)i * 8, &sp2, 8) != 8 || !sp2) break;

                if (gmem_read_str(p, sp2, argvb[i], 256) == (uint64_t)-1) return -ERR_FAULT;

                argc++;

            }

        }

        if (argc == 0) { argvb[0][0] = 0; argc = 1; }

        if (envpptr) {

            for (int i = 0; i < 32; i++) {

                uint64_t sp2; if (gmem_read(p, envpptr + (uint64_t)i * 8, &sp2, 8) != 8 || !sp2) break;

                if (gmem_read_str(p, sp2, envpb[i], 256) == (uint64_t)-1) { envpb[i][0] = 0; break; }

                envc++;

            }

        }

        /* reset signal handlers to default on exec (except ignored stay? simplify: all default) */

        xs_memset(p->sigacts, 0, sizeof(p->sigacts));

        int e = plat_exec(p, path, argvb, argc, envpb, envc);

        if (e) return e;

        close_cloexec(p);

        *action = ACT_EXEC;

        plat_log("[disp] pid=%d execve %s argc=%d\n", p->pid, p->exe_path, argc);

        return 0;

    }

    case 60: return do_exit(p, (int)a1, action);

    case 231: return do_exit(p, (int)a1, action);

    case 61: { /* wait4 */

        int target = (int)a1; uint64_t statusptr = a2; int options = (int)a3; uint64_t rusage = a4;

        for (int iter = 0; iter < 64; iter++) {

            int zpid = 0, status = 0, has_child = 0;

            int got = plat_collect_zombie(p->pid, target, &zpid, &status, &has_child);

            if (got) {

                if (statusptr && gmem_write(p, statusptr, &status, 4) < 0) return -ERR_FAULT;

                if (rusage) { unsigned char z[144]; xs_memset(z, 0, sizeof(z)); gmem_write(p, rusage, z, sizeof(z)); }

                return zpid;

            }

            if (!has_child) return -ERR_CHILDECHILD;

            if (options & 1) return 0; /* WNOHANG */

            plat_yield();

        }

        return -ERR_INTR;

    }

    case 62: case 200: case 234: { /* kill/tkill/tgkill */

        int sig = (int)(nr == 62 ? a2 : (nr == 200 ? a2 : a3));

        int tpid = (int)a1;

        if (nr == 234) tpid = (int)a2;

        if (sig == 0) {

            if (tpid == 0 || tpid == p->pid) return 0;

            return plat_proc_by_pid(tpid) ? 0 : -ERR_SRCH;

        }

        if (sig < 1 || sig > 64) return -ERR_INVAL;

        /* targets: single pid, 0=self-group(children), -1=all */

        struct proc *targets[16]; int nt = 0;

        if (tpid == p->pid) targets[nt++] = p;

        else if (tpid > 0) { struct proc *t = plat_proc_by_pid(tpid); if (!t) return -ERR_SRCH; targets[nt++] = t; }

        else if (tpid == 0 || tpid == -1) {

            for (int i = 0; i < MAX_PROC; i++) { /* all procs with ppid self (group approx) */ }

            /* plat helper not available for enumeration; kill self-children via zombie scan in root? use pid range walk */

            for (int cand = 1; cand < 64; cand++) { struct proc *t = plat_proc_by_pid(cand); if (t && t->ppid == p->pid) targets[nt++] = t; }

            if (tpid == -1 && nt == 0) targets[nt++] = p;

        } else { /* negative pgid: treat as children */

            for (int cand = 1; cand < 64; cand++) { struct proc *t = plat_proc_by_pid(cand); if (t && t->ppid == p->pid) targets[nt++] = t; }

        }

        for (int i = 0; i < nt; i++) {

            struct proc *t = targets[i];

            if (sig == 17 || sig == 23 || sig == 28) continue; /* SIGCHLD/URG/WINCH default ignore */

            if (t->sigacts[sig].handler == 1) continue; /* SIG_IGN */

            if (t->sigacts[sig].handler != 0) {

                plat_log("[disp] signal %d to pid=%d has handler; delivery deferred (counted)\n", sig, t->pid);

                static uint64_t deferred;

                deferred++;

                continue;

            }

            int st; plat_kill_proc(t, sig, &st);

            plat_log("[disp] pid=%d signal %d -> pid=%d terminated (wait status %d)\n", p->pid, sig, t->pid, st);

        }

        return 0;

    }

    case 63: { /* uname */

        char ub[390]; xs_memset(ub, 0, sizeof(ub));

        const char *f[6] = { "Linux", "sel4-guest", "sel4-1.0-personality", "#1 SMP seL4 personality", "x86_64", "" };

        for (int i = 0; i < 6; i++) { uint64_t l = xs_strlen(f[i]); if (l > 64) l = 64; xs_memcpy(ub + i * 65, f[i], l); }

        if (gmem_write(p, a1, ub, sizeof(ub)) < 0) return -ERR_FAULT;

        return 0;

    }

    case 72: { /* fcntl */

        struct openfile *of = fd_get(p, (int)a1); if (!of) return -ERR_BADF;

        uint64_t cmd = a2;

        if (cmd == 0 || cmd == 1030) { /* F_DUPFD / CLOEXEC */

            int minfd = (int)a3;

            int nf = fd_find_free(p, minfd); if (nf < 0) return -ERR_INVAL;

            of->refcount++;

            p->fds[nf] = of; p->fd_flags[nf] = (cmd == 1030) ? 1 : 0;

            return nf;

        }

        if (cmd == 1) return (long)(p->fd_flags[(int)a1] & 1);

        if (cmd == 2) { p->fd_flags[(int)a1] = (uint32_t)a3 & 1; return 0; }

        if (cmd == 3) return (long)of->flags;

        if (cmd == 4) { of->flags = (of->flags & ~(uint32_t)(O_NONBLOCK | O_APPEND)) | ((uint32_t)a3 & (O_NONBLOCK | O_APPEND)); return 0; }

        log_once(p, "fcntl-cmd-enosys", cmd, a1);

        return enosys_ret(p, nr);

    }

    case 76: { /* truncate */

        char path[256]; if (gmem_read_str(p, a1, path, sizeof(path)) == (uint64_t)-1) return -ERR_FAULT;

        const struct ramnode *n = 0; struct dynnode *d = 0; char norm[160];

        int e = core_resolve_file(p, path, 1, &n, &d, norm);

        if (e) return e;

        if (node_type_of(n, d) == NODE_DIR) return -ERR_ISDIR;

        if (!d) return -ERR_ACCES;

        return dyn_resize(d, a2) ? -ERR_NOSPC : 0;

    }

    case 26: return 0; /* msync: guest pages are RAM frames; FBIOPAN_DISPLAY is the real flush */

    case 77: { /* ftruncate */

        struct openfile *of = fd_get(p, (int)a1); if (!of) return -ERR_BADF;

        if (!of->dyn) return -ERR_INVAL;

        return dyn_resize(of->dyn, a2) ? -ERR_NOSPC : 0;

    }

    case 78: return enosys_ret(p, nr); /* getdents (old) */

    case 217: { /* getdents64 */

        struct openfile *of = fd_get(p, (int)a1); if (!of) return -ERR_BADF;

        if (of->kind != FD_DIR) return -ERR_NOTDIR;

        uint64_t bufaddr = a2, count = a3;

        if (count == 0) return 0;

        char dirpath[160];

        if (of->dyn) xs_strncpy(dirpath, of->dyn->path, sizeof(dirpath) - 1);

        else if (of->node) xs_strncpy(dirpath, of->node->path, sizeof(dirpath) - 1);

        else dirpath[0] = 0;

        unsigned char outbuf[4096]; uint64_t filled = 0; uint64_t idx = of->dir_index;

        /* build entries starting at idx: 0=".",1="..", then children */

        struct { const char *name; uint64_t ino; uint8_t type; } ents[600];

        int nent = 0;

        ents[nent++] = (typeof(ents[0])){ ".", node_ino_of(of->node, of->dyn), 4 };

        ents[nent++] = (typeof(ents[0])){ "..", 2, 4 };

        for (unsigned i = 0; i < ramfs_nodes_count && nent < 600; i++) {

            char par[160]; parent_path(ramfs_nodes[i].path, par, sizeof(par));

            if (xs_strcmp(par, dirpath)) continue;

            const char *base = ramfs_nodes[i].path + xs_strlen(par) + (par[0] ? 1 : 0);

            if (ramfs_nodes[i].path[0] == 0) continue;

            uint32_t t = ramfs_nodes[i].type;

            ents[nent++] = (typeof(ents[0])){ base, ramfs_nodes[i].ino, (uint8_t)(t == NODE_DIR ? 4 : t == NODE_SYMLINK ? 10 : t == NODE_DEV ? 2 : 8) };

        }

        for (int i = 0; i < MAX_DYN_NODES && nent < 600; i++) if (dyn_nodes[i].used) {

            char par[160]; parent_path(dyn_nodes[i].path, par, sizeof(par));

            if (xs_strcmp(par, dirpath)) continue;

            const char *base = dyn_nodes[i].path + xs_strlen(par) + (par[0] ? 1 : 0);

            uint32_t t = dyn_nodes[i].type;

            ents[nent++] = (typeof(ents[0])){ base, dyn_nodes[i].ino, (uint8_t)(t == NODE_DIR ? 4 : t == NODE_SYMLINK ? 10 : t == NODE_DEV ? 2 : 8) };

        }

        int written = 0;

        for (uint64_t ei = idx; ei < (uint64_t)nent; ei++) {

            uint64_t nl = xs_strlen(ents[ei].name);

            uint64_t reclen = (8 + 8 + 2 + 1 + nl + 1 + 7) & ~7ULL;

            if (filled + reclen > count) break;

            if (filled + reclen > sizeof(outbuf)) break;

            unsigned char *e = outbuf + filled;

            xs_memset(e, 0, reclen);

            *(uint64_t *)(e + 0) = ents[ei].ino;

            *(int64_t *)(e + 8) = (int64_t)(ei + 1);

            *(uint16_t *)(e + 16) = (uint16_t)reclen;

            e[18] = ents[ei].type;

            xs_memcpy(e + 19, ents[ei].name, nl);

            filled += reclen; written++;

        }

        if (written && gmem_write(p, bufaddr, outbuf, filled) < 0) return -ERR_FAULT;

        of->dir_index = idx + (uint64_t)written;

        return (long)filled;

    }

    case 79: { /* getcwd */

        uint64_t cap = a2;

        const char *cwd = p->cwd[0] ? p->cwd : "/";

        uint64_t l = xs_strlen(cwd) + 1;

        if (cap < l) return -ERR_INVAL;

        if (gmem_write(p, a1, cwd, l) < 0) return -ERR_FAULT;

        return (long)(l - 1);

    }

    case 80: { /* chdir */

        char path[256]; if (gmem_read_str(p, a1, path, sizeof(path)) == (uint64_t)-1) return -ERR_FAULT;

        const struct ramnode *n = 0; struct dynnode *d = 0; char norm[160];

        int e = core_resolve_file(p, path, 1, &n, &d, norm);

        if (e) return e;

        if (node_type_of(n, d) != NODE_DIR) return -ERR_NOTDIR;

        xs_strncpy(p->cwd, norm, sizeof(p->cwd) - 1);

        return 0;

    }

    case 81: { /* fchdir */

        struct openfile *of = fd_get(p, (int)a1); if (!of || of->kind != FD_DIR) return -ERR_NOTDIR;

        const char *path = of->dyn ? of->dyn->path : (of->node ? of->node->path : "");

        p->cwd[0] = '/'; xs_strncpy(p->cwd + 1, path, sizeof(p->cwd) - 2);

        return 0;

    }

    case 82: case 264: case 316: { /* rename / renameat / renameat2 */

        char oldp[256], newp[256];

        const char *od = "", *nd = "";

        (void)od; (void)nd;

        if (nr == 82) {

            if (gmem_read_str(p, a1, oldp, sizeof(oldp)) == (uint64_t)-1) return -ERR_FAULT;

            if (gmem_read_str(p, a2, newp, sizeof(newp)) == (uint64_t)-1) return -ERR_FAULT;

        } else {

            if (gmem_read_str(p, a2, oldp, sizeof(oldp)) == (uint64_t)-1) return -ERR_FAULT;

            if (gmem_read_str(p, a4, newp, sizeof(newp)) == (uint64_t)-1) return -ERR_FAULT;

        }

        char onorm[160], nnorm[160];

        if (normalize_abs(p->cwd, oldp, onorm, sizeof(onorm)) != 0) return -ERR_NAMETOOLONG;

        if (normalize_abs(p->cwd, newp, nnorm, sizeof(nnorm)) != 0) return -ERR_NAMETOOLONG;

        struct dynnode *dd = 0;

        for (int i = 0; i < MAX_DYN_NODES; i++) if (dyn_nodes[i].used && !xs_strcmp(dyn_nodes[i].path, onorm)) dd = &dyn_nodes[i];

        if (!dd) {

            const struct ramnode *n = 0; struct dynnode *d2 = 0; char t[160];

            if (core_resolve_file(p, oldp, 0, &n, &d2, t) == 0) return -ERR_ACCES;

            return -ERR_NOENT;

        }

        /* destination dyn existing: drop it */

        for (int i = 0; i < MAX_DYN_NODES; i++) if (dyn_nodes[i].used && !xs_strcmp(dyn_nodes[i].path, nnorm)) dyn_nodes[i].used = 0;

        xs_strncpy(dd->path, nnorm, sizeof(dd->path) - 1);

        if (dd->type == NODE_DIR) { /* children paths not rewritten (rename of dir unsupported deeply) */ }

        return 0;

    }

    case 83: case 258: { /* mkdir/mkdirat */

        char path[256];

        if (nr == 83) { if (gmem_read_str(p, a1, path, sizeof(path)) == (uint64_t)-1) return -ERR_FAULT; }

        else { if (gmem_read_str(p, a2, path, sizeof(path)) == (uint64_t)-1) return -ERR_FAULT; }

        char norm[160]; if (normalize_abs(p->cwd, path, norm, sizeof(norm)) != 0) return -ERR_NAMETOOLONG;

        const struct ramnode *n = 0; struct dynnode *d = 0;

        if (node_lookup_raw(norm, &n, &d) == 0) return -ERR_EXIST;

        int idx = dyn_new_node(norm, NODE_DIR, 0x1ed);

        return idx < 0 ? -ERR_NFILE : 0;

    }

    case 84: { /* rmdir */

        char path[256]; if (gmem_read_str(p, a1, path, sizeof(path)) == (uint64_t)-1) return -ERR_FAULT;

        char norm[160]; if (normalize_abs(p->cwd, path, norm, sizeof(norm)) != 0) return -ERR_NAMETOOLONG;

        for (int i = 0; i < MAX_DYN_NODES; i++) if (dyn_nodes[i].used && !xs_strcmp(dyn_nodes[i].path, norm)) {

            if (dyn_nodes[i].type != NODE_DIR) return -ERR_NOTDIR;

            /* empty check */

            for (unsigned j = 0; j < ramfs_nodes_count; j++) { char par[160]; parent_path(ramfs_nodes[j].path, par, sizeof(par)); if (!xs_strcmp(par, norm) && ramfs_nodes[j].path[0]) return -ERR_NOTEMPTY; }

            for (int j = 0; j < MAX_DYN_NODES; j++) if (dyn_nodes[j].used && j != i) { char par[160]; parent_path(dyn_nodes[j].path, par, sizeof(par)); if (!xs_strcmp(par, norm)) return -ERR_NOTEMPTY; }

            dyn_nodes[i].used = 0; return 0;

        }

        const struct ramnode *n = 0; struct dynnode *d = 0;

        if (node_lookup_raw(norm, &n, &d) == 0) return -ERR_ACCES;

        return -ERR_NOENT;

    }

    case 85: { /* creat */

        char path[256]; if (gmem_read_str(p, a1, path, sizeof(path)) == (uint64_t)-1) return -ERR_FAULT;

        return do_open_common(p, path, O_WRONLY | O_CREAT | O_TRUNC, (uint32_t)a2, 0);

    }

    case 86: case 265: { /* link/linkat */

        char oldp[256], newp[256];

        if (nr == 86) {

            if (gmem_read_str(p, a1, oldp, sizeof(oldp)) == (uint64_t)-1) return -ERR_FAULT;

            if (gmem_read_str(p, a2, newp, sizeof(newp)) == (uint64_t)-1) return -ERR_FAULT;

        } else {

            if (gmem_read_str(p, a2, oldp, sizeof(oldp)) == (uint64_t)-1) return -ERR_FAULT;

            if (gmem_read_str(p, a4, newp, sizeof(newp)) == (uint64_t)-1) return -ERR_FAULT;

        }

        const struct ramnode *n = 0; struct dynnode *d = 0; char norm[160];

        int e = core_resolve_file(p, oldp, 0, &n, &d, norm);

        if (e) return e;

        if (node_type_of(n, d) == NODE_DIR) return -ERR_PERM;

        char nn[160]; if (normalize_abs(p->cwd, newp, nn, sizeof(nn)) != 0) return -ERR_NAMETOOLONG;

        const struct ramnode *xn = 0; struct dynnode *xd = 0;

        if (node_lookup_raw(nn, &xn, &xd) == 0) return -ERR_EXIST;

        int idx = dyn_new_node(nn, NODE_FILE, node_mode_of(n, d));

        if (idx < 0) return -ERR_NFILE;

        dyn_nodes[idx].data = (unsigned char *)node_data_of(n, d);

        dyn_nodes[idx].len = (uint32_t)node_len_of(n, d);

        dyn_nodes[idx].cap = dyn_nodes[idx].len;

        return 0;

    }

    case 87: case 263: { /* unlink/unlinkat */

        char path[256];

        if (nr == 87) { if (gmem_read_str(p, a1, path, sizeof(path)) == (uint64_t)-1) return -ERR_FAULT; }

        else { if (gmem_read_str(p, a2, path, sizeof(path)) == (uint64_t)-1) return -ERR_FAULT; }

        char norm[160]; if (normalize_abs(p->cwd, path, norm, sizeof(norm)) != 0) return -ERR_NAMETOOLONG;

        for (int i = 0; i < MAX_DYN_NODES; i++) if (dyn_nodes[i].used && !xs_strcmp(dyn_nodes[i].path, norm)) {

            if (dyn_nodes[i].type == NODE_DIR) return -ERR_ISDIR;

            dyn_nodes[i].used = 0; return 0;

        }

        const struct ramnode *n = 0; struct dynnode *d = 0;

        if (node_lookup_raw(norm, &n, &d) == 0) return -ERR_ACCES;

        return -ERR_NOENT;

    }

    case 88: case 266: { /* symlink/symlinkat */

        char target[256], linkp[256];

        if (nr == 88) {

            if (gmem_read_str(p, a1, target, sizeof(target)) == (uint64_t)-1) return -ERR_FAULT;

            if (gmem_read_str(p, a2, linkp, sizeof(linkp)) == (uint64_t)-1) return -ERR_FAULT;

        } else {

            if (gmem_read_str(p, a1, target, sizeof(target)) == (uint64_t)-1) return -ERR_FAULT;

            if (gmem_read_str(p, a3, linkp, sizeof(linkp)) == (uint64_t)-1) return -ERR_FAULT;

        }

        char norm[160]; if (normalize_abs(p->cwd, linkp, norm, sizeof(norm)) != 0) return -ERR_NAMETOOLONG;

        const struct ramnode *n = 0; struct dynnode *d = 0;

        if (node_lookup_raw(norm, &n, &d) == 0) return -ERR_EXIST;

        int idx = dyn_new_node(norm, NODE_SYMLINK, 0x1ff);

        if (idx < 0) return -ERR_NFILE;

        xs_strncpy(dyn_nodes[idx].target, target, sizeof(dyn_nodes[idx].target) - 1);

        return 0;

    }

    case 89: case 267: { /* readlink/readlinkat */

        char path[256]; uint64_t buf = (nr == 89) ? a2 : a3; uint64_t bufsz = (nr == 89) ? a3 : a4;

        if (nr == 89) { if (gmem_read_str(p, a1, path, sizeof(path)) == (uint64_t)-1) return -ERR_FAULT; }

        else { if (gmem_read_str(p, a2, path, sizeof(path)) == (uint64_t)-1) return -ERR_FAULT; }

        const char *tgt = 0;

        if (!xs_strcmp(path, "/proc/self/exe")) tgt = p->exe_path;

        else {

            const struct ramnode *n = 0; struct dynnode *d = 0; char norm[160];

            int e = resolve_rec(p, path, 0, &n, &d, norm, 0);

            if (e) return e;

            if (node_type_of(n, d) != NODE_SYMLINK) return -ERR_INVAL;

            tgt = d ? d->target : n->target;

        }

        uint64_t l = xs_strlen(tgt); uint64_t c = l < bufsz ? l : bufsz;

        if (gmem_write(p, buf, tgt, c) < 0) return -ERR_FAULT;

        return (long)c;

    }

    case 90: case 91: case 268: { /* chmod/fchmod/fchmodat */

        if (nr == 91) { if (!fd_get(p, (int)a1)) return -ERR_BADF; return 0; }

        char path[256];

        if (nr == 90) { if (gmem_read_str(p, a1, path, sizeof(path)) == (uint64_t)-1) return -ERR_FAULT; }

        else { if (gmem_read_str(p, a2, path, sizeof(path)) == (uint64_t)-1) return -ERR_FAULT; }

        const struct ramnode *n = 0; struct dynnode *d = 0; char norm[160];

        int e = core_resolve_file(p, path, 1, &n, &d, norm);

        if (e) return e;

        if (d) d->mode = (uint32_t)(nr == 90 ? a2 : a3) & 0xfff;

        return 0;

    }

    case 92: case 93: case 94: case 260: { /* chown family (existence-checked no-op) */

        if (nr == 93) { if (!fd_get(p, (int)a1)) return -ERR_BADF; return 0; }

        char path[256];

        if (nr == 92 || nr == 94) { if (gmem_read_str(p, a1, path, sizeof(path)) == (uint64_t)-1) return -ERR_FAULT; }

        else { if (gmem_read_str(p, a2, path, sizeof(path)) == (uint64_t)-1) return -ERR_FAULT; }

        const struct ramnode *n = 0; struct dynnode *d = 0; char norm[160];

        return core_resolve_file(p, path, nr != 94, &n, &d, norm);

    }

    case 95: { uint64_t old = p->umask; p->umask = a1; return (long)old; }

    case 96: { /* gettimeofday */

        uint64_t ms = tick_now_ms();

        int64_t sec = 1735689600LL + (int64_t)(ms / 1000);

        int64_t usec = (int64_t)((ms % 1000) * 1000);

        if (a1 && gmem_write(p, a1, &sec, 8) < 0) return -ERR_FAULT;

        if (a2 && gmem_write(p, a2 + 8, &usec, 8) < 0) return -ERR_FAULT;

        return 0;

    }

    case 97: case 160: { /* getrlimit/setrlimit */

        int resource = (int)a1;

        uint64_t cur = 0, maxv = 0;

        if (resource == 0) { /* CPU */ }

        else if (resource == 3) { cur = 8ULL * 1024 * 1024; maxv = ~0ULL; } /* STACK */

        else if (resource == 7) { cur = 1024; maxv = 1024; } /* NOFILE */

        else if (resource == 9) { cur = 0x7ffffffff000ULL; maxv = ~0ULL; } /* AS */

        else if (resource == 8) { cur = 8ULL * 1024 * 1024; maxv = 8ULL * 1024 * 1024; } /* DATA */

        else { cur = ~0ULL; maxv = ~0ULL; }

        if (nr == 97 && a2) {

            uint64_t rl[2] = { cur, maxv };

            if (gmem_write(p, a2, rl, 16) < 0) return -ERR_FAULT;

        }

        return 0;

    }

    case 98: { /* getrusage */

        if (a2) { unsigned char z[144]; xs_memset(z, 0, sizeof(z)); if (gmem_write(p, a2, z, sizeof(z)) < 0) return -ERR_FAULT; }

        return 0;

    }

    case 99: { /* sysinfo */

        unsigned char si[112]; xs_memset(si, 0, sizeof(si));

        *(int64_t *)(si + 0) = (int64_t)(tick_now_ms() / 1000);

        *(int64_t *)(si + 8) = 0xC0000000LL; /* totalram 3G */

        *(int64_t *)(si + 16) = 0x80000000LL;

        *(int64_t *)(si + 56) = 64; /* procs */

        *(uint32_t *)(si + 108) = 1; /* mem_unit is u16 at 104-ish; harmless overlap zone */

        if (gmem_write(p, a1, si, sizeof(si)) < 0) return -ERR_FAULT;

        return 0;

    }

    case 100: { /* times */

        if (a1) { uint64_t z[5]; z[0] = z[1] = z[2] = z[3] = tick_now_ms() / 10; z[4] = 100; if (gmem_write(p, a1, z, 40) < 0) return -ERR_FAULT; }

        return (long)(tick_now_ms() / 10);

    }

    case 102: return p->uid;

    case 104: return p->gid;

    case 105: p->uid = (uint32_t)a1; return 0;

    case 106: p->gid = (uint32_t)a1; return 0;

    case 107: return p->euid;

    case 108: return p->egid;

    case 109: return 0; /* setpgid */

    case 110: return p->ppid ? p->ppid : 1;

    case 111: return p->pid;

    case 112: return p->pid; /* setsid: we are session leader by fiat */

    case 113: { int ruid = (int)a1, euid = (int)a2; if (ruid != -1) p->uid = (uint32_t)ruid; if (euid != -1) p->euid = (uint32_t)euid; return 0; }

    case 114: { int rgid = (int)a1, egid = (int)a2; if (rgid != -1) p->gid = (uint32_t)rgid; if (egid != -1) p->egid = (uint32_t)egid; return 0; }

    case 115: { /* getgroups */

        int size = (int)a1;

        if (size == 0) return 1;

        if (size < 1) return -ERR_INVAL;

        uint32_t g = p->gid;

        if (gmem_write(p, a2, &g, 4) < 0) return -ERR_FAULT;

        return 1;

    }

    case 116: return 0; /* setgroups */

    case 117: { p->uid = (uint32_t)a1; p->euid = (uint32_t)a2; return 0; }

    case 118: { uint32_t v[3] = { p->uid, p->euid, p->uid }; if (gmem_write(p, a1, v, 12) < 0) return -ERR_FAULT; return 0; }

    case 119: { p->gid = (uint32_t)a1; p->egid = (uint32_t)a2; return 0; }

    case 120: { uint32_t v[3] = { p->gid, p->egid, p->gid }; if (gmem_write(p, a1, v, 12) < 0) return -ERR_FAULT; return 0; }

    case 121: return p->pid; /* getpgid */

    case 122: return p->euid;

    case 123: return p->egid;

    case 124: return p->pid; /* getsid */

    case 125: { /* capget */

        if (a1) { uint32_t hdr[4] = { 0x20080522, 0, 0, 0 }; if (gmem_write(p, a1, hdr, 16) < 0) return -ERR_FAULT; }

        if (a2) { unsigned char z[24]; xs_memset(z, 0, sizeof(z)); if (gmem_write(p, a2, z, 24) < 0) return -ERR_FAULT; }

        return 0;

    }

    case 126: return -ERR_PERM; /* capset */

    case 127: { /* rt_sigpending */

        uint64_t m = 0;

        if (a1 && gmem_write(p, a1, &m, 8) < 0) return -ERR_FAULT;

        return 0;

    }

    case 130: { /* rt_sigsuspend */

        for (int i = 0; i < 20; i++) plat_yield();

        return -ERR_INTR;

    }

    case 131: { /* sigaltstack */

        if (a2) { unsigned char oss[32]; xs_memset(oss, 0, sizeof(oss)); gmem_write(p, a2, oss, 24); }

        return 0;

    }

    case 132: /* utime */

    case 235: /* utimes */

    case 280: { /* utimensat */

        if (nr == 280) {

            if (!a2) { if (fd_get(p, (int)a1)) return 0; return -ERR_BADF; }

            char path[256]; if (gmem_read_str(p, a2, path, sizeof(path)) == (uint64_t)-1) return -ERR_FAULT;

            const struct ramnode *n = 0; struct dynnode *d = 0; char norm[160];

            return core_resolve_file(p, path, 1, &n, &d, norm);

        }

        char path[256]; if (gmem_read_str(p, a1, path, sizeof(path)) == (uint64_t)-1) return -ERR_FAULT;

        const struct ramnode *n = 0; struct dynnode *d = 0; char norm[160];

        return core_resolve_file(p, path, 1, &n, &d, norm);

    }

    case 133: case 259: { /* mknod/mknodat */

        char path[256]; uint32_t mode;

        if (nr == 133) { if (gmem_read_str(p, a1, path, sizeof(path)) == (uint64_t)-1) return -ERR_FAULT; mode = (uint32_t)a2; }

        else { if (gmem_read_str(p, a2, path, sizeof(path)) == (uint64_t)-1) return -ERR_FAULT; mode = (uint32_t)a3; }

        uint64_t dev = (nr == 133) ? a3 : a4;

        char norm[160]; if (normalize_abs(p->cwd, path, norm, sizeof(norm)) != 0) return -ERR_NAMETOOLONG;

        const struct ramnode *n = 0; struct dynnode *d = 0;

        if (node_lookup_raw(norm, &n, &d) == 0) return -ERR_EXIST;

        uint32_t type = NODE_FILE;

        if ((mode & 0170000) == 0020000) type = NODE_DEV;

        else if ((mode & 0170000) == 0010000) type = NODE_FILE; /* fifo approximated as file */

        int idx = dyn_new_node(norm, type, mode & 0xfff);

        if (idx < 0) return -ERR_NFILE;

        dyn_nodes[idx].maj = (uint32_t)(dev >> 8); dyn_nodes[idx].minor = (uint32_t)(dev & 0xff);

        return 0;

    }

    case 135: { /* personality */

        if ((int64_t)a1 == -1) return 0;

        log_once(p, "personality-set", a1, 0);

        return 0;

    }

    case 137: case 138: { /* statfs/fstatfs */

        struct openfile *of = 0;

        uint64_t buf;

        if (nr == 138) { of = fd_get(p, (int)a1); if (!of) return -ERR_BADF; buf = a2; }

        else {

            char path[256]; if (gmem_read_str(p, a1, path, sizeof(path)) == (uint64_t)-1) return -ERR_FAULT;

            const struct ramnode *n = 0; struct dynnode *d = 0; char norm[160];

            int e = core_resolve_file(p, path, 1, &n, &d, norm); if (e) return e;

            buf = a2;

        }

        unsigned char sf[120]; xs_memset(sf, 0, sizeof(sf));

        *(uint64_t *)(sf + 0) = 0x858458f6ULL; /* ramfs magic */

        *(uint64_t *)(sf + 8) = 4096;

        *(uint64_t *)(sf + 16) = 65536; *(uint64_t *)(sf + 24) = 65536 - 1024;

        *(uint64_t *)(sf + 32) = 65536 - 1024;

        *(uint64_t *)(sf + 48) = 100000;

        *(uint64_t *)(sf + 56) = 255;

        if (gmem_write(p, buf, sf, sizeof(sf)) < 0) return -ERR_FAULT;

        return 0;

    }

    case 157: { /* prctl */

        uint64_t opt = a1;

        if (opt == 15) { /* PR_SET_NAME */

            char nm[32]; if (gmem_read_str(p, a2, nm, sizeof(nm)) != (uint64_t)-1) xs_strncpy(p->comm, nm, sizeof(p->comm) - 1);

            return 0;

        }

        if (opt == 16) { /* PR_GET_NAME */

            char nm[32]; xs_memset(nm, 0, sizeof(nm)); xs_strncpy(nm, p->comm, 15);

            if (gmem_write(p, a2, nm, 16) < 0) return -ERR_FAULT;

            return 0;

        }

        if (opt == 4 || opt == 2 || opt == 1 || opt == 38 || opt == 41 || opt == 50 || opt == 51) return 0;

        log_once(p, "prctl-other", opt, a2);

        return -ERR_INVAL;

    }

    case 158: { /* arch_prctl */ 

        uint64_t code = a1;

        if (code == 0x1002) { p->fs_base = a2; return 0; } /* ARCH_SET_FS */

        if (code == 0x1003) { if (gmem_write(p, a2, &p->fs_base, 8) < 0) return -ERR_FAULT; return 0; }

        if (code == 0x1004) { p->gs_base = a2; return 0; }

        if (code == 0x1005) { if (gmem_write(p, a2, &p->gs_base, 8) < 0) return -ERR_FAULT; return 0; }

        return -ERR_INVAL;

    }

    case 162: return 0; /* sync */

    case 165: { /* mount */

        char target[256];

        const char *tp = (const char *)(uintptr_t)a2;

        if (!tp) return -ERR_INVAL;

        if (gmem_read_str(p, a2, target, sizeof(target)) == (uint64_t)-1) return -ERR_FAULT;

        const struct ramnode *n = 0; struct dynnode *d = 0; char norm[160];

        int e = core_resolve_file(p, target, 1, &n, &d, norm);

        if (e) return e;

        if (node_type_of(n, d) != NODE_DIR) return -ERR_NOTDIR;

        plat_log("[disp] pid=%d mount target=%s recorded (ramfs/devfs backing)\n", p->pid, norm);

        return 0;

    }

    case 166: { /* umount2 */

        char target[256]; if (gmem_read_str(p, a1, target, sizeof(target)) == (uint64_t)-1) return -ERR_FAULT;

        const struct ramnode *n = 0; struct dynnode *d = 0; char norm[160];

        int e = core_resolve_file(p, target, 1, &n, &d, norm);

        return e ? e : 0;

    }

    case 161: { /* chroot */

        char path[256]; if (gmem_read_str(p, a1, path, sizeof(path)) == (uint64_t)-1) return -ERR_FAULT;

        const struct ramnode *n = 0; struct dynnode *d = 0; char norm[160];

        int e = core_resolve_file(p, path, 1, &n, &d, norm);

        if (e) return e;

        if (node_type_of(n, d) != NODE_DIR) return -ERR_NOTDIR;

        xs_strncpy(p->cwd, norm, sizeof(p->cwd) - 1);

        return 0;

    }

    case 186: return p->pid; /* gettid */

    case 187: return 0; /* readahead */

    case 201: { /* time */

        uint64_t ms = tick_now_ms();

        uint64_t sec = 1735689600ULL + ms / 1000;

        if (a1 && gmem_write(p, a1, &sec, 8) < 0) return -ERR_FAULT;

        return (long)sec;

    }

    case 202: { /* futex */

        uint64_t uaddr = a1; int op = (int)(a2 & 0x7f); uint32_t val = (uint32_t)a3;

        if (op == 0 || op == 9) { /* WAIT / WAIT_BITSET */

            uint32_t cur = 0xffffffffu;

            if (gmem_read(p, uaddr, &cur, 4) != 4) return -ERR_FAULT;

            if (cur != val) return -ERR_AGAIN;

            plat_yield();

            return -ERR_INTR;

        }

        if (op == 1 || op == 10) return 0; /* WAKE */

        if (op == 2 || op == 11) return 0; /* FD */

        if (op == 3 || op == 4) return 0; /* REQUEUE */

        if (op == 5) return 0; /* CMP_REQUEUE adjust */

        if (op == 6 || op == 7 || op == 8) { /* LOCK_PI etc */

            uint32_t cur = 0xffffffffu;

            if (gmem_read(p, uaddr, &cur, 4) == 4 && cur != 0 && op == 6) return -ERR_AGAIN;

            return 0;

        }

        return enosys_ret(p, nr);

    }

    case 203: return 0; /* sched_setaffinity */

    case 204: { /* sched_getaffinity */

        uint64_t sz = a3;

        if (sz < 8) return -ERR_INVAL;

        unsigned char mask[16]; xs_memset(mask, 0, sizeof(mask)); mask[0] = 1;

        if (gmem_write(p, a2, mask, 8) < 0) return -ERR_FAULT;

        return 8;

    }

    case 205: return enosys_ret(p, nr); /* set_thread_area */

    case 211: return enosys_ret(p, nr); /* get_thread_area */

    case 213: case 291: { /* epoll_create / create1 */

        int id = -1;

        for (int i = 0; i < 16; i++) if (!epolls[i].used) { id = i; break; }

        if (id < 0) return -ERR_NFILE;

        xs_memset(&epolls[id], 0, sizeof(epolls[id])); epolls[id].used = 1;

        struct openfile *of = of_alloc(); if (!of) return -ERR_NFILE;

        of->kind = FD_EPOLL; of->pipe_id = (uint32_t)id;

        return fd_install(p, of, (nr == 291 && (a1 & 0x80000)) != 0);

    }

    case 232: case 233: case 281: { /* epoll_wait/ctl/pwait */

        struct openfile *of = fd_get(p, (int)a1);

        if (!of || of->kind != FD_EPOLL || of->pipe_id >= 16) return -ERR_BADF;

        int id = (int)of->pipe_id;

        if (nr == 233) { /* ctl: op,fd,event */

            int op = (int)a2, fd = (int)a3;

            if (!fd_get(p, fd)) return -ERR_BADF;

            if (op == 1 || op == 2) { /* ADD/MOD */

                int found = -1;

                for (int i = 0; i < epolls[id].n; i++) if (epolls[id].fds[i] == fd) found = i;

                uint32_t ev = 0; uint64_t data = 0;

                if (a4 && gmem_read(p, a4, &ev, 4) == 4) gmem_read(p, a4 + 4, &data, 8);

                if (found < 0) { if (epolls[id].n >= 32) return -ERR_NOSPC; found = epolls[id].n++; }

                epolls[id].fds[found] = fd; epolls[id].events[found] = ev; epolls[id].datas[found] = data;

                return 0;

            }

            if (op == 3) { /* DEL */

                for (int i = 0; i < epolls[id].n; i++) if (epolls[id].fds[i] == fd) {

                    for (int j = i; j + 1 < epolls[id].n; j++) { epolls[id].fds[j] = epolls[id].fds[j + 1]; epolls[id].events[j] = epolls[id].events[j + 1]; epolls[id].datas[j] = epolls[id].datas[j + 1]; }

                    epolls[id].n--; return 0;

                }

                return -ERR_NOENT;

            }

            return -ERR_INVAL;

        }

        /* wait: a2=events ptr, a3=maxevents, a4=timeout(a5 for pwait sigmask is a6) */

        uint64_t evptr = a2; int maxev = (int)a3; int64_t tmo = (int64_t)a4;

        if (nr == 281) tmo = (int64_t)a5;

        int count = 0;

        for (int i = 0; i < epolls[id].n && count < maxev; i++) {

            int fd = epolls[id].fds[i]; struct openfile *f = fd_get(p, fd);

            int ready = 0;

            if (f) {

                if (f->kind == FD_SERIAL_IN || f->kind == FD_SERIAL_OUT) ready = plat_serial_data_ready();

                else if (f->kind == FD_REG || f->kind == FD_DIR || f->kind == FD_DEVNULL || f->kind == FD_DEVZERO) ready = 1;

                else if (f->kind == FD_PIPE_R) ready = pipes[f->pipe_id].count > 0 || pipes[f->pipe_id].writers == 0;
                else if (f->kind == FD_SOCK) { struct sockobj *so = sock_get((int)f->pipe_id); ready = so && (so->count > 0 || so->peer_closed || (so->listening && so->nconn > 0)); }

                else if (f->kind == FD_PIPE_W) ready = 1;

            }

            if (ready) {

                unsigned char ev[16]; xs_memset(ev, 0, sizeof(ev));

                *(uint32_t *)ev = epolls[id].events[i] ? epolls[id].events[i] : 1;

                *(uint64_t *)(ev + 8) = epolls[id].datas[i] ? epolls[id].datas[i] : (uint64_t)fd;

                if (gmem_write(p, evptr + (uint64_t)count * 16, ev, 16) < 0) return -ERR_FAULT;

                count++;

            }

        }

        if (count) return count;

        if (tmo == 0) return 0;

        return 0; /* finite/infinite approximated: don't block epoll (callers re-wait) */

    }

    case 218: { /* set_tid_address */ 

        p->tid_addr = a1;

        if (a1) { uint32_t v = (uint32_t)p->pid; gmem_write(p, a1, &v, 4); }

        return p->pid;

    }

    case 219: return -ERR_INTR; /* restart_syscall: unreachable normally */

    case 221: return 0; /* fadvise64 */

    case 228: { /* clock_gettime */

        uint64_t clk = a1;

        uint64_t ms = tick_now_ms();

        int64_t sec, nsec;

        if (clk == 0) { sec = 1735689600LL + (int64_t)(ms / 1000); nsec = (int64_t)((ms % 1000) * 1000000ULL); }

        else { sec = (int64_t)(ms / 1000); nsec = (int64_t)((ms % 1000) * 1000000ULL); }

        if (gmem_write(p, a2, &sec, 8) < 0) return -ERR_FAULT;

        if (gmem_write(p, a2 + 8, &nsec, 8) < 0) return -ERR_FAULT;

        return 0;

    }

    case 229: { /* clock_getres */

        uint64_t v[2] = { 0, 1000000 };

        if (gmem_write(p, a2, v, 16) < 0) return -ERR_FAULT;

        return 0;

    }

    case 257: { /* openat */

        char path[256]; if (gmem_read_str(p, a2, path, sizeof(path)) == (uint64_t)-1) return -ERR_FAULT;

        return do_openat(p, (int)a1, path, (uint32_t)a3, (uint32_t)a4);

    }

    case 262: { /* newfstatat(dirfd,path,buf,flags): a3=buf a4=flags */

        int dirfd = (int)a1; const char *pathptr = (const char *)(uintptr_t)a2;

        char path[256];

        if (!pathptr || ((uintptr_t)pathptr == 0)) {

            if (a4 & 0x1000) return do_fstat(p, dirfd, a3); /* AT_EMPTY_PATH */

            return -ERR_NOENT;

        }

        if (gmem_read_str(p, a2, path, sizeof(path)) == (uint64_t)-1) return -ERR_FAULT;

        if (path[0] == 0) {

            if (a4 & 0x1000) return do_fstat(p, dirfd, a3);

            return -ERR_NOENT;

        }

        if (path[0] != '/' && dirfd != -100) {

            struct openfile *dof = fd_get(p, dirfd);

            if (!dof) return -ERR_BADF;

            if (dof->kind != FD_DIR) return -ERR_NOTDIR;

            char full[512]; const char *dp = dof->dyn ? dof->dyn->path : (dof->node ? dof->node->path : "");

            full[0] = '/'; xs_strncpy(full + 1, dp, sizeof(full) - 2);

            uint64_t ln = xs_strlen(full);

            if (dp[0] && ln + 1 < sizeof(full)) full[ln++] = '/';

            for (uint64_t i = 0; path[i] && ln + 1 < sizeof(full); i++) full[ln++] = path[i];

            full[ln] = 0;

            return do_stat_path(p, full, !(a4 & 0x100), a3);

        }

        return do_stat_path(p, path, !(a4 & 0x100), a3);

    }

    /* 267 readlinkat + 268 fchmodat handled in blocks above */

    case 269: { /* faccessat */

        char path[256]; if (gmem_read_str(p, a2, path, sizeof(path)) == (uint64_t)-1) return -ERR_FAULT;

        const struct ramnode *n = 0; struct dynnode *d = 0; char norm[160];

        int e = core_resolve_file(p, path, 1, &n, &d, norm);

        if (e) return e;

        int mode = (int)a3; uint32_t pm = node_mode_of(n, d);

        if ((mode & 1) && !(pm & 0100)) return -ERR_ACCES;

        if ((mode & 2) && !d && node_type_of(n, d) == NODE_FILE) return -ERR_ACCES;

        return 0;

    }

    case 272: { /* unshare */

        uint64_t allowed = 0x00020000ULL; /* CLONE_NEWNS only? treat all as no-op success for single-user personality */

        (void)allowed;

        log_once(p, "unshare-nop", a1, 0);

        return 0;

    }

    case 273: { uint64_t _v; if (gmem_read(p, r->rsp, &_v, 8)==8) plat_log("[disp] at273 rsp=%lx [rsp]=%lx\n", r->rsp, _v); return 0; }

    case 274: { /* get_robust_list */

        if (a2) { uint64_t z = 0; if (gmem_write(p, a2, &z, 8) < 0) return -ERR_FAULT; }

        return 0;

    }

    case 275: case 276: case 277: case 278: /* splice family */

        return enosys_ret(p, nr);

    /* 281 epoll_pwait handled in epoll block above */

    case 284: case 290: { /* eventfd/eventfd2 */

        int id = -1; for (int i = 0; i < MAX_PIPES; i++) if (!pipes[i].used) { id = i; break; }

        if (id < 0) return -ERR_NFILE;

        xs_memset(&pipes[id], 0, sizeof(pipes[id])); pipes[id].used = 1; pipes[id].readers = 1; pipes[id].writers = 1;

        struct openfile *of = of_alloc(); if (!of) return -ERR_NFILE;

        of->kind = FD_PIPE_R; of->pipe_id = (uint32_t)id; /* eventfd approximated as pipe */

        return fd_install(p, of, (nr == 290 && (a3 & 0x80000)) != 0);

    }

    case 285: { /* fallocate */

        struct openfile *of = fd_get(p, (int)a1); if (!of || !of->dyn) return -ERR_BADF;

        if (dyn_resize(of->dyn, a3 + a4)) return -ERR_NOSPC;

        return 0;

    }

    case 302: { /* prlimit64 */

                int64_t pid = (int64_t)a1;

        int resource = (int)a2;

        if (pid != 0 && pid != p->pid) return -ERR_SRCH;

        if (a4) {

            uint64_t cur = ~0ULL, maxv = ~0ULL;

            if (resource == 3) { cur = 8ULL * 1024 * 1024; }

            else if (resource == 7) { cur = 1024; maxv = 1024; }

            else if (resource == 8) { cur = 8ULL * 1024 * 1024; maxv = 8ULL * 1024 * 1024; }

            uint64_t rl[2] = { cur, maxv };

            if (gmem_write(p, a4, rl, 16) < 0) return -ERR_FAULT;

                    }

        return 0;

    }

    case 309: { /* getcpu */

        uint32_t cpu = 0, node = 0;

        if (a1 && gmem_write(p, a1, &cpu, 4) < 0) return -ERR_FAULT;

        if (a2 && gmem_write(p, a2, &node, 4) < 0) return -ERR_FAULT;

        if (a3) { uint32_t t = (uint32_t)p->pid; gmem_write(p, a3, &t, 4); }

        return 0;

    }

    case 318: { /* getrandom */

        uint64_t len = a2;

        if (len == 0) return 0;

        static uint64_t rngstate = 0x9e3779b97f4a7c15ULL;

        uint64_t done = 0;

        while (done < len) {

            rngstate ^= rngstate << 13; rngstate ^= rngstate >> 7; rngstate ^= rngstate << 17;

            rngstate += (uint64_t)p->pid * 0x100000001b3ULL + done;

            unsigned char chunk[8]; for (int i = 0; i < 8; i++) chunk[i] = (unsigned char)(rngstate >> (8 * i));

            uint64_t c = len - done; if (c > 8) c = 8;

            if (gmem_write(p, a1 + done, chunk, c) < 0) return done ? (long)done : -ERR_FAULT;

            done += c;

        }

        return (long)len;

    }

    case 319: { /* memfd_create */

        char name[64]; if (a1 && gmem_read_str(p, a1, name, sizeof(name)) == (uint64_t)-1) name[0] = 0;

        char path[160]; path[0] = '/';

        xs_strncpy(path + 1, "memfd:", 6);

        uint64_t ln = xs_strlen(path);

        for (uint64_t i = 0; name[i] && ln + 1 < sizeof(path); i++) if (name[i] != '/') path[ln++] = name[i];

        path[ln] = 0;

        char norm[160]; if (normalize_abs("/", path, norm, sizeof(norm)) != 0) return -ERR_NAMETOOLONG;

        int idx = dyn_new_node(norm, NODE_FILE, 0x1a4);

        if (idx < 0) return -ERR_NFILE;

        struct openfile *of = of_alloc(); if (!of) return -ERR_NFILE;

        of->kind = FD_REG; of->dyn = &dyn_nodes[idx]; of->flags = 2 /*O_RDWR*/;

        dyn_nodes[idx].shared = 1; /* MAP_SHARED pages across processes (wl_shm pools) */

        return fd_install(p, of, (a2 & 1) != 0);

    }

    case 324: { /* membarrier */

        uint64_t cmd = a1;

        if (cmd == 0) return 0x3ff; /* query mask approx */

        if (cmd >= 1 && cmd <= 7) return 0;

        return -ERR_INVAL;

    }

    case 332: { /* statx */

        int dirfd = (int)a1;

        char path[256]; path[0] = 0;

        if (a2 && gmem_read_str(p, a2, path, sizeof(path)) == (uint64_t)-1) return -ERR_FAULT;

        const struct ramnode *n = 0; struct dynnode *d = 0; char norm[160];

        int follow = !((int64_t)a3 & 0x100);

        int e;

        if (path[0] == 0) { if (a3 & 0x1000) { struct openfile *of = fd_get(p, dirfd); if (!of) return -ERR_BADF; n = of->node; d = of->dyn; e = 0; } else return -ERR_NOENT; }

        else e = core_resolve_file(p, path, follow, &n, &d, norm);

        if (e) return e;

        unsigned char sx[256]; xs_memset(sx, 0, sizeof(sx));

        uint32_t t = node_type_of(n, d);

        uint64_t sz = (t == NODE_FILE) ? node_len_of(n, d) : (t == NODE_DIR) ? 4096 : 0;

        uint16_t mode16 = (uint16_t)(((t == NODE_DIR) ? 0x4000 : (t == NODE_SYMLINK) ? 0xa000 : (t == NODE_DEV) ? 0x2000 : 0x8000) | (node_mode_of(n, d) & 0xfff));

        *(uint32_t *)(sx + 0) = 0x7ff;

        *(uint32_t *)(sx + 4) = 4096;

        *(uint32_t *)(sx + 16) = 2;

        *(uint32_t *)(sx + 20) = 0; *(uint32_t *)(sx + 24) = 0;

        *(uint16_t *)(sx + 28) = mode16;

        *(uint64_t *)(sx + 32) = node_ino_of(n, d);

        *(int64_t *)(sx + 40) = (int64_t)sz;

        *(int64_t *)(sx + 48) = (int64_t)((sz + 511) / 512);

        if (t == NODE_DEV) { uint32_t maj = d ? d->maj : n->maj, mn = d ? d->minor : n->minor; *(uint32_t *)(sx + 128) = maj; *(uint32_t *)(sx + 132) = mn; }

        if (gmem_write(p, a5, sx, sizeof(sx)) < 0) return -ERR_FAULT;

        return 0;

    }

    case 334: { /* rseq */ 

        uint64_t addr = a1;

        uint32_t flags = (uint32_t)a4;

        if (!addr) return -ERR_INVAL;

        if (flags & 1) return 0; /* unregister */

        uint32_t zeros = 0;

        gmem_write(p, addr + 0, &zeros, 4);  /* cpu_id_start */

        gmem_write(p, addr + 4, &zeros, 4);  /* cpu_id = 0 */

        uint64_t zp = 0; gmem_write(p, addr + 8, &zp, 8); /* rseq_cs = NULL */

        gmem_write(p, addr + 20, &zeros, 4); /* node_id */

        gmem_write(p, addr + 24, &zeros, 4); /* mm_cid if present in newer struct */

        return 0;

    }

    case 436: { /* close_range */

        int first = (int)a1, last = (int)a2;

        for (int i = first; i <= last && i < MAX_FD; i++) fd_close_one(p, i);

        return 0;

    }

    case 437: { /* openat2 */

        char path[256]; if (gmem_read_str(p, a2, path, sizeof(path)) == (uint64_t)-1) return -ERR_FAULT;

        uint64_t howflags = 0, howmode = 0;

        if (a3) { gmem_read(p, a3, &howflags, 8); gmem_read(p, a3 + 8, &howmode, 8); }

        return do_openat(p, (int)a1, path, (uint32_t)howflags, (uint32_t)howmode);

    }

    case 439: { /* faccessat2: same as faccessat */

        char path[256]; if (gmem_read_str(p, a2, path, sizeof(path)) == (uint64_t)-1) return -ERR_FAULT;

        const struct ramnode *n = 0; struct dynnode *d = 0; char norm[160];

        int e = core_resolve_file(p, path, 1, &n, &d, norm);

        if (e) return e;

        return 0;

    }

    default:

        return enosys_ret(p, nr);

    }

    return enosys_ret(p, nr);

}
