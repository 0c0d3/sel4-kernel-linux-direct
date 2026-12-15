/*
 * dynld_adapter.c -- F4 dynamic_loader (LD_SO mode) on the F2 seL4
 * personality: dynld_ops_t over ramfs + guest-window memory.
 *
 * Design notes (all verified against the pristine kernel / F2):
 *  - Pages are mapped with seL4 rights 15 (RWX) by page_map_guest(),
 *    so ops->protect() is a logged no-op: RELRO/text/data separation
 *    is not enforced, exactly as in the static F2 path (mprotect in
 *    syscall_core.c likewise accepts and does nothing). Functionally
 *    ld.so only needs the writes it performs to succeed.
 *  - reserve(want==0) bump-allocates in DYN_ARENA_*; a 128 MiB gap
 *    follows the first (main ET_DYN) allocation so the guest brk
 *    heap starting at the main object's end cannot collide with the
 *    interpreter/libc preload copies that follow it.
 *  - write_mem/read_mem go through gmem_* (window mapping); reserve()
 *    registers every page first via vm_map_page_at(), so the loader
 *    can copy segments/bss/stack immediately.
 *  - read_file resolves through core_resolve_file() (ramfs, symlink
 *    following, /proc/self/exe), i.e. the same namespace the guest
 *    sees via openat. Misses are quiet: the loader probes several
 *    search dirs and logs the definitive failure itself.
 *  - set_fs (only used by SELF_RELOC; LD_SO mode returns entry to
 *    ld.so which sets TLS itself via arch_prctl -> p->fs_base, applied
 *    on every resume by ctx_from_uregs) just stores fs_base.
 */
#include <stdint.h>
#include <stddef.h>
#include "syscall_core.h"
#include "dynld_adapter.h"
#include "dynamic_loader.h"

void *memset(void *d, int c, uint64_t n); /* provided by root_main.c */

struct dyn_ctx {
    struct proc *p;
    uint64_t cursor;
    int nalloc;
    uint64_t rng;
};

#define ARENA_GAP_MAIN  (128ULL * 1024 * 1024)
#define ARENA_GAP_OTHER (4ULL * 1024 * 1024)

static int ad_read_file(void *ctx_, const char *path,
                        const unsigned char **buf, size_t *len,
                        void **owner_out)
{
    struct dyn_ctx *c = (struct dyn_ctx *)ctx_;
    const struct ramnode *node = 0;
    struct dynnode *dyn = 0;
    char norm[160];
    int e = core_resolve_file(c->p, path, 1, &node, &dyn, norm);
    if (e) return -1;
    if (dyn) {
        if (dyn->type != NODE_FILE) return -1;
        *buf = dyn->data; *len = dyn->len; *owner_out = dyn;
        return 0;
    }
    if (!node || node->type != NODE_FILE || !node->data) return -1;
    *buf = node->data; *len = node->len; *owner_out = (void *)node;
    return 0;
}

static void ad_release_file(void *ctx_, void *owner)
{
    (void)ctx_; (void)owner; /* ramfs-owned buffers: nothing to free */
}

static int ad_reserve(void *ctx_, uint64_t want, uint64_t size, int prot,
                      uint64_t *out)
{
    struct dyn_ctx *c = (struct dyn_ctx *)ctx_;
    struct proc *p = c->p;
    uint64_t sz = (size + 4095) & PAGE_MASK;
    if (!sz) sz = 4096;
    uint64_t got;
    if (want) {
        got = want & PAGE_MASK;
    } else {
        got = c->cursor;
        if (got + sz > DYN_ARENA_HIGH || got + sz < got) {
            plat_log("[dynld-sel4] reserve arena exhausted want sz=%lx cursor=%lx\n",
                     (unsigned long)sz, (unsigned long)got);
            return -1;
        }
    }
    for (uint64_t va = got; va < got + sz; va += 4096) {
        int e = vm_map_page_at(p, va);
        if (e) {
            plat_log("[dynld-sel4] reserve map va=%lx err=%d pid=%d\n",
                     (unsigned long)va, e, p->pid);
            return -1;
        }
    }
    if (!want) {
        uint64_t gap = (c->nalloc == 0) ? ARENA_GAP_MAIN : ARENA_GAP_OTHER;
        c->cursor = got + sz + gap;
    } else if (got + sz > c->cursor && got + sz < DYN_ARENA_HIGH) {
        /* ET_EXEC main: keep arena cursor above it if it ever overlaps */
        c->cursor = got + sz;
    }
    c->nalloc++;
    plat_log("[dynld-sel4] reserve #%d got=%lx sz=%lx prot=%d want=%lx\n",
             c->nalloc, (unsigned long)got, (unsigned long)sz, prot,
             (unsigned long)want);
    *out = got;
    return 0;
}

static int ad_write_mem(void *ctx_, uint64_t dst, const void *src, size_t len)
{
    struct dyn_ctx *c = (struct dyn_ctx *)ctx_;
    if (!len) return 0;
    return gmem_write(c->p, dst, src, len) == (int)len ? 0 : -1;
}

static int ad_read_mem(void *ctx_, uint64_t src, void *dst, size_t len)
{
    struct dyn_ctx *c = (struct dyn_ctx *)ctx_;
    if (!len) return 0;
    return gmem_read(c->p, src, dst, len) == (int)len ? 0 : -1;
}

static int ad_protect(void *ctx_, uint64_t addr, uint64_t size, int prot)
{
    struct dyn_ctx *c = (struct dyn_ctx *)ctx_;
    (void)c;
    /* Pages are mapped RWX (rights 15) for the whole personality;
       accepting every mprotect is the F2 convention (see case 10). */
    plat_log("[dynld-sel4] protect(no-op,RWX) addr=%lx sz=%lx prot=%d\n",
             (unsigned long)addr, (unsigned long)size, prot);
    return 0;
}

static int ad_set_fs(void *ctx_, uint64_t fsbase)
{
    struct dyn_ctx *c = (struct dyn_ctx *)ctx_;
    c->p->fs_base = fsbase;
    plat_log("[dynld-sel4] set_fs=%lx pid=%d\n", (unsigned long)fsbase, c->p->pid);
    return 0;
}

static int ad_get_random(void *ctx_, unsigned char *buf, size_t len)
{
    struct dyn_ctx *c = (struct dyn_ctx *)ctx_;
    for (size_t i = 0; i < len; i++) {
        uint64_t x = c->rng;
        x ^= x << 13; x ^= x >> 7; x ^= x << 17;
        c->rng = x;
        buf[i] = (unsigned char)(x >> ((i & 7) * 8));
    }
    return 0;
}

static void ad_log(void *ctx_, const char *line)
{
    (void)ctx_;
    plat_log("%s\n", line);
}

/* Static storage: dynld_t is tens of KB; the dispatcher root stack
 * (128 KiB) must not hold it. Exec is served single-threaded. */
static dynld_t g_ld;
static dynld_ops_t g_ops;
static struct dyn_ctx g_ctx;
static dynld_result_t g_res;

int dynld_sel4_load(struct proc *p, const char *main_path,
                    char argv[][256], int argc,
                    char envp[][256], int envc,
                    uint64_t *entry_out, uint64_t *stack_top_out,
                    uint64_t *brk_base_out, uint64_t *stack_bottom_out)
{
    const char *argvp[33];
    const char *envp_ptrs[33];
    if (argc < 0) argc = 0;
    if (argc > 32) argc = 32;
    if (argc == 0) { /* F4 build_stack dereferences argv[0] (AT_EXECFN) */
        uint64_t i = 0;
        while (main_path[i] && i < 255) { argv[0][i] = main_path[i]; i++; }
        argv[0][i] = 0;
        argc = 1;
    }
    if (envc < 0) envc = 0;
    if (envc > 32) envc = 32;
    for (int i = 0; i < argc; i++) argvp[i] = argv[i];
    argvp[argc] = 0;
    for (int i = 0; i < envc; i++) envp_ptrs[i] = envp[i];
    envp_ptrs[envc] = 0;

    memset(&g_ctx, 0, sizeof(g_ctx));
    g_ctx.p = p;
    g_ctx.cursor = DYN_ARENA_LOW;
    g_ctx.nalloc = 0;
    g_ctx.rng = 0x9e3779b97f4a7c15ULL ^ ((uint64_t)(uint32_t)p->pid << 32) ^ 0x2545f4914f6cdd1dULL;

    memset(&g_ops, 0, sizeof(g_ops));
    g_ops.ctx = &g_ctx;
    g_ops.read_file = ad_read_file;
    g_ops.release_file = ad_release_file;
    g_ops.reserve = ad_reserve;
    g_ops.write_mem = ad_write_mem;
    g_ops.read_mem = ad_read_mem;
    g_ops.protect = ad_protect;
    g_ops.set_fs = ad_set_fs;
    g_ops.get_random = ad_get_random;
    g_ops.log = ad_log;
    g_ops.uid = p->uid; g_ops.gid = p->gid;
    g_ops.euid = p->euid; g_ops.egid = p->egid;
    g_ops.hwcap = 0;     /* baseline glibc ifuncs; no vDSO (no AT_SYSINFO_EHDR) */
    g_ops.secure = 0;

    dynld_opts_t opts;
    memset(&opts, 0, sizeof(opts));
    opts.main_path = main_path;
    opts.argv = argvp;
    opts.argc = argc;
    opts.envp = envp_ptrs;
    opts.mode = DYNL_MODE_LD_SO;
    opts.stack_size = DYN_STACK_SIZE;
    opts.nsearch = 0;    /* F4 defaults: /lib/x86_64-linux-gnu,... */

    memset(&g_ld, 0, sizeof(g_ld));
    memset(&g_res, 0, sizeof(g_res));
    plat_log("[dynld-sel4] load pid=%d main=%s argc=%d envc=%d\n",
             p->pid, main_path, argc, envc);
    int rc = dynld_load(&g_ld, &g_ops, &opts, &g_res);
    if (rc != DYNL_OK) {
        plat_log("[dynld-sel4] FAIL pid=%d main=%s rc=%d (%s) detail=%s errors=%d\n",
                 p->pid, main_path, rc, dynld_strerror(rc),
                 g_res.error_detail, g_res.errors);
        return rc == DYNL_ERR_FILE_NOT_FOUND ? -2 : -8;
    }
    dynld_obj_t *m = &g_ld.objs[g_ld.main_idx];
    uint64_t brk_base = (m->base + m->load_span + 4095) & PAGE_MASK;
    *entry_out = g_res.entry;
    *stack_top_out = g_res.stack_top;
    *brk_base_out = brk_base;
    *stack_bottom_out = g_res.stack_top - DYN_STACK_SIZE;
    plat_log("[dynld-sel4] RESULT pid=%d entry=%lx main_entry=%lx sp=%lx "
             "main_bias=%lx interp_bias=%lx brk=%lx objs=%d errors=%d\n",
             p->pid, (unsigned long)g_res.entry,
             (unsigned long)g_res.entry_main, (unsigned long)g_res.stack_top,
             (unsigned long)g_res.main_bias, (unsigned long)g_res.interp_bias,
             (unsigned long)brk_base, g_ld.nobjs, g_res.errors);
    return 0;
}
