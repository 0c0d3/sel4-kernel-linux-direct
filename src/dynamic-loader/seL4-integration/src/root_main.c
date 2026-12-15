/*
 * root_main.c -- freestanding seL4 root task that loads a Linux guest
 * (/init from B1 ramfs, ET_EXEC static x86_64) into a child process and
 * services its Linux syscalls forwarded by the seL4 kernel as
 * UnknownSyscall faults on a badged fault endpoint (personality
 * dispatcher). All page tables / frames for the guest are owned by
 * this root task; guest memory is accessed through a single-page
 * "window" mapping in the root vspace.
 *
 * seL4 ABI notes (verified against first-build kernel + its driver
 * ELF debug info, NOT the MicroKit SDK numbering):
 *   syscall numbers: Call -1, ReplyRecv -2, Send -3, NBSend -4,
 *     Recv -5, Reply -6, Yield -7, NBRecv -8, DebugPutChar -9
 *   invocation labels: UntypedRetype 1, TCBReadRegisters 2,
 *     TCBWriteRegisters 3, TCBConfigure 5, TCBSetSpace 10,
 *     TCBSuspend 11, TCBResume 12, CNodeRevoke 17, CNodeDelete 18,
 *     CNodeCopy 20, CNodeMint 21, X86 PDPTMap 33, PDMap 35,
 *     PTMap 37, PageMap 39, PageUnmap 40, ASIDPoolAssign 43,
 *     IOPortControlIssue 44, IOPortIn8 45, IOPortOut8 48.
 *   object types: Untyped 0, TCB 1, Endpoint 2, Notification 3,
 *     CNode 4, PDPT 5, PML4 6, HugePage 7, Page 8, LargePage 9,
 *     PageTable 10, PageDirectory 11.
 */
#include <stdint.h>
#include <stddef.h>
#include "syscall_core.h"
#include "dynld_adapter.h" /* F4 dynamic loader (LD_SO) over F2 primitives */

/* ---------- freestanding string/mem helpers (gcc may emit these) ---------- */
void *memcpy(void *d, const void *s, uint64_t n) { unsigned char *dd = d; const unsigned char *ss = s; for (uint64_t i = 0; i < n; i++) dd[i] = ss[i]; return d; }
void *memmove(void *d, const void *s, uint64_t n) { unsigned char *dd = d; const unsigned char *ss = s; if (dd < ss) { for (uint64_t i = 0; i < n; i++) dd[i] = ss[i]; } else { for (uint64_t i = n; i-- > 0;) dd[i] = ss[i]; } return d; }
void *memset(void *d, int c, uint64_t n) { unsigned char *dd = d; for (uint64_t i = 0; i < n; i++) dd[i] = (unsigned char)c; return d; }
int memcmp(const void *a, const void *b, uint64_t n) { const unsigned char *x = a, *y = b; for (uint64_t i = 0; i < n; i++) { if (x[i] != y[i]) return (int)x[i] - (int)y[i]; } return 0; }
uint64_t strlen(const char *s) { uint64_t n = 0; while (s[n]) n++; return n; }
int strcmp(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return (unsigned char)*a - (unsigned char)*b; }
int strncmp(const char *a, const char *b, uint64_t n) { for (uint64_t i = 0; i < n; i++) { if (a[i] != b[i]) return (unsigned char)a[i] - (unsigned char)b[i]; if (!a[i]) return 0; } return 0; }
char *strcpy(char *d, const char *s) { uint64_t i = 0; while ((d[i] = s[i])) i++; return d; }
char *strncpy(char *d, const char *s, uint64_t n) { uint64_t i = 0; for (; i < n && s[i]; i++) d[i] = s[i]; for (; i < n; i++) d[i] = 0; return d; }
char *strcat(char *d, const char *s) { uint64_t n = strlen(d); strcpy(d + n, s); return d; }

/* ---------- raw seL4 layer ---------- */
typedef uint64_t word;
struct ipcbuf {
    word tag;
    word msg[120];
    word userData;
    word caps_or_badges[4];
    word receiveCNode, receiveIndex, receiveDepth;
};
static struct ipcbuf *ipc;
static inline word mi_new(word label, word caps, word extra, word len)
{ return (label << 12) | (caps << 9) | (extra << 7) | len; }
static inline word mi_label(word tag) { return (tag >> 12) & 0xfffffffffffffULL; }
static inline word mi_len(word tag) { return tag & 0x7f; }

struct rawout { word rdi, rsi, mr[4]; };
static void raw_syscall(word no, word dest, word info, word m0, word m1, word m2, word m3, struct rawout *out)
{
    register word r10v asm("r10") = m0;
    register word r8v asm("r8") = m1;
    register word r9v asm("r9") = m2;
    register word r15v asm("r15") = m3;
    word d = dest, i = info;
    asm volatile(
        "mov %%rsp, %%rbx\n\t"
        "syscall\n\t"
        "mov %%rbx, %%rsp\n\t"
        : "+D"(d), "+S"(i), "+r"(r10v), "+r"(r8v), "+r"(r9v), "+r"(r15v)
        : "d"(no)
        : "memory", "rcx", "r11", "rbx");
    out->rdi = d; out->rsi = i; out->mr[0] = r10v; out->mr[1] = r8v; out->mr[2] = r9v; out->mr[3] = r15v;
}
/* invoke cap with label; caps[] in ipc caps slots (capsUnwrapped=ncaps) */
static int invoke(word cap, word label, const word *mrs, int nmr, const word *caps, int ncaps, word outmr[4])
{
    struct rawout o;
    for (int i = 0; i < 120; i++) ipc->msg[i] = 0;
    for (int i = 0; i < nmr && i < 120; i++) ipc->msg[i] = mrs[i];
    for (int i = 0; i < ncaps && i < 4; i++) ipc->caps_or_badges[i] = caps[i];
    /* invocation caps are transferred caps: extraCaps field, not capsUnwrapped
       (verified in driver wrappers: MessageInfo_new(label,0,ncaps,len)) */
    ipc->tag = mi_new(label, 0, (word)ncaps, (word)nmr);
    raw_syscall((word)-1, cap, ipc->tag,
                nmr > 0 ? mrs[0] : 0, nmr > 1 ? mrs[1] : 0, nmr > 2 ? mrs[2] : 0, nmr > 3 ? mrs[3] : 0, &o);
    if (outmr) { for (int i = 0; i < 4; i++) outmr[i] = o.mr[i]; }
    /* Reply msginfo is returned in rsi by the kernel (see x64_sys_send_recv
       in the driver ELF: rsi stored to out-tag). Error = tag label. */
    return (int)mi_label(o.rsi);
}
static word recv_ep(word ep, word *badge_out, word regmr[4])
{
    struct rawout o;
    ipc->tag = 0;
    raw_syscall((word)-5, ep, 0, 0, 0, 0, 0, &o);
    *badge_out = o.rdi;
    /* first 4 message registers return in r10/r8/r9/r15 (x64_sys_recv) */
    for (int i = 0; i < 4; i++) regmr[i] = o.mr[i];
    return o.rsi; /* reply msginfo word */
}
static void reply0(void)
{
    struct rawout o;
    ipc->tag = mi_new(0, 0, 0, 0);
    raw_syscall((word)-6, 0, ipc->tag, 0, 0, 0, 0, &o);
}
void plat_yield(void) { struct rawout o; raw_syscall((word)-7, 0, 0, 0, 0, 0, 0, &o); }
static void dbg_putchar(char c)
{
    struct rawout o;
    raw_syscall((word)-9, (word)(unsigned char)c, 0, 0, 0, 0, 0, &o);
}

/* ---------- bootinfo ---------- */
struct slot_region { word start, end; };
struct untyped_desc { word paddr; uint8_t sizeBits; uint8_t isDevice; uint8_t pad[6]; };
struct bootinfo {
    word extraLen, nodeID, numNodes, numIOPTLevels;
    struct ipcbuf *ipcBuffer;
    struct slot_region empty, sharedFrames, userImageFrames, userImagePaging, ioSpaceCaps, extraBIPages;
    word initThreadCNodeSizeBits;
    word initThreadDomain;
    struct slot_region untyped;
    struct untyped_desc untypedList[230];
};
extern word init_rsp_saved;
static struct bootinfo *bi;
static word root_bits;           /* init thread cnode size bits */
#define ROOT_CNODE_CAP 2
#define ROOT_VSPACE_CAP 3
#define ASID_POOL_CAP 6
#define IOPORT_CONTROL_CAP 7

/* ---------- slot allocator ---------- */
#define MAX_FREE_SLOTS 4096
static word slot_cursor;
static word slot_free_stack[MAX_FREE_SLOTS];
static int slot_free_n;
static word slot_alloc(void)
{
    if (slot_free_n > 0) return slot_free_stack[--slot_free_n];
    if (slot_cursor < bi->empty.end) return slot_cursor++;
    return 0;
}
static void slot_free(word s) { if (slot_free_n < MAX_FREE_SLOTS) slot_free_stack[slot_free_n++] = s; }
/* invoke CNode_Delete on root cnode: service=rootcnode, MRs=[index,depth] */
static int delete_cap(word slot)
{
    word mrs[2]; mrs[0] = slot; mrs[1] = 64; /* capDepth for root cspace paths */
    int e = invoke(ROOT_CNODE_CAP, 18, mrs, 2, 0, 0, 0);
    if (e == 0) slot_free(slot);
    return e;
}

void plat_log(const char *fmt, ...);
/* ---------- untyped allocator ---------- */
struct utstate { word cap; uint64_t offset; uint32_t size_bits; int is_device; };
static struct utstate uts[230];
static int nuts;
/* Retype semantics (kernel src/object/untyped.c):
 *   MR0=newType MR1=userObjSize MR2=nodeIndex MR3=nodeDepth
 *   MR4=nodeOffset(slot within dest CNode) MR5=nodeWindow(num objects)
 *   transfer cap[0] = destination CNode cap; nodeDepth==0 => dest is that
 *   cap itself. Untyped allocation offset is tracked by the kernel in the
 *   untyped cap (capFreeIndex, reset to 0 when it has no children); our
 *   uts[].offset mirrors it only to pick a big-enough untyped. */
static int alloc_object(word type, word size_bits, word *slot_out)
{
    uint64_t need = 1ULL << size_bits;
    for (int i = 0; i < nuts; i++) {
        if (uts[i].is_device) continue;
        uint64_t total = 1ULL << uts[i].size_bits;
        uint64_t off = (uts[i].offset + need - 1) & ~(need - 1);
        if (off + need > total) continue;
        word slot = slot_alloc();
        if (!slot) return -100;
        word mrs[6] = { type, size_bits, 0 /*nodeIndex unused(depth0)*/, 0 /*nodeDepth=0: dest=root cap*/, slot /*nodeOffset*/, 1 /*nodeWindow*/ };
        word rootc = ROOT_CNODE_CAP;
        int e = invoke(uts[i].cap, 1 /*Retype*/, mrs, 6, &rootc, 1, 0);
        if (e == 0) { uts[i].offset = off + need; *slot_out = slot; return 0; }
        if (e == 10 /*seL4_NotEnoughMemory*/ && uts[i].offset != 0) {
            /* kernel may have reset watermark (no children): resync and retry once */
            uts[i].offset = 0;
            e = invoke(uts[i].cap, 1, mrs, 6, &rootc, 1, 0);
            if (e == 0) { uts[i].offset = need; *slot_out = slot; return 0; }
        }
        slot_free(slot);
    }
    plat_log("[disp] alloc_object FAILED type=%lu sizebits=%lu slots_used_cursor=%lu free_n=%d\n", type, size_bits, slot_cursor, slot_free_n);
    return -101;
}

/* ---------- serial (COM1 via IOPort caps) ---------- */
static word ioport_cap;
static int ioport_ready;
static int io_in8(int port, int *val)
{
    word mrs[1] = { (word)port }; word out[4];
    int e = invoke(ioport_cap, 45 /*IOPortIn8*/, mrs, 1, 0, 0, out);
    if (e) return e;
    *val = (int)(out[0] & 0xff); /* reply MR0 in r10 (CallWithMRs evidence) */
    return 0;
}
static int io_out8(int port, int val)
{
    word mrs[2] = { (word)port, (word)val };
    return invoke(ioport_cap, 48 /*IOPortOut8*/, mrs, 2, 0, 0, 0);
}
static void serial_putc_raw(char c)
{
    if (!ioport_ready) { dbg_putchar(c); return; }
    int st;
    for (long i = 0; i < 1000000; i++) { if (io_in8(0x3f8 + 5, &st) == 0 && (st & 0x20)) break; }
    io_out8(0x3f8, (unsigned char)c);
}
void plat_serial_write(const unsigned char *buf, uint64_t len)
{
    for (uint64_t i = 0; i < len; i++) {
        if (buf[i] == '\n') serial_putc_raw('\r');
        serial_putc_raw((char)buf[i]);
    }
}
int plat_serial_data_ready(void)
{
    if (!ioport_ready) return 0;
    int st; if (io_in8(0x3f8 + 5, &st)) return 0; return (st & 1) != 0;
}
int plat_serial_read_byte_noblock(void)
{
    if (!ioport_ready || !plat_serial_data_ready()) return -1;
    int v; if (io_in8(0x3f8, &v)) return -1; return v & 0xff;
}
int plat_serial_read_byte_blocking(void)
{
    uint64_t spins = 0;
    for (;;) {
        int b = plat_serial_read_byte_noblock();
        if (b >= 0) return b;
        if ((++spins & 0x3fff) == 0) plat_yield();
    }
}

/* ---------- logger ---------- */
static void log_puts(const char *s) { while (*s) serial_putc_raw(*s++); }
static void log_u64(uint64_t v, int base, int width)
{
    char buf[32]; int n = 0;
    if (v == 0) buf[n++] = '0';
    while (v) { int d = v % (uint64_t)base; v /= (uint64_t)base; buf[n++] = (char)(d < 10 ? '0' + d : 'a' + d - 10); }
    for (int i = n; i < width; i++) serial_putc_raw('0');
    while (n--) serial_putc_raw(buf[n]);
}
void plat_log(const char *fmt, ...)
{
    __builtin_va_list args; __builtin_va_start(args, fmt);
    uint64_t a;
    const char *p = fmt;
    while (*p) {
        if (*p != '%') { serial_putc_raw(*p++); continue; }
        p++;
        int width = 0, is_long = 0;
        if (*p == '0') { p++; while (*p >= '0' && *p <= '9') width = width * 10 + (*p++ - '0'); }
        else while (*p >= '0' && *p <= '9') width = width * 10 + (*p++ - '0');
        if (*p == 'l') { is_long = 1; p++; if (*p == 'l') p++; }
        (void)is_long;
        char spec = *p ? *p++ : 0;
        if (spec == 's') { a = __builtin_va_arg(args, uint64_t); log_puts((const char *)(uintptr_t)a); }
        else if (spec == 'd' || spec == 'i') { int64_t v = (int64_t)__builtin_va_arg(args, uint64_t); if (v < 0) { serial_putc_raw('-'); log_u64((uint64_t)(-v), 10, width); } else log_u64((uint64_t)v, 10, width); }
        else if (spec == 'u') { log_u64(__builtin_va_arg(args, uint64_t), 10, width); }
        else if (spec == 'x') { log_u64(__builtin_va_arg(args, uint64_t), 16, width); }
        else if (spec == 'c') { serial_putc_raw((char)__builtin_va_arg(args, uint64_t)); }
        else if (spec == '%') serial_putc_raw('%');
        else { serial_putc_raw('%'); if (spec) serial_putc_raw(spec); }
    }
    __builtin_va_end(args);
}
#define LOG(...) plat_log(__VA_ARGS__)

/* ---------- address spaces ---------- */
uint64_t plat_tick_ms = 0; /* monotonic ms counter, advanced by core time syscalls */

static struct proc procs[MAX_PROC];
static struct proc root_vspace_holder; /* pseudo-proc for root vspace tables */

static int ensure_tables(struct proc *p, uint64_t va)
{
    /* All Map invocations take the PML4 cap as transfer cap (kernel
       decodeX64*Invocation: vspaceCap = excaprefs[0], walks from PML4). */
    uint64_t pml4_idx = (va >> 39) & 511;
    uint64_t pdpt_idx = (va >> 30) & 511;
    uint64_t pd_idx = (va >> 21) & 511;
    uint64_t key_pdpt = 0x300000000ULL | pml4_idx;
    uint64_t key_pd = 0x200000000ULL | (pml4_idx << 9) | pdpt_idx;
    uint64_t key_pt = 0x100000000ULL | (pml4_idx << 18) | (pdpt_idx << 9) | pd_idx;
    uint32_t pdpt_cap = 0, pd_cap = 0, pt_cap = 0;
    for (int i = 0; i < p->nptcache; i++) {
        struct ptcache *e = &p->ptcache[i];
        if (!e->used) continue;
        if (e->key == key_pdpt) pdpt_cap = e->cap;
        else if (e->key == key_pd) pd_cap = e->cap;
        else if (e->key == key_pt) pt_cap = e->cap;
    }
    word out[4];
    if (!pdpt_cap) {
        word slot; int e = alloc_object(5 /*PDPT*/, 12, &slot); if (e) return e;
        word caps[1] = { p->pml4_cap }; word mrs[2] = { pml4_idx << 39, 0 };
        e = invoke(slot, 33 /*PDPT_Map*/, mrs, 2, caps, 1, out); if (e) { plat_log("[disp] PDPT_Map err=%d pdpt=%lu pml4=%lu va=%lx\n", e, slot, p->pml4_cap, va); return -200 - e; }
        if (p->nptcache >= MAX_PTCACHE) return -300;
        p->ptcache[p->nptcache].key = key_pdpt; p->ptcache[p->nptcache].cap = slot; p->ptcache[p->nptcache].used = 1; p->nptcache++;
        pdpt_cap = slot;
    }
    if (!pd_cap) {
        uint64_t vaddr = (pml4_idx << 39) | (pdpt_idx << 30);
        word slot; int e = alloc_object(11 /*PD*/, 12, &slot); if (e) return e;
        word caps[1] = { p->pml4_cap }; word mrs[2] = { vaddr, 0 };
        e = invoke(slot, 35 /*PD_Map*/, mrs, 2, caps, 1, out); if (e) { plat_log("[disp] PD_Map err=%d pd=%lu pdpt=%lu vaddr=%lx va=%lx\n", e, slot, pdpt_cap, vaddr, va); return -400 - e; }
        if (p->nptcache >= MAX_PTCACHE) return -300;
        p->ptcache[p->nptcache].key = key_pd; p->ptcache[p->nptcache].cap = slot; p->ptcache[p->nptcache].used = 1; p->nptcache++;
        pd_cap = slot;
    }
    if (!pt_cap) {
        uint64_t vaddr = (pml4_idx << 39) | (pdpt_idx << 30) | (pd_idx << 21);
        word slot; int e = alloc_object(10 /*PT*/, 12, &slot); if (e) return e;
        word caps[1] = { p->pml4_cap }; word mrs[2] = { vaddr, 0 };
        e = invoke(slot, 37 /*PT_Map*/, mrs, 2, caps, 1, out); if (e) { plat_log("[disp] PT_Map err=%d pt=%lu pd=%lu vaddr=%lx va=%lx\n", e, slot, pd_cap, vaddr, va); return -500 - e; }
        if (p->nptcache >= MAX_PTCACHE) return -300;
        p->ptcache[p->nptcache].key = key_pt; p->ptcache[p->nptcache].cap = slot; p->ptcache[p->nptcache].used = 1; p->nptcache++;
        pt_cap = slot;
    }
    return 0;
}
static struct pageent *find_page(struct proc *p, uint64_t va_page)
{
    for (int i = 0; i < p->npages; i++) if (p->pages[i].va == va_page) return &p->pages[i];
    return 0;
}
static int add_page(struct proc *p, uint64_t va_page, uint32_t frame_cap, uint32_t kind)
{
    struct pageent *e = find_page(p, va_page);
    if (e) { e->frame_cap = frame_cap; e->kind = kind; return 0; }
    if (p->npages >= MAX_PAGES) return -1;
    e = &p->pages[p->npages++];
    e->va = va_page; e->frame_cap = frame_cap; e->kind = kind; e->mapped = 0;
    return 0;
}
static int page_map_guest(struct proc *p, uint64_t va_page, uint32_t frame_cap)
{
    int e = ensure_tables(p, va_page); if (e) return e;
    word caps[1] = { p->pml4_cap };
    word mrs[3] = { va_page, 15 /*AllRights*/, 0 };
    word out[4];
    e = invoke(frame_cap, 39 /*Page_Map*/, mrs, 3, caps, 1, out);
    if (e) return -600 - e;
    struct pageent *pe = find_page(p, va_page); if (pe) pe->mapped = 1;
    return 0;
}
static uint32_t window_mapped_frame;
static int window_map(uint32_t frame_cap)
{
    int e = ensure_tables(&root_vspace_holder, WINDOW_VA); if (e) { plat_log("[disp] window ensure_tables err=%d frame=%u\n", e, frame_cap); return e; }
    word caps[1] = { ROOT_VSPACE_CAP };
    word mrs[3] = { WINDOW_VA, 15, 0 }; word out[4];
    e = invoke(frame_cap, 39, mrs, 3, caps, 1, out);
    if (e) plat_log("[disp] window Page_Map err=%d frame=%u tracked_mapped=%u\n", e, frame_cap, window_mapped_frame);
    else window_mapped_frame = frame_cap;
    return e ? -700 - e : 0;
}
static void window_unmap(uint32_t frame_cap)
{
    word out[4]; int e = invoke(frame_cap, 40 /*Page_Unmap*/, 0, 0, 0, 0, out);
    if (e) plat_log("[disp] window Page_Unmap err=%d frame=%u tracked_mapped=%u\n", e, frame_cap, window_mapped_frame);
    else if (window_mapped_frame == frame_cap) window_mapped_frame = 0;
}
/* A frame cap can be mapped only once at a time in seL4 (mapped ASID is
 * recorded in the cap). To access a guest-mapped frame through the root
 * window we must first unmap it from the guest (the guest thread is
 * fault-blocked while we serve it, so this is safe), then remap it into
 * the guest afterwards. */
static uint32_t win_scratch_cap;
static int win_begin(struct proc *p, uint64_t va_page, uint32_t frame_cap, int *was_mapped)
{
    *was_mapped = 0;
    /* Preferred: mint a derived cap for the window mapping so the guest
       mapping is left untouched. If the kernel rejects mapping the derived
       cap while the original is mapped in the guest, fall back to the
       unmap/remap path below. */
    {
        word sslot = slot_alloc();
        if (sslot) {
            word caps[1] = { ROOT_CNODE_CAP }; word out[4];
            word mm[6] = { sslot, 64, frame_cap, 64, 15, 0 };
            int me = invoke(ROOT_CNODE_CAP, 21 /*CNodeMint*/, mm, 6, caps, 1, out);
            if (me == 0) {
                int e2 = ensure_tables(&root_vspace_holder, WINDOW_VA);
                if (!e2) {
                    word pcaps[1] = { ROOT_VSPACE_CAP };
                    word pm[3] = { WINDOW_VA, 15, 0 };
                    int pe = invoke(sslot, 39 /*Page_Map*/, pm, 3, pcaps, 1, out);
                    if (pe == 0) { win_scratch_cap = sslot; *was_mapped = 2; return 0; }
                    if (!win_scratch_cap) plat_log("[disp] win derived Page_Map err=%d frame=%u (fallback unmap/remap)\n", pe, frame_cap);
                }
            }
            delete_cap(sslot);
        }
    }
    if (p) {
        struct pageent *e = find_page(p, va_page);
        if (e && e->mapped) {
            word out[4]; int ue = invoke(frame_cap, 40 /*Page_Unmap*/, 0, 0, 0, 0, out);
            if (ue) { plat_log("[disp] win_begin guest unmap err=%d va=%lx frame=%u\n", ue, va_page, frame_cap); return -710 - ue; }
            e->mapped = 0; *was_mapped = 1;
        }
    }
    int er = window_map(frame_cap);
    if (er && *was_mapped) page_map_guest(p, va_page, frame_cap); /* restore on failure */
    return er;
}
static void win_end(struct proc *p, uint64_t va_page, uint32_t frame_cap, int was_mapped)
{
    if (was_mapped == 2) {
        word out[4]; invoke(win_scratch_cap, 40 /*Page_Unmap*/, 0, 0, 0, 0, out);
        delete_cap(win_scratch_cap);
        win_scratch_cap = 0;
        return;
    }
    window_unmap(frame_cap);
    if (was_mapped) {
        int e = page_map_guest(p, va_page, frame_cap);
        if (e) plat_log("[disp] win_end guest remap err=%d va=%lx frame=%u\n", e, va_page, frame_cap);
    }
}
int vm_page_exists(struct proc *p, uint64_t va_page) { return find_page(p, va_page & PAGE_MASK) != 0; }
int vm_map_zero_page(struct proc *p, uint64_t va_page) { return vm_map_page_at(p, va_page); }
int vm_map_page_at(struct proc *p, uint64_t va_page)
{
    va_page &= PAGE_MASK;
    struct pageent *e = find_page(p, va_page);
    if (e) {
        if (!e->mapped) return page_map_guest(p, va_page, e->frame_cap);
        return 0;
    }
    word slot; int er = alloc_object(8 /*Page*/, 12, &slot); if (er) return er;
    /* zero it via window */
    int _was; er = win_begin(p, va_page, slot, &_was); if (er) { delete_cap(slot); return er; }
    memset((void *)(uintptr_t)WINDOW_VA, 0, 4096);
    win_end(p, va_page, slot, _was);
    if (add_page(p, va_page, slot, PG_ZERO)) { delete_cap(slot); return -800; }
    return page_map_guest(p, va_page, slot);
}
int vm_unmap_page(struct proc *p, uint64_t va_page)
{
    va_page &= PAGE_MASK;
    struct pageent *e = find_page(p, va_page);
    if (!e) return 0;
    uint32_t frame_cap = e->frame_cap;
    if (e->mapped) { word out[4]; invoke(frame_cap, 40, 0, 0, 0, 0, out); }
    /* remove from registry (swap last) */
    int idx = (int)(e - p->pages);
    p->pages[idx] = p->pages[p->npages - 1]; p->npages--;
    delete_cap(frame_cap);
    return 0;
}
static void vm_unmap_all_except_ipc(struct proc *p)
{
    for (int i = p->npages - 1; i >= 0; i--) {
        if (p->pages[i].kind == PG_IPC) continue;
        vm_unmap_page(p, p->pages[i].va);
    }
}
int gmem_read(struct proc *p, uint64_t addr, void *buf, uint64_t len)
{
    unsigned char *dst = buf; uint64_t done = 0;
    while (done < len) {
        uint64_t va = addr + done;
        struct pageent *e = find_page(p, va & PAGE_MASK);
        if (!e) return done ? (int)done : -1;
        uint64_t off = va & 4095; uint64_t chunk = 4096 - off; if (chunk > len - done) chunk = len - done;
        int _was; int er = win_begin(p, va & PAGE_MASK, e->frame_cap, &_was); if (er) return er;
        memcpy(dst + done, (void *)(uintptr_t)(WINDOW_VA + off), chunk);
        win_end(p, va & PAGE_MASK, e->frame_cap, _was);
        done += chunk;
    }
    return (int)done;
}
int gmem_write(struct proc *p, uint64_t addr, const void *buf, uint64_t len)
{
    const unsigned char *src = buf; uint64_t done = 0;
    while (done < len) {
        uint64_t va = addr + done;
        struct pageent *e = find_page(p, va & PAGE_MASK);
        if (!e) return done ? (int)done : -1;
        uint64_t off = va & 4095; uint64_t chunk = 4096 - off; if (chunk > len - done) chunk = len - done;
        int _was; int er = win_begin(p, va & PAGE_MASK, e->frame_cap, &_was); if (er) return er;
        memcpy((void *)(uintptr_t)(WINDOW_VA + off), src + done, chunk);
        win_end(p, va & PAGE_MASK, e->frame_cap, _was);
        done += chunk;
    }
    return (int)done;
}
uint64_t gmem_read_str(struct proc *p, uint64_t addr, char *buf, uint64_t maxlen)
{
    uint64_t i = 0;
    while (i + 1 < maxlen) {
        char c;
        if (gmem_read(p, addr + i, &c, 1) != 1) return (uint64_t)-1;
        buf[i++] = c; if (!c) return i - 1;
    }
    buf[i] = 0;
    return i;
}

/* ---------- process objects ---------- */
#define CHILD_CNODE_BITS 5
static word fault_ep_cap_obj;
static int next_pid = 1;
static struct proc *find_proc_by_pid(int pid)
{
    for (int i = 0; i < MAX_PROC; i++) if (procs[i].used && procs[i].pid == pid) return &procs[i];
    return 0;
}
static struct proc *alloc_proc_slot(int *pid_out)
{
    for (int i = 0; i < MAX_PROC; i++) {
        if (!procs[i].used) {
            memset(&procs[i], 0, sizeof(procs[i]));
            procs[i].used = 1; procs[i].state = PR_RUNNABLE;
            procs[i].pid = next_pid++;
            *pid_out = procs[i].pid;
            return &procs[i];
        }
    }
    return 0;
}
static int tcb_read_regs(uint32_t tcb_cap, uint64_t ctx[20], int count)
{
    word mrs[2] = { 0, (word)count }; word out[4];
    int e = invoke(tcb_cap, 2 /*TCBReadRegisters*/, mrs, 2, 0, 0, out);
    for (int i = 0; i < count; i++) ctx[i] = (i < 4) ? out[i] : ipc->msg[i];
    return e;
}
static int tcb_write_regs(uint32_t tcb_cap, int resume, uint64_t ctx[20], int count)
{
    word mrs[24]; int n = 0;
    mrs[n++] = (word)(resume & 1) | (0 << 8);
    mrs[n++] = (word)count;
    for (int i = 0; i < count; i++) mrs[n++] = ctx[i];
    word out[4];
    return invoke(tcb_cap, 3 /*TCBWriteRegisters*/, mrs, n, 0, 0, out);
}
static int eng_create_objects(struct proc *p)
{
    word slot; int e;
    /* child cnode */
    e = alloc_object(4 /*CNode*/, CHILD_CNODE_BITS + 5, &slot); if (e) { LOG("[disp] alloc cnode err %d\n", e); return e; }
    p->cnode_cap = slot;
    /* pml4 */
    e = alloc_object(6 /*PML4*/, 12, &slot); if (e) { LOG("[disp] alloc pml4 err %d\n", e); return e; }
    p->pml4_cap = slot;
    { word caps[1] = { p->pml4_cap }; word out[4];
      e = invoke(ASID_POOL_CAP, 43 /*ASIDPoolAssign*/, 0, 0, caps, 1, out);
      if (e) LOG("[disp] ASID assign pid=%d err=%d (continuing)\n", p->pid, e); }
    /* ipc frame mapped at IPC_VA */
    e = alloc_object(8 /*Page*/, 12, &slot); if (e) { LOG("[disp] alloc ipc frame err %d\n", e); return e; }
    p->ipc_frame_cap = slot;
    if (add_page(p, IPC_VA, slot, PG_IPC)) return -900;
    if ((e = page_map_guest(p, IPC_VA, slot))) { LOG("[disp] ipc map err %d\n", e); return e; }
    /* Badged fault endpoint cap placed in the CHILD cspace at slot 1:
       the kernel stores the fault_ep cptr verbatim and resolves it in the
       faulting thread's CSpace when delivering a fault (verified by the
       cap-fault at the root slot when we passed the root slot instead). */
    {
        word caps[1] = { ROOT_CNODE_CAP }; word out[4];
        struct { word idx, depth; } variants[8] = {
            { 1ULL << 54, 10 }, { 1, 10 },
            { 1, 64 }, { 1, CHILD_CNODE_BITS },
            { 1ULL << (64 - CHILD_CNODE_BITS), CHILD_CNODE_BITS },
            { 1, 32 },
            { 0, CHILD_CNODE_BITS }, { 0, 64 },
        };
        e = 6;
        for (int vi = 0; vi < 8 && e; vi++) {
            word mrs[6] = { variants[vi].idx, variants[vi].depth, fault_ep_cap_obj, 64, 15, (word)p->pid };
            e = invoke(p->cnode_cap, 21 /*CNodeMint*/, mrs, 6, caps, 1, out);
            LOG("[disp] mint ep childtry v=%d idx=%lx d=%lu err=%d\n", vi, variants[vi].idx, variants[vi].depth, e);
        }
        if (e) { LOG("[disp] mint fault ep into child err=%d pid=%d\n", e, p->pid); return e; }
        p->fault_ep_cap = 1; /* slot in child cspace */
    }
    /* TCB */
    e = alloc_object(1 /*TCB*/, 11, &slot); if (e) { LOG("[disp] alloc tcb err %d\n", e); return e; }
    p->tcb_cap = slot;
    {
        word caps[3] = { p->cnode_cap, p->pml4_cap, p->ipc_frame_cap };
        word mrs[4] = { p->fault_ep_cap, 10 /*child cnode radix (mint depth that works)*/, 0, IPC_VA };
        word out[4];
        e = invoke(p->tcb_cap, 5 /*TCBConfigure*/, mrs, 4, caps, 3, out);
        if (e) { LOG("[disp] TCB_Configure pid=%d err=%d caps=[%u %u %u] mrs=[%u %u 0 %x]\n",
                     p->pid, e, p->cnode_cap, p->pml4_cap, p->ipc_frame_cap,
                     p->fault_ep_cap, (unsigned)CHILD_CNODE_BITS, (unsigned)IPC_VA); return e; }
        /* Guest priority below root: prevents guest preempting the
           dispatcher between WriteRegisters and Reply (reply-cap race). */
        word pcaps[1] = { p->tcb_cap }; word pm[1] = { 0 };
        int pe = invoke(1 /*own TCB*/, 6 /*TCBSetPriority*/, pm, 1, pcaps, 1, out);
        if (pe) LOG("[disp] SetPriority pid=%d err=%d\n", p->pid, pe);
    }
    return 0;
}
static void proc_teardown_objects(struct proc *p)
{
    /* suspend then delete caps; pages first */
    { word out[4]; invoke(p->tcb_cap, 11 /*TCBSuspend*/, 0, 0, 0, 0, out); }
    for (int i = p->npages - 1; i >= 0; i--) vm_unmap_page(p, p->pages[i].va);
    for (int i = 0; i < p->nptcache; i++) if (p->ptcache[i].used) delete_cap(p->ptcache[i].cap);
    /* fault_ep_cap is a slot in the child's own cnode (revoked with it) */
    if (p->tcb_cap) delete_cap(p->tcb_cap);
    if (p->cnode_cap) delete_cap(p->cnode_cap);
    if (p->pml4_cap) delete_cap(p->pml4_cap);
    p->used = 0;
}
void plat_mark_exit(struct proc *p, int status) { p->exit_status = status; }
struct proc *plat_proc_by_pid(int pid)
{
    for (int i = 0; i < MAX_PROC; i++) if (procs[i].used && procs[i].pid == pid && procs[i].state != PR_ZOMBIE) return &procs[i];
    return 0;
}
void plat_kill_proc(struct proc *p, int sig, int *status_out)
{
    /* Suspend target thread (it may be fault-blocked; suspend is safe) and
       mark zombie with signalled wait status. */
    if (p->tcb_cap) { word out[4]; invoke(p->tcb_cap, 11 /*TCBSuspend*/, 0, 0, 0, 0, out); }
    p->state = PR_ZOMBIE;
    p->exit_status = sig & 0x7f;
    if (status_out) *status_out = p->exit_status;
}
int plat_collect_zombie(int ppid, int target, int *zpid, int *status, int *has_child)
{
    *has_child = 0;
    for (int i = 0; i < MAX_PROC; i++) {
        struct proc *q = &procs[i];
        if (!q->used || q->ppid != ppid) continue;
        *has_child = 1;
        if (q->state == PR_ZOMBIE && (target == -1 || target == 0 || target == q->pid)) {
            *zpid = q->pid; *status = q->exit_status;
            core_on_proc_exit(q);
            /* teardown frees the slot */
            { struct proc copy = *q; (void)copy; }
            proc_teardown_objects(q);
            return 1;
        }
    }
    return 0;
}
static void ctx_from_uregs(struct uregs *r, uint64_t fs, uint64_t gs, uint64_t ctx[20])
{
    for (int i = 0; i < 20; i++) ctx[i] = 0;
    ctx[0] = r->rip; ctx[1] = r->rsp; ctx[2] = r->rflags; ctx[3] = r->rax;
    ctx[4] = r->rbx; ctx[5] = r->rcx; ctx[6] = r->rdx; ctx[7] = r->rsi; ctx[8] = r->rdi;
    ctx[9] = r->rbp; ctx[10] = r->r8; ctx[11] = r->r9; ctx[12] = r->r10; ctx[13] = r->r11;
    ctx[14] = r->r12; ctx[15] = r->r13; ctx[16] = r->r14; ctx[17] = r->r15;
    ctx[18] = fs; ctx[19] = gs;
}

/* The kernel's UnknownSyscall SP field is unreliable by a variable
 * amount (delivery-mode dependent: direct vs queued transfer copy the
 * saved rsp differently). For leaf syscall wrappers the true rsp is
 * the stack slot holding the return address of the call to the
 * wrapper. Scan a window around fault rsp for a slot whose value V
 * satisfies: byte[V-5]==0xe8 (call rel32), call target T<=rip<T+0x60.
 * Returns (true_rsp - fault_rsp), 0 if [rsp] already looks right or
 * no candidate found. */
/* If v is a return address for a call (direct rel32 or via PLT stub)
 * whose final target is a leaf wrapper containing rip, return wrapper
 * start; else 0. */
static uint64_t wrapper_for_retaddr(struct proc *p, struct uregs *r, uint64_t v)
{
    if (v < 0x400000ULL + 5 || v >= p->brk_base) return 0;
    unsigned char cb[5];
    if (gmem_read(p, v - 5, cb, 5) != 5 || cb[0] != 0xe8) return 0;
    int32_t rel; memcpy(&rel, cb + 1, 4);
    uint64_t t = v + (uint64_t)(int64_t)rel;
    if (t <= r->rip && r->rip - t < 0x400) return t;
    /* PLT stub? ff 25 rel32 -> GOT entry -> wrapper */
    unsigned char pb[6];
    if (t + 6 <= p->brk_base && gmem_read(p, t, pb, 6) == 6 && pb[0] == 0xff && pb[1] == 0x25) {
        int32_t prel; memcpy(&prel, pb + 2, 4);
        uint64_t got = t + 6 + (uint64_t)(int64_t)prel;
        uint64_t w = 0;
        if (gmem_read(p, got, &w, 8) == 8 && w <= r->rip && r->rip - w < 0x400) return w;
    }
    return 0;
}
static int rsp_scan_delta(struct proc *p, struct uregs *r)
{
    /* Read text window before rip to find current function start Fs:
       last endbr64 at/before rip, or first insn after a ret+padding
       boundary (for stubs without endbr). */
    unsigned char txt[0x420];
    uint64_t tw = r->rip >= 0x400 ? r->rip - 0x400 : r->rip & ~0xfffULL;
    int twlen = (int)(r->rip + 16 - tw);
    if (twlen <= 0 || twlen > (int)sizeof(txt)) return 0;
    if (gmem_read(p, tw, txt, (uint64_t)twlen) != twlen) return 0;
    int rip_off = (int)(r->rip - tw);
    int fs_off = -1;
    /* scan forward tracking last boundary: endbr64, or byte after ret+padding */
    for (int i = 0; i + 3 < rip_off; i++) {
        if (txt[i] == 0xf3 && txt[i+1] == 0x0f && txt[i+2] == 0x1e && txt[i+3] == 0xfa) fs_off = i;
    }
    /* ret+padding boundary inside window after fs_off overrides if later */
    for (int i = (fs_off < 0 ? 0 : fs_off); i + 2 < rip_off; i++) {
        if (txt[i] == 0xc3) {
            int j = i + 1;
            while (j < rip_off && (txt[j] == 0x90 || (j + 5 < twlen && txt[j] == 0x66 && txt[j+1] == 0x2e && txt[j+2] == 0x0f && txt[j+3] == 0x1f))) {
                /* skip nop / nopw padding */
                if (txt[j] == 0x90) j++;
                else j += 6;
            }
            if (j > i + 1 && j < rip_off) fs_off = j;
        }
    }
    if (fs_off < 0) return 0;
    uint64_t fs = tw + (uint64_t)fs_off;
    if (r->rax == 302 || r->rax == 318) plat_log("[disp] rsp_scan nr=%lu fs=%lx rip=%lx rsp=%lx rbp=%lx\n", r->rax, fs, r->rip, r->rsp, r->rbp);
    /* framed? parse prologue from fs: look for push rbp; mov rsp,rbp */
    int framed = 0; int frame_after_rbp = 0; int rbp_set = 0;
    for (int i = fs_off; i < rip_off; ) {
        unsigned char b = txt[i];
        if (!rbp_set) {
            if (b == 0x55 && i + 2 < rip_off && txt[i+1] == 0x48 && txt[i+2] == 0x89) { framed = 1; rbp_set = 1; i += 3; continue; }
            i++;
            continue;
        }
        if (b == 0x48 && i + 3 < rip_off && txt[i+1] == 0x83 && txt[i+2] == 0xec) { frame_after_rbp += (int)(int8_t)txt[i+3]; i += 4; continue; }
        if (b == 0x48 && i + 6 < rip_off && txt[i+1] == 0x81 && txt[i+2] == 0xec) { int32_t v; memcpy(&v, txt + i + 3, 4); frame_after_rbp += (int)v; i += 7; continue; }
        if (b >= 0x50 && b <= 0x57) { frame_after_rbp += 8; i++; continue; }
        if (b == 0x41 && i + 1 < rip_off && txt[i+1] >= 0x50 && txt[i+1] <= 0x57) { frame_after_rbp += 8; i += 2; continue; }
        break;
    }
    if (framed && rbp_set) {
        /* Framed functions heal rsp via leave at epilogue; do not correct. */
        return 0;
    }
    /* leaf: scan stack window for retaddr slot of a call to fs (or PLT->fs) */
    uint64_t slots[64];
    uint64_t base = r->rsp >= 0x100 ? r->rsp - 0x100 : r->rsp & ~7ULL;
    if (gmem_read(p, base, slots, sizeof(slots)) != (int)sizeof(slots)) {
        for (int i = 0; i < 64; i++) slots[i] = 0;
        for (int i = 0; i < 64; i++) { uint64_t a = base + (uint64_t)i * 8; gmem_read(p, a, &slots[i], 8); }
    }
    int best_idx = -1; int best_dist = 1000000;
    for (int i = 0; i < 64; i++) {
        uint64_t slot_addr = base + (uint64_t)i * 8;
        uint64_t w = wrapper_for_retaddr(p, r, slots[i]);
        if (!w || w != fs) continue;
        int dist = (int)(slot_addr > r->rsp ? slot_addr - r->rsp : r->rsp - slot_addr);
        if (r->rax == 302 || r->rax == 318) plat_log("[disp] rsp_scan nr=%lu leafcand slot=%lx val=%lx dist=%d\n", r->rax, slot_addr, slots[i], dist);
        if (dist < best_dist) { best_dist = dist; best_idx = i; }
        if (slot_addr == r->rsp) break;
    }
    if (best_idx < 0) return 0;
    uint64_t best_addr = base + (uint64_t)best_idx * 8;
    return (int)(best_addr - r->rsp);
}
/* ---------- ELF loader ---------- */
struct elf64_ehdr { unsigned char e_ident[16]; uint16_t e_type, e_machine; uint32_t e_version;
    uint64_t e_entry, e_phoff, e_shoff; uint32_t e_flags; uint16_t e_ehsize, e_phentsize, e_phnum; uint16_t e_shentsize, e_shnum, e_shstrndx; };
struct elf64_phdr { uint32_t p_type, p_flags; uint64_t p_offset, p_vaddr, p_paddr, p_filesz, p_memsz, p_align; };
#define AUXV_MAX 32
static int load_elf_image(struct proc *p, const unsigned char *data, uint32_t len,
                          char argv[][256], int argc, char envp[][256], int envc,
                          const char *exe_path, uint64_t *entry_out)
{
    if (len < sizeof(struct elf64_ehdr)) return -2; /* ENOENT-ish handled by caller */
    struct elf64_ehdr eh; memcpy(&eh, data, sizeof(eh));
    if (eh.e_ident[0] != 0x7f || eh.e_ident[1] != 'E' || eh.e_ident[2] != 'L' || eh.e_ident[3] != 'F') return -8; /* ENOEXEC */
    if (eh.e_type != 2) { LOG("[disp] elf type %d not EXEC (pid=%d %s)\n", eh.e_type, p->pid, exe_path); return -8; }
    if (eh.e_machine != 62) return -8;
    if (eh.e_phnum > 32 || eh.e_phoff + eh.e_phnum * sizeof(struct elf64_phdr) > len) return -8;
    uint64_t brk_base = 0;
    for (int i = 0; i < eh.e_phnum; i++) {
        struct elf64_phdr ph; memcpy(&ph, data + eh.e_phoff + i * sizeof(ph), sizeof(ph));
        if (ph.p_type == 3 /*INTERP*/) { LOG("[disp] PT_INTERP present, refusing %s\n", exe_path); return -8; }
        if (ph.p_type != 1) continue;
        uint64_t seg_end = ph.p_vaddr + ph.p_memsz;
        if (seg_end > brk_base) brk_base = seg_end;
    }
    brk_base = (brk_base + 4095) & PAGE_MASK;
    plat_log("[disp] load_elf pid=%d %s entry=%lx phnum=%d brk=%lx\n", p->pid, exe_path, eh.e_entry, eh.e_phnum, brk_base);
    /* destroy old image */
    vm_unmap_all_except_ipc(p);
    /* map segments */
    for (int i = 0; i < eh.e_phnum; i++) {
        struct elf64_phdr ph; memcpy(&ph, data + eh.e_phoff + i * sizeof(ph), sizeof(ph));
        if (ph.p_type != 1) continue;
        uint64_t start = ph.p_vaddr & PAGE_MASK;
        uint64_t end = (ph.p_vaddr + ph.p_memsz + 4095) & PAGE_MASK;
        for (uint64_t va = start; va < end; va += 4096) {
            struct pageent *e = find_page(p, va);
            uint32_t frame_cap;
            if (!e) {
                word slot; int er = alloc_object(8, 12, &slot); if (er) { LOG("[disp] elf alloc frame err %d va=%lx\n", er, va); return -12; }
                /* zero via window */
                { int _was; if (win_begin(p, va, slot, &_was)) { delete_cap(slot); return -12; }
                memset((void *)(uintptr_t)WINDOW_VA, 0, 4096);
                win_end(p, va, slot, _was); }
                frame_cap = slot;
                if (add_page(p, va, frame_cap, PG_ELF)) return -12;
                e = find_page(p, va);
            } else frame_cap = e->frame_cap;
            /* copy file portion */
            uint64_t file_lo = va > ph.p_vaddr ? va : ph.p_vaddr;
            uint64_t file_hi = va + 4096 < ph.p_vaddr + ph.p_filesz ? va + 4096 : ph.p_vaddr + ph.p_filesz;
            if (file_hi > file_lo) {
                int _was; if (win_begin(p, va, frame_cap, &_was)) return -12;
                memcpy((void *)(uintptr_t)(WINDOW_VA + (file_lo - va)),
                       data + ph.p_offset + (file_lo - ph.p_vaddr), file_hi - file_lo);
                win_end(p, va, frame_cap, _was);
            }
            if (!e->mapped) { int er = page_map_guest(p, va, frame_cap); if (er) { LOG("[disp] elf map err %d va=%lx\n", er, va); return -12; } }
            e->kind = PG_ELF;
        }
    }
    /* verify segment pages against source image (catches window-copy bugs) */
    {
        static unsigned char expb[8192]; static unsigned char gotb[8192];
        int bad = 0;
        for (int i = 0; i < eh.e_phnum && !bad; i++) {
            struct elf64_phdr ph; memcpy(&ph, data + eh.e_phoff + i * sizeof(ph), sizeof(ph));
            if (ph.p_type != 1) continue;
            uint64_t start = ph.p_vaddr & PAGE_MASK;
            uint64_t end = (ph.p_vaddr + ph.p_memsz + 4095) & PAGE_MASK;
            for (uint64_t va = start; va < end && !bad; va += 4096) {
                memset(expb, 0, 4096);
                uint64_t flo = va > ph.p_vaddr ? va : ph.p_vaddr;
                uint64_t fhi = va + 4096 < ph.p_vaddr + ph.p_filesz ? va + 4096 : ph.p_vaddr + ph.p_filesz;
                if (fhi > flo) memcpy(expb + (flo - va), data + ph.p_offset + (flo - ph.p_vaddr), fhi - flo);
                /* note: overlapping segments share pages; expected image for a page
                   may include bytes from neighbouring segment -- only check the
                   portion belonging to THIS segment plus zero-fill beyond filesz
                   up to memsz when no other segment covers the page. */
                if (gmem_read(p, va, gotb, 4096) != 4096) { plat_log("[disp] verify readfail va=%lx\n", va); bad = 1; break; }
                /* compare only this segment's file portion */
                if (fhi > flo && memcmp(expb + (flo - va), gotb + (flo - va), fhi - flo)) {
                    plat_log("[disp] VERIFY MISMATCH va=%lx seg=%d exp=%lx got=%lx\n", va, i,
                             *(uint64_t *)(expb + (flo - va)), *(uint64_t *)(gotb + (flo - va)));
                    bad = 1; break;
                }
            }
        }
        plat_log("[disp] load_elf verify %s pid=%d brk=%lx\n", bad ? "FAILED" : "OK", p->pid, brk_base);
    }
    p->brk_base = brk_base; p->brk_cur = brk_base;
    p->stack_top = STACK_TOP; p->stack_bottom_limit = STACK_LIMIT_BOTTOM;
    p->mmap_cursor = MMAP_REGION_LOW;
    for (uint64_t va = STACK_TOP - 256 * 1024; va < STACK_TOP; va += 4096) {
        int _e = vm_map_page_at(p, va);
        if (_e) plat_log("[disp] stack map va=%lx err=%d\n", va, _e);
        struct pageent *e = find_page(p, va); if (e) e->kind = PG_STACK;
    }
    /* build initial stack */
    uint64_t sp = STACK_TOP;
    /* strings area at top: argv, env, random */
    char *strbuf[64]; int nstr = 0;
    /* reserve random 16 bytes first (highest) */
    sp -= 16; uint64_t random_addr = sp;
    /* env strings */
    uint64_t env_addr[64]; int ne = envc < 64 ? envc : 64;
    for (int i = envc - 1; i >= 0; i--) {
        uint64_t l = strlen(envp[i]) + 1; sp -= l; sp &= ~7ULL;
        env_addr[i] = sp;
        if (gmem_write(p, sp, envp[i], l) < 0) return -12;
    }
    uint64_t argv_addr[64]; int na = argc < 64 ? argc : 64;
    for (int i = argc - 1; i >= 0; i--) {
        uint64_t l = strlen(argv[i]) + 1; sp -= l; sp &= ~7ULL;
        argv_addr[i] = sp;
        if (gmem_write(p, sp, argv[i], l) < 0) return -12;
    }
    (void)strbuf; (void)nstr;
    unsigned char rnd[16]; for (int i = 0; i < 16; i++) rnd[i] = (unsigned char)(0xa5 ^ (i * 37) ^ (p->pid << 3) ^ (uint8_t)(sp >> i));
    if (gmem_write(p, random_addr, rnd, 16) < 0) return -12;
    /* auxv */
    uint64_t phdr_addr = 0;
    for (int i = 0; i < eh.e_phnum; i++) {
        struct elf64_phdr ph; memcpy(&ph, data + eh.e_phoff + i * sizeof(ph), sizeof(ph));
        if (ph.p_type == 1 && ph.p_offset <= eh.e_phoff && eh.e_phoff < ph.p_offset + ph.p_filesz)
            phdr_addr = ph.p_vaddr + (eh.e_phoff - ph.p_offset);
    }
    if (!phdr_addr) phdr_addr = eh.e_phoff + 0x400000;
    struct { uint64_t k, v; } aux[] = {
        {3, phdr_addr}, {4, eh.e_phentsize}, {5, eh.e_phnum}, {6, 4096},
        {7, 0}, {8, 0}, {9, eh.e_entry}, {11, 0}, {12, 0}, {13, 0}, {14, 0},
        {16, 0}, {17, 100}, {23, 0}, {25, random_addr}, {31, argv_addr[0]},
    };
    int naux = sizeof(aux) / sizeof(aux[0]);
    int nwords = 1 + (na + 1) + (ne + 1) + 2 * (naux + 1);
    sp -= (uint64_t)nwords * 8; sp &= ~15ULL;
    uint64_t stack_words[256]; int wi = 0;
    stack_words[wi++] = (uint64_t)na;
    for (int i = 0; i < na; i++) stack_words[wi++] = argv_addr[i];
    stack_words[wi++] = 0;
    for (int i = 0; i < ne; i++) stack_words[wi++] = env_addr[i];
    stack_words[wi++] = 0;
    for (int i = 0; i < naux; i++) { stack_words[wi++] = aux[i].k; stack_words[wi++] = aux[i].v; }
    stack_words[wi++] = 0; stack_words[wi++] = 0;
    if (gmem_write(p, sp, stack_words, (uint64_t)wi * 8) < 0) return -12;
    { uint64_t chk[20]; if (gmem_read(p, sp, chk, sizeof(chk)) == (int)sizeof(chk)) { for (int ci = 0; ci < 20; ci++) plat_log("[disp] stkinit[%d]=%lx\n", ci, chk[ci]); } }
    /* entry registers */
    struct uregs r; memset(&r, 0, sizeof(r));
    r.rip = eh.e_entry; r.rsp = sp; r.rdx = 0; r.rflags = 0x202;
    plat_log("[disp] load_elf pid=%d initial rsp=%lx entry=%lx argc=%d envc=%d\n", p->pid, sp, eh.e_entry, na, ne);
    p->last_regs = r;
    p->fs_base = 0; p->gs_base = 0;
    p->has_exec_regs = 1; p->exec_regs = r;
    strncpy(p->exe_path, exe_path, sizeof(p->exe_path) - 1);
    *entry_out = eh.e_entry;
    return 0;
}
int plat_exec(struct proc *p, const char *path, char argv[][256], int argc, char envp[][256], int envc)
{
    const struct ramnode *node = 0; struct dynnode *dyn = 0; char norm[160];
    int e = core_resolve_file(p, path, 1, &node, &dyn, norm);
    if (e) { LOG("[disp] exec pid=%d path=%s resolve err=%d\n", p->pid, path, e); return e; }
    const unsigned char *data; uint32_t len;
    if (dyn) { data = dyn->data; len = dyn->len; } else { data = node->data; len = node->len; }
    if (!data) return -2;
    /* save fd table is in p (untouched by loader); cloexec fds closed by core before call */
    /* Dynamic guest (ET_DYN, or ET_EXEC with PT_INTERP): hand over to the
       F4 loader in LD_SO mode. It preloads main + PT_INTERP + the
       DT_NEEDED closure from the ramfs, builds the Linux initial stack
       (auxv AT_BASE/AT_PHDR/AT_ENTRY/...), and returns the interpreter
       entry; ld.so then relocates everything itself at runtime (like a
       real execve). Static ET_EXEC without PT_INTERP keeps the original
       F2 loader below, byte for byte. */
    {
        struct elf64_ehdr eh;
        int is_dyn = 0;
        if (len >= sizeof(eh)) {
            memcpy(&eh, data, sizeof(eh));
            if (eh.e_ident[0] == 0x7f && eh.e_ident[1] == 'E' && eh.e_ident[2] == 'L' && eh.e_ident[3] == 'F'
                && eh.e_machine == 62) {
                if (eh.e_type == 3) is_dyn = 1;
                else if (eh.e_type == 2 && eh.e_phnum <= 32
                         && eh.e_phoff + (uint64_t)eh.e_phnum * sizeof(struct elf64_phdr) <= len) {
                    for (int i = 0; i < eh.e_phnum; i++) {
                        struct elf64_phdr ph;
                        memcpy(&ph, data + eh.e_phoff + (uint64_t)i * sizeof(ph), sizeof(ph));
                        if (ph.p_type == 3 /* PT_INTERP */) { is_dyn = 1; break; }
                    }
                }
            }
        }
        if (is_dyn) {
            uint64_t entry = 0, sp = 0, brk_base = 0, stack_bottom = 0;
            LOG("[disp] exec DYNAMIC pid=%d %s type=%d -> F4 LD_SO loader\n", p->pid, norm, eh.e_type);
            vm_unmap_all_except_ipc(p);
            int er = dynld_sel4_load(p, norm, argv, argc, envp, envc,
                                     &entry, &sp, &brk_base, &stack_bottom);
            if (er) { LOG("[disp] exec dynamic load pid=%d %s err=%d\n", p->pid, norm, er); return er; }
            p->brk_base = brk_base; p->brk_cur = brk_base;
            p->stack_top = sp; p->stack_bottom_limit = stack_bottom;
            p->mmap_cursor = MMAP_REGION_LOW;
            p->fs_base = 0; p->gs_base = 0;
            struct uregs r; memset(&r, 0, sizeof(r));
            r.rip = entry; r.rsp = sp; r.rdx = 0; r.rflags = 0x202;
            p->last_regs = r;
            p->has_exec_regs = 1; p->exec_regs = r;
            strncpy(p->exe_path, norm, sizeof(p->exe_path) - 1);
            p->exe_node = node; p->exe_dyn = dyn;
            LOG("[disp] exec dynamic OK pid=%d %s entry(interp)=%lx sp=%lx brk=%lx\n",
                p->pid, norm, (unsigned long)entry, (unsigned long)sp, (unsigned long)brk_base);
            return 0;
        }
    }
    uint64_t entry;
    int er = load_elf_image(p, data, len, argv, argc, envp, envc, norm, &entry);
    if (er == 0) { p->exe_node = node; p->exe_dyn = dyn; }
    else LOG("[disp] exec load pid=%d %s err=%d\n", p->pid, norm, er);
    return er;
}

/* ---------- fork ---------- */
int plat_fork(struct proc *parent, struct uregs *regs, uint64_t clone_flags,
              uint64_t child_stack, uint64_t ptid_ptr, uint64_t ctid_ptr, int *child_pid_out)
{
    (void)clone_flags;
    if (child_stack) { LOG("[disp] clone with child_stack=%lx -> ENOSYS\n", child_stack); return -38; }
    int pid; struct proc *child = alloc_proc_slot(&pid);
    if (!child) { LOG("[disp] fork: no proc slot\n"); return -11; }
    child->ppid = parent->pid;
    /* copy scalar state */
    child->uid = parent->uid; child->gid = parent->gid; child->euid = parent->euid; child->egid = parent->egid;
    strcpy(child->cwd, parent->cwd); strcpy(child->exe_path, parent->exe_path); strcpy(child->comm, parent->comm);
    child->exe_node = parent->exe_node; child->exe_dyn = parent->exe_dyn;
    child->brk_base = parent->brk_base; child->brk_cur = parent->brk_cur;
    child->mmap_cursor = parent->mmap_cursor;
    child->stack_top = parent->stack_top; child->stack_bottom_limit = parent->stack_bottom_limit;
    child->fs_base = parent->fs_base; child->gs_base = parent->gs_base;
    child->sigmask = parent->sigmask; child->umask = parent->umask;
    memcpy(child->sigacts, parent->sigacts, sizeof(child->sigacts));
    for (int i = 0; i < MAX_FD; i++) {
        child->fds[i] = parent->fds[i]; child->fd_flags[i] = parent->fd_flags[i];
        if (child->fds[i]) child->fds[i]->refcount++;
    }
    child->fd_max = parent->fd_max;
    int e = eng_create_objects(child);
    if (e) { LOG("[disp] fork pid=%d create err=%d\n", pid, e); for (int i = 0; i < MAX_FD; i++) if (child->fds[i]) child->fds[i]->refcount--; proc_teardown_objects(child); return -12; }
    /* copy pages */
    unsigned char bounce[4096];
    for (int i = 0; i < parent->npages; i++) {
        struct pageent *pe = &parent->pages[i];
        if (pe->kind == PG_IPC) continue;
        uint64_t va = pe->va;
        word slot; e = alloc_object(8, 12, &slot); if (e) { LOG("[disp] fork alloc frame err=%d va=%lx\n", e, va); return -12; }
        { int _w1; if (win_begin(parent, va, pe->frame_cap, &_w1)) { delete_cap(slot); return -12; }
        memcpy(bounce, (void *)(uintptr_t)WINDOW_VA, 4096);
        win_end(parent, va, pe->frame_cap, _w1); }
        { int _w2; if (win_begin(child, va, slot, &_w2)) { delete_cap(slot); return -12; }
        memcpy((void *)(uintptr_t)WINDOW_VA, bounce, 4096);
        win_end(child, va, slot, _w2); }
        if (add_page(child, va, slot, pe->kind)) { delete_cap(slot); return -12; }
        int er = page_map_guest(child, va, slot);
        if (er) { LOG("[disp] fork map child err=%d va=%lx\n", er, va); return -12; }
    }
    struct uregs cr = *regs; cr.rax = 0; cr.rip = regs->rip + 2; cr.rsp = regs->rsp; /* resume after clone syscall */
    child->last_regs = cr;
    if (ctid_ptr) { uint32_t v = (uint32_t)pid; gmem_write(child, ctid_ptr, &v, 4); }
    uint64_t ctx[20]; ctx_from_uregs(&cr, parent->fs_base, parent->gs_base, ctx);
    e = tcb_write_regs(child->tcb_cap, 1, ctx, 20);
    if (e) LOG("[disp] fork start child err=%d\n", e);
    *child_pid_out = pid;
    if (ptid_ptr) { uint32_t v = (uint32_t)pid; gmem_write(parent, ptid_ptr, &v, 4); }
    LOG("[disp] fork pid=%d -> child=%d\n", parent->pid, pid);
    return 0;
}

/* ---------- demand paging ---------- */
int vm_demand_page(struct proc *p, uint64_t addr)
{
    uint64_t va = addr & PAGE_MASK;
    if (va >= STACK_LIMIT_BOTTOM && va < STACK_TOP) {
        int e = vm_map_page_at(p, va);
        if (e == 0) { struct pageent *pe = find_page(p, va); if (pe) pe->kind = PG_STACK; LOG("[disp] vmfault stack-grow pid=%d addr=%lx\n", p->pid, addr); }
        return e;
    }
    if (va >= (p->brk_base & PAGE_MASK) && va < ((p->brk_cur + 4095) & PAGE_MASK)) {
        int e = vm_map_page_at(p, va);
        if (e == 0) { struct pageent *pe = find_page(p, va); if (pe) pe->kind = PG_HEAP; LOG("[disp] vmfault heap pid=%d addr=%lx\n", p->pid, addr); }
        return e;
    }
    if (va >= MMAP_REGION_LOW && va < MMAP_REGION_HIGH) {
        int e = vm_map_page_at(p, va);
        if (e == 0) LOG("[disp] vmfault mmap pid=%d addr=%lx\n", p->pid, addr);
        return e;
    }
    /* F4 dynamic-loader arena (dynld_adapter.h): stack growth below a
       dynamic guest's reserved stack and holes between preload copies
       are demand-mapped zero, same policy as the fixed stack above. */
    if (va >= DYN_ARENA_LOW && va < DYN_ARENA_HIGH) {
        int e = vm_map_page_at(p, va);
        if (e == 0) LOG("[disp] vmfault dyn-arena pid=%d addr=%lx\n", p->pid, addr);
        return e;
    }
    /* ELF/BSS tail fallback: any low unmapped page below brk_base */
    if (va < p->brk_base && va >= 0x400000) {
        int e = vm_map_page_at(p, va);
        if (e == 0) LOG("[disp] vmfault elf-zero pid=%d addr=%lx\n", p->pid, addr);
        return e;
    }
    return -1;
}

/* ---------- boot / main loop ---------- */
static void *find_bootinfo(uint64_t init_rsp)
{
    uint64_t *sp = (uint64_t *)(uintptr_t)init_rsp;
    uint64_t argc = sp[0];
    LOG("[boot] init_rsp=%lx argc=%lu\n", init_rsp, argc);
    uint64_t *p = sp + 1 + argc + 1;
    while (*p) p++; /* envp */
    p++;
    struct bootinfo *found = 0;
    for (int i = 0; i < 64; i++) {
        uint64_t type = p[2 * i], val = p[2 * i + 1];
        LOG("[boot] auxv[%d] type=%lu val=%lx\n", i, type, val);
        if (!type) break;
        if (type == 64 && val) {
            struct bootinfo *cand = (struct bootinfo *)(uintptr_t)val;
            if (cand->numNodes == 1 && cand->initThreadCNodeSizeBits >= 4 && cand->initThreadCNodeSizeBits <= 20
                && cand->ipcBuffer && cand->untyped.end > cand->untyped.start)
                found = cand;
        }
    }
    if (!found) LOG("[boot] WARNING auxv type64 bootinfo not found, scanning values\n");
    if (!found) {
        for (int i = 0; i < 64; i++) {
            uint64_t type = p[2 * i], val = p[2 * i + 1];
            if (!type || val < 0x10000) continue;
            struct bootinfo *cand = (struct bootinfo *)(uintptr_t)val;
            if (cand->numNodes == 1 && cand->initThreadCNodeSizeBits >= 4 && cand->initThreadCNodeSizeBits <= 20
                && cand->ipcBuffer && cand->untyped.end > cand->untyped.start) { found = cand; break; }
        }
    }
    return found;
}
extern uint64_t init_rsp_magic;
extern uint64_t entry_regs[14];
static int bootinfo_plausible(struct bootinfo *c)
{
    return c && c->numNodes == 1 && c->initThreadCNodeSizeBits >= 4 && c->initThreadCNodeSizeBits <= 20
        && c->ipcBuffer && c->untyped.end > c->untyped.start && c->empty.end >= c->empty.start;
}
/* last-8 syscalls ring for VMFault classification dumps */
static uint64_t ring_nr_[8], ring_a1_[8], ring_rip_[8], ring_rsp_[8];
static int ring_n_;
void ring_push(uint64_t nr, uint64_t a1, uint64_t rip, uint64_t rsp)
{
    ring_nr_[ring_n_ & 7] = nr; ring_a1_[ring_n_ & 7] = a1;
    ring_rip_[ring_n_ & 7] = rip; ring_rsp_[ring_n_ & 7] = rsp; ring_n_++;
}
static void ring_dump(void)
{
    for (int i = 0; i < 8; i++) {
        int idx = (ring_n_ - 8 + i) & 7;
        if (ring_n_ < 8 && i < 8 - ring_n_) continue;
        plat_log("[disp] lastsyscall[-%d] nr=%lu a1=%lx rip=%lx rsp=%lx\n", 7 - i, ring_nr_[idx], ring_a1_[idx], ring_rip_[idx], ring_rsp_[idx]);
    }
}
void start_c(uint64_t bootinfo_ptr) /* global: called from _start asm, invisible to optimiser */
{
    uint64_t init_rsp = init_rsp_saved;
    /* early output via DebugPutChar inside plat_log (ioport not ready) */
    LOG("\n[disp] boot bootinfo_arg=%lx init_rsp=%lx entry_rdi=%lx\n", bootinfo_ptr, init_rsp, entry_regs[4]);
    LOG("[boot] entry regs rbx=%lx rcx=%lx rdx=%lx rsi=%lx rdi=%lx rbp=%lx r8=%lx r9=%lx r10=%lx r11=%lx r12=%lx r13=%lx r14=%lx r15=%lx\n",
        entry_regs[0], entry_regs[1], entry_regs[2], entry_regs[3], entry_regs[4], entry_regs[5], entry_regs[6], entry_regs[7], entry_regs[8], entry_regs[9], entry_regs[10], entry_regs[11], entry_regs[12], entry_regs[13]);
    if (bootinfo_plausible((struct bootinfo *)(uintptr_t)bootinfo_ptr))
        bi = (struct bootinfo *)(uintptr_t)bootinfo_ptr;
    else if (init_rsp)
        bi = find_bootinfo(init_rsp);
    else {
        LOG("[boot] FATAL entry rdi is not a plausible bootinfo and init_rsp=0\n");
        bi = 0;
    }
    if (!bi) { LOG("[boot] FATAL no bootinfo\n"); for (;;) plat_yield(); }
    ipc = bi->ipcBuffer;
    root_bits = bi->initThreadCNodeSizeBits;
    LOG("[boot] cnode_bits=%lu empty=[%lu,%lu) untyped=[%lu,%lu) ipcbuf=%lx\n",
        root_bits, bi->empty.start, bi->empty.end, bi->untyped.start, bi->untyped.end, (uint64_t)(uintptr_t)ipc);
    slot_cursor = bi->empty.start;
    nuts = 0;
    for (word s = bi->untyped.start; s < bi->untyped.end && nuts < 230; s++) {
        uint32_t idx = (uint32_t)(s - bi->untyped.start);
        if (idx >= bi->untyped.end - bi->untyped.start) break;
        /* untypedList indexed by order in untyped region */
        uts[nuts].cap = s;
        uts[nuts].offset = 0;
        uts[nuts].size_bits = bi->untypedList[idx].sizeBits;
        uts[nuts].is_device = bi->untypedList[idx].isDevice;
        uts[nuts].offset = 0;
        if (!bi->untypedList[idx].isDevice) LOG("[boot] untyped slot=%lu paddr=%lx bits=%d dev=0\n", s, bi->untypedList[idx].paddr, bi->untypedList[idx].sizeBits);
        nuts++;
    }
    /* fault endpoint */
    {
        word slot; int e = alloc_object(2 /*Endpoint*/, 4, &slot);
        if (e) { LOG("[boot] FATAL alloc endpoint err=%d\n", e); for (;;) plat_yield(); }
        fault_ep_cap_obj = slot;
        LOG("[boot] fault endpoint cap slot=%lu\n", slot);
    }
    /* root window holder vspace = slot 3 */
    memset(&root_vspace_holder, 0, sizeof(root_vspace_holder));
    root_vspace_holder.pml4_cap = ROOT_VSPACE_CAP;
    root_vspace_holder.used = 1;
    /* IOPort for COM1 */
    {
        word slot = slot_alloc();
        word caps[1] = { ROOT_CNODE_CAP };
        word mrs[4] = { 0x3f8, 0x3ff, slot, 64 };
        word out[4];
        int e = invoke(IOPORT_CONTROL_CAP, 44 /*IOPortControl_Issue*/, mrs, 4, caps, 1, out);
        LOG("[boot] IOPort issue err=%d slot=%lu\n", e, slot);
        if (e == 0) {
            ioport_cap = slot; ioport_ready = 1;
            io_out8(0x3f8 + 1, 0x00);
            io_out8(0x3f8 + 3, 0x80);
            io_out8(0x3f8 + 0, 0x01);
            io_out8(0x3f8 + 1, 0x00);
            io_out8(0x3f8 + 3, 0x03);
            io_out8(0x3f8 + 2, 0x07);
            io_out8(0x3f8 + 4, 0x0b);
            LOG("[boot] serial COM1 ready (IOPort)\n");
        }
    }
    core_init();
    /* pin priorities: root dispatcher highest, guests below (reply-cap race) */
    {
        word caps1[1] = { 1 }; word pm[1] = { 0 }; word out[4];
        int pe = invoke(1 /*own TCB*/, 7 /*TCBSetMCPriority*/, pm, 1, caps1, 1, out);
        LOG("[boot] root SetMCPriority(0) err=%d\n", pe);
        pe = invoke(1 /*own TCB*/, 6 /*TCBSetPriority*/, pm, 1, caps1, 1, out);
        LOG("[boot] root SetPriority(0) err=%d\n", pe);
    }
    /* create /init process */
    int pid; struct proc *initp = alloc_proc_slot(&pid);
    if (!initp) { LOG("[boot] FATAL no proc slot\n"); for (;;) plat_yield(); }
    initp->ppid = 0;
    strcpy(initp->cwd, "/");
    strcpy(initp->comm, "init");
    initp->uid = initp->gid = initp->euid = initp->egid = 0;
    int e = eng_create_objects(initp);
    if (e) { LOG("[boot] FATAL create init objects err=%d\n", e); for (;;) plat_yield(); }
    {
        char argv[8][256]; char envp[8][256];
        memset(argv, 0, sizeof(argv)); memset(envp, 0, sizeof(envp));
        strcpy(argv[0], "/init");
        strcpy(envp[0], "PATH=/bin:/sbin:/usr/bin:/usr/sbin");
        strcpy(envp[1], "HOME=/root");
        strcpy(envp[2], "TERM=linux");
        e = plat_exec(initp, "/init", argv, 1, envp, 3);
        if (e) { LOG("[boot] FATAL load /init err=%d\n", e); for (;;) plat_yield(); }
    }
    /* init std fds are set by core_init? No: set here via core helper */
    extern void core_setup_std_fds(struct proc *p);
    core_setup_std_fds(initp);
    {
        uint64_t ctx[20]; ctx_from_uregs(&initp->exec_regs, 0, 0, ctx);
        e = tcb_write_regs(initp->tcb_cap, 1, ctx, 20);
        LOG("[disp] started /init pid=%d WriteRegisters err=%d\n", pid, e);
    }
    LOG("[disp] entering fault loop pid1 exists, next_pid=%d\n", next_pid);
    /* main fault loop: NBRecv+yield instead of blocking Recv so fault
       delivery is always the queued path (SP field consistent = true rsp;
       direct delivery in this kernel reports SP+8, see rsp_offset_for). */
    for (;;) {
        word badge; word regmr[4]; word tag;
        /* Yield FIRST: guest runs and faults while we are in yield (not in
           Recv/NBRecv), so delivery is always the queued path where the
           fault SP field equals true rsp. Then dequeue with NBRecv. */
        for (;;) {
            struct rawout o;
            ipc->tag = 0;
            raw_syscall((word)-8 /*NBRecv*/, fault_ep_cap_obj, 0, 0, 0, 0, 0, &o);
            badge = o.rdi; for (int i = 0; i < 4; i++) regmr[i] = o.mr[i];
            tag = o.rsi;
            if (mi_label(tag) != 0) break;
            plat_yield();
        }
        word label = mi_label(tag);
        word len = mi_len(tag);
        word mr[120];
        for (int i = 0; i < 120; i++) mr[i] = ipc->msg[i];
        for (int i = 0; i < 4; i++) mr[i] = regmr[i]; /* fault MR0..3 always in registers (copyMRsFault/setMR); buffer MR0..3 is stale */
        /* also captured register MRs are in ipc msg (kernel copies) */
        int pidf = (int)badge;
        struct proc *p = find_proc_by_pid(pidf);
        if (!p) { LOG("[disp] fault label=%lu len=%lu badge=%lu no proc, ignore\n", label, len, badge); continue; }
        if (label == 2) { /* UnknownSyscall */
            struct uregs r;
            r.rax = mr[0]; r.rbx = mr[1]; r.rcx = mr[2]; r.rdx = mr[3]; r.rsi = mr[4]; r.rdi = mr[5];
            r.rbp = mr[6]; r.r8 = mr[7]; r.r9 = mr[8]; r.r10 = mr[9]; r.r11 = mr[10];
            r.r12 = mr[11]; r.r13 = mr[12]; r.r14 = mr[13]; r.r15 = mr[14];
            r.rip = mr[15]; r.rsp = mr[16]; r.rflags = mr[17];
            p->last_regs = r;
            { static int _tn; if (_tn < 3000) { _tn++; uint64_t _s[3]; int _sr = gmem_read(p, r.rsp, _s, sizeof(_s)); plat_log("[disp] sc pid=%d nr=%lu rip=%lx rsp=%lx w=%lx stk[0]=%lx stk[1]=%lx stk[2]=%lx\n", p->pid, r.rax, r.rip, r.rsp, mr[18] /* w: seL4 syscall word (int-trap path: 0xC8000000|nr); msg[18] */, _sr==24?_s[0]:0, _sr==24?_s[1]:0, _sr==24?_s[2]:0); } }
            { extern void ring_push(uint64_t nr, uint64_t a1, uint64_t rip, uint64_t rsp); ring_push(r.rax, r.rdi, r.rip, r.rsp); }
            int action = ACT_RESUME;
            long ret = syscall_dispatch(p, &r, &action);
            if (action == ACT_EXIT) {
                p->state = PR_ZOMBIE;
                LOG("[disp] pid=%d exited status=%d (linux wait status)\n", p->pid, p->exit_status);
                continue; /* no reply */
            }
            if (action == ACT_EXEC) {
                uint64_t ctx[20]; ctx_from_uregs(&p->exec_regs, p->fs_base, p->gs_base, ctx);
                int we = tcb_write_regs(p->tcb_cap, 0, ctx, 20);
                if (we) LOG("[disp] exec WriteRegisters err=%d pid=%d\n", we, p->pid);
                reply0();
                continue;
            }
            struct uregs nr = r; nr.rax = (uint64_t)ret;
            nr.rip = r.rip + 2; /* FaultIP = syscall/int insn addr; resume after it */
            /* Guest `syscall` insns are patched at build time to `int 0xC8`
               (gen_ramfs.py): the fast-syscall path never saves user RSP
               (traps.S handle_fastsyscall skips the RSP slot; libsel4 keeps
               rsp in rbx), whereas the interrupt/trap path saves the true
               RSP in hardware. So r.rsp here is the true user rsp and is
               restored verbatim - no scan correction. */
            nr.rsp = r.rsp;
            uint64_t ctx[20]; ctx_from_uregs(&nr, p->fs_base, p->gs_base, ctx);
            int we = tcb_write_regs(p->tcb_cap, 0, ctx, 20);
            if (we) LOG("[disp] WriteRegisters err=%d pid=%d nr=%lu\n", we, p->pid, r.rax);
            reply0();
        } else if (label == 5) { /* VMFault (tag 5 in this kernel) */
            uint64_t ip = mr[0], addr = mr[1], prefetch = mr[2];
            LOG("[disp] VMFault pid=%d ip=%lx addr=%lx prefetch=%lu fsr=%lx regmr=[%lx %lx %lx %lx] buf=[%lx %lx %lx %lx %lx %lx %lx %lx] exe=%s\n", p->pid, ip, addr, prefetch, mr[3], regmr[0], regmr[1], regmr[2], regmr[3], mr[0], mr[1], mr[2], mr[3], mr[4], mr[5], mr[6], mr[7], p->exe_path);
            { uint64_t ctx[20]; int re = tcb_read_regs(p->tcb_cap, ctx, 20);
              LOG("[disp] VMFault TCBread err=%d rip=%lx rsp=%lx rax=%lx rbx=%lx rcx=%lx rdx=%lx rsi=%lx rdi=%lx rbp=%lx r8=%lx r9=%lx r10=%lx fs=%lx\n", re, ctx[0], ctx[1], ctx[3], ctx[4], ctx[5], ctx[6], ctx[7], ctx[8], ctx[9], ctx[10], ctx[11], ctx[12], ctx[18]);
              uint64_t stk[16]; if (gmem_read(p, ctx[1], stk, sizeof(stk)) == (int)sizeof(stk)) { for (int si = 0; si < 16; si++) LOG("[disp] stk[%d]=%lx\n", si, stk[si]); }
              { uint64_t ent[24]; uint64_t base = ctx[11]; if (base && gmem_read(p, base, ent, sizeof(ent)) == (int)sizeof(ent)) { for (int si = 0; si < 24; si++) LOG("[disp] tbl[%d]=%lx\n", si, ent[si]); } }
              { static const int ids[6] = { 33, 26, 1, 14, 24, 17 }; for (int ii = 0; ii < 6; ii++) { uint64_t e[17]; uint64_t ea = ctx[11] + (uint64_t)ids[ii] * 136; if (ea && gmem_read(p, ea, e, sizeof(e)) == (int)sizeof(e)) LOG("[disp] tun id=%d kind=%lu val=%lx flagq=%lx name0=%lx\n", ids[ii], e[6], e[11], e[13], e[0]); } }
              uint64_t stk2[8]; if (ctx[9] && gmem_read(p, ctx[9], stk2, sizeof(stk2)) == (int)sizeof(stk2)) { for (int si = 0; si < 8; si++) LOG("[disp] rbpstk[%d]=%lx\n", si, stk2[si]); } }
            int e2 = vm_demand_page(p, addr);
            if (e2 == 0) { reply0(); }
            else {
                const char *cls = (ip < 0x1000ULL) ? "null/small-jump fetch (corrupted ret/jmp target)"
                    : (addr >= STACK_LIMIT_BOTTOM && addr < STACK_TOP) ? "stack-demand-unmapped"
                    : "unmapped-data-or-fetch";
                LOG("[disp] VMFault CLASSIFY pid=%d ip=%lx addr=%lx class=%s demand_err=%d\n", p->pid, ip, addr, cls, e2);
                ring_dump();
                LOG("[disp] pid=%d killed by VMFault addr=%lx class=%s\n", p->pid, addr, cls);
                p->state = PR_ZOMBIE; p->exit_status = 11 /*SIGSEGV signalled*/;
                continue;
            }
        } else if (label == 3) { /* UserException */
            LOG("[disp] UserException pid=%d ip=%lx sp=%lx flags=%lx num=%lu code=%lu exe=%s\n",
                p->pid, mr[0], mr[1], mr[2], mr[3], mr[4], p->exe_path);
            p->state = PR_ZOMBIE; p->exit_status = 11;
            continue;
        } else {
            LOG("[disp] fault label=%lu pid=%d len=%lu mr0=%lx mr1=%lx mr2=%lx mr3=%lx\n", label, p->pid, len, mr[0], mr[1], mr[2], mr[3]);
            p->state = PR_ZOMBIE; p->exit_status = 11;
            continue;
        }
    }
}

/* entry stub: save kernel rsp, switch to our stack, call start_c */
__asm__(".globl _start\n_start:\n"
        /* kernel enters root thread with all regs zeroed except rdi=bootinfo ptr
           (& GS base = IPC buffer). Save entry regs FIRST, before clobbering. */
        "mov %rbx, entry_regs(%rip)\n"
        "mov %rcx, entry_regs+8(%rip)\n"
        "mov %rdx, entry_regs+16(%rip)\n"
        "mov %rsi, entry_regs+24(%rip)\n"
        "mov %rdi, entry_regs+32(%rip)\n"
        "mov %rbp, entry_regs+40(%rip)\n"
        "mov %r8, entry_regs+48(%rip)\n"
        "mov %r9, entry_regs+56(%rip)\n"
        "mov %r10, entry_regs+64(%rip)\n"
        "mov %r11, entry_regs+72(%rip)\n"
        "mov %r12, entry_regs+80(%rip)\n"
        "mov %r13, entry_regs+88(%rip)\n"
        "mov %r14, entry_regs+96(%rip)\n"
        "mov %r15, entry_regs+104(%rip)\n"
        "mov %rsp, init_rsp_saved(%rip)\n"
        "mov %rdi, %r12\n" /* keep bootinfo ptr across stack switch */
        "lea root_stack_top(%rip), %rsp\n"
        "and $-16, %rsp\n"
        "mov %r12, %rdi\n"
        "call start_c\n"
        "1: jmp 1b\n"
        ".section .bss\n.align 16\nroot_stack_bottom: .skip 131072\nroot_stack_top:\n"
        ".section .data\n.align 8\n"
        ".globl init_rsp_saved\ninit_rsp_saved: .skip 8\n"
        ".globl init_rsp_magic\ninit_rsp_magic: .skip 8\n"
        ".globl entry_regs\nentry_regs: .skip 112\n"
        ".section .text\n");
