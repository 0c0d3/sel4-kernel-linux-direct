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
/* W2: F5 userspace network stack (copied from src/network-tls/src/, see
 * guest-integration/README). Only the wire/stream layers are linked:
 * tcpip_min + dns_min + net_api + virtio_net_legacy driver. */
#include "f5/tcpip_min.h"
#include "f5/dns_min.h"
#include "f5/net_api.h"
#include "f5/virtio_net_legacy.h"
#if defined(W2_WITH_TLS) && W2_WITH_TLS
#include "f5/tls_client.h"
extern const char f5_tls_ca_pem[];
extern const unsigned int f5_tls_ca_pem_len;
#endif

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

/* W2: helpers the F5 stack needs freestanding (pattern from F5 pd/minilibc.c,
 * which is the documented source of these: tcpip_parse_ipv4 uses sscanf,
 * tcpip_http_get uses strtol, the bridge uses strstr). */
static int hs_isspace(int c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }
static int hs_isdigit(int c) { return c >= '0' && c <= '9'; }
char *strstr(const char *hay, const char *needle)
{
    if (!*needle) return (char *)hay;
    for (uint64_t i = 0; hay[i]; i++) { uint64_t j = 0; while (needle[j] && hay[i + j] == needle[j]) j++; if (!needle[j]) return (char *)(hay + i); }
    return 0;
}
char *strchr(const char *s, int c){ while(*s){ if(*s==(char)c) return (char*)s; s++; } return c==0?(char*)s:0; }
int atoi(const char *s){ int sign=1; long v=0; while(hs_isspace((unsigned char)*s)) s++; if(*s=='-'){sign=-1;s++;} else if(*s=='+') s++; while(hs_isdigit((unsigned char)*s)){ v=v*10+(*s-'0'); s++; } return (int)(sign*v); }
long strtol(const char *s, char **end, int base)
{
    (void)base; int sign = 1; long v = 0;
    while (hs_isspace((unsigned char)*s)) s++;
    if (*s == '-') { sign = -1; s++; } else if (*s == '+') s++;
    while (hs_isdigit((unsigned char)*s)) { v = v * 10 + (*s - '0'); s++; }
    if (end) *end = (char *)s;
    return sign * v;
}
unsigned long strtoul(const char *s, char **end, int base)
{
    while (hs_isspace((unsigned char)*s)) s++;
    if (*s == '+') s++;
    unsigned b = (unsigned)base;
    if ((b == 0 || b == 16) && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) { s += 2; b = 16; }
    else if (b == 0) b = 10;
    unsigned long v = 0;
    for (;;) {
        int d = (*s >= '0' && *s <= '9') ? *s - '0' : (*s >= 'a' && *s <= 'z') ? *s - 'a' + 10 : (*s >= 'A' && *s <= 'Z') ? *s - 'A' + 10 : -1;
        if (d < 0 || (unsigned)d >= b) break;
        v = v * b + (unsigned long)d; s++;
    }
    if (end) *end = (char *)s;
    return v;
}
static int f5_vsscanf(const char *str, const char *fmt, __builtin_va_list ap)
{
    int assigned = 0; const char *p = str;
    for (const char *f = fmt; *f; f++) {
        if (*f != '%') {
            if (*f == ' ') { while (hs_isspace((unsigned char)*p)) p++; continue; }
            if (*p != *f) break;
            p++; continue;
        }
        f++;
        if (*f == 'c') { char *o = __builtin_va_arg(ap, char *); if (!*p) break; *o = *p++; assigned++; }
        else if (*f == 's') { char *o = __builtin_va_arg(ap, char *); if (!*p) break; while (*p && !hs_isspace((unsigned char)*p)) *o++ = *p++; *o = 0; assigned++; }
        else if (*f == 'u' || *f == 'd') {
            int neg = 0; unsigned v = 0; int any = 0;
            while (hs_isspace((unsigned char)*p)) p++;
            if (*f == 'd' && *p == '-') { neg = 1; p++; }
            while (hs_isdigit((unsigned char)*p)) { v = v * 10 + (unsigned)(*p++ - '0'); any = 1; }
            if (!any) break;
            if (*f == 'd') { int *o = __builtin_va_arg(ap, int *); *o = neg ? -(int)v : (int)v; }
            else { unsigned *o = __builtin_va_arg(ap, unsigned *); *o = v; }
            assigned++;
        } else break;
    }
    return assigned;
}
/* glibc <stdio.h> macro-redirects sscanf -> __isoc99_sscanf, which is the
 * symbol F5 objects reference; defining sscanf once therefore provides both. */
int sscanf(const char *str, const char *fmt, ...) { __builtin_va_list ap; __builtin_va_start(ap, fmt); int r = f5_vsscanf(str, fmt, ap); __builtin_va_end(ap); return r; }
/* FUSION fix: with W2_WITH_TLS=0 nothing includes <stdio.h>, so the
 * sscanf-> __isoc99_sscanf macro rename above never happens and tcpip_min.o
 * (compiled against glibc headers) references __isoc99_sscanf unresolved.
 * Provide the alias explicitly in that configuration. */
#if !defined(W2_WITH_TLS) || !W2_WITH_TLS
int __isoc99_sscanf(const char *str, const char *fmt, ...) { __builtin_va_list ap; __builtin_va_start(ap, fmt); int r = f5_vsscanf(str, fmt, ap); __builtin_va_end(ap); return r; }
#endif

/* W2: minimal snprintf for the F5 stack (tcpip_min/dns_min/net_api). Supports
 * %s %d %i %u %x %c %% with optional 0-flag, field width and l/ll/z length
 * (all treated as 64-bit, matching the F5 format strings in use). Returns
 * would-be length like C99 snprintf. Not a general printf. */
int snprintf(char *out, uint64_t cap, const char *fmt, ...)
{
    __builtin_va_list ap; __builtin_va_start(ap, fmt);
    uint64_t n = 0;
    #define SNOUT(ch) do { if (cap && n + 1 < cap) out[n] = (char)(ch); n++; } while (0)
    for (const char *p = fmt; *p; p++) {
        if (*p != '%') { SNOUT(*p); continue; }
        p++;
        if (!*p) break;
        int zero = 0, width = 0;
        if (*p == '-') { /* left-justify unsupported: treat as width then pad right semantics lost; F5 does not use it */ p++; }
        if (*p == '0') { zero = 1; p++; }
        while (*p >= '0' && *p <= '9') { width = width * 10 + (*p - '0'); p++; }
        int islong = 0;
        if (*p == 'l') { islong = 1; p++; if (*p == 'l') p++; }
        if (*p == 'z') { islong = 1; p++; }
        if (*p == 'h') p++;
        char spec = *p;
        uint64_t uv = 0; int64_t sv = 0; const char *ss = 0; char sc = 0;
        char numbuf[32]; int nlen = 0;
        if (spec == 's') { ss = __builtin_va_arg(ap, const char *); if (!ss) ss = "(null)"; }
        else if (spec == 'd' || spec == 'i') { sv = islong ? __builtin_va_arg(ap, int64_t) : (int64_t)__builtin_va_arg(ap, int); }
        else if (spec == 'u' || spec == 'x') { uv = islong ? __builtin_va_arg(ap, uint64_t) : (uint64_t)__builtin_va_arg(ap, unsigned int); }
        else if (spec == 'c') { sc = (char)__builtin_va_arg(ap, int); }
        else if (spec == '%') { SNOUT('%'); continue; }
        else { SNOUT('%'); SNOUT(spec); continue; }
        if (ss) { int L = 0; while (ss[L]) L++; for (int i = 0; i < L; i++) SNOUT(ss[i]); continue; }
        if (spec == 'c') { SNOUT(sc); continue; }
        /* numeric */
        uint64_t mag = (spec == 'd' || spec == 'i') ? (sv < 0 ? (uint64_t)(-sv) : (uint64_t)sv) : uv;
        int base = (spec == 'x') ? 16 : 10;
        char rev[24]; int nr = 0;
        if (mag == 0) rev[nr++] = '0';
        while (mag) { int d = (int)(mag % (uint64_t)base); mag /= (uint64_t)base; rev[nr++] = (char)(d < 10 ? '0' + d : 'a' + d - 10); }
        int neg = (spec == 'd' || spec == 'i') && sv < 0;
        nlen = nr + neg;
        int pad = width > nlen ? width - nlen : 0;
        if (neg) SNOUT('-');
        if (!zero) for (int i = 0; i < pad; i++) SNOUT(' ');
        if (zero) for (int i = 0; i < pad; i++) SNOUT('0');
        for (int i = nr - 1; i >= 0; i--) SNOUT(numbuf[0] = rev[i]);
        (void)numbuf;
    }
    __builtin_va_end(ap);
    if (cap) out[n < cap ? n : cap - 1] = 0;
    #undef SNOUT
    return (int)n;
}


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
static word slot_hw;            /* high-water mark of slot_cursor (INSTRUMENTATION) */
static word slot_live_hw;       /* high-water of live caps = cursor - free_n */
static word slot_alloc(void)
{
    word s = 0;
    if (slot_free_n > 0) s = slot_free_stack[--slot_free_n];
    else if (slot_cursor < bi->empty.end) s = slot_cursor++;
    if (!s) return 0;
    if (slot_cursor > slot_hw) slot_hw = slot_cursor;
    if (slot_cursor - (word)slot_free_n > slot_live_hw) slot_live_hw = slot_cursor - (word)slot_free_n;
    return s;
}
/* INSTRUMENTATION: cnode budget report (does not affect allocation). */
void plat_log(const char *fmt, ...);
static void slot_report(const char *tag)
{
    plat_log("[slots] %s hw=%lu live_hw=%lu cursor=%lu free_n=%d limit=%lu remaining=%lu\n",
        tag, slot_hw, slot_live_hw, slot_cursor, slot_free_n, bi->empty.end,
        bi->empty.end > slot_cursor ? bi->empty.end - slot_cursor : 0);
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
struct utstate { word cap; uint64_t offset; uint32_t size_bits; int is_device; uint64_t paddr; };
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
static void plat_kbd_poll(void); /* W3 PS/2 poller, defined in gfx section */
int plat_serial_read_byte_noblock(void)
{
    /* W3: while the dispatcher spins waiting for serial input (guest
     * blocked on the reply cap, root never returns to its idle loop),
     * PS/2 scancodes must be harvested here or sendkey is lost. */
    plat_kbd_poll();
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

/* ================= W2: F5 network bridge (dispatcher <-> F5 stack) =================
 * Architecture note (honest): F5's deliverable is a Microkit PD, but F2 is a
 * bare seL4 first-build root task (no Microkit, no loader, its kernel comes
 * from sel4-linux-integration/first-build). There is no channel by which a
 * Microkit PD could be addressed from this root task. The integration that
 * closes on this base is therefore: the F5 stack (virtio-net legacy polling
 * driver + tcpip_min + dns_min + net_api, unmodified copies in src/f5/) is
 * linked into the dispatcher root task itself -- still pure userspace, still
 * pristine kernel -- and the guest's socket syscalls (syscall_core.c) are
 * routed to it through plat_net_* below. The guest thread is fault-blocked
 * while a syscall is serviced, so the root task can spin-poll the NIC on its
 * behalf exactly like net_pd.c did. Single TCP connection at a time and
 * DNS-only UDP are F5 tcpip_min limitations, kept and logged, not hidden. */
#define NET_E_AGAIN    11
#define NET_E_BADF      9
#define NET_E_CONNREFUSED 111
#define NET_E_CONNRESET 104
#define NET_E_EISCONN  106
#define NET_E_HOSTUNREACH 113
#define NET_E_INVAL    22
#define NET_E_NOTCONN 107
#define NET_E_NOTSOCK  88
#define NET_E_NOTSUPP  95
#define NET_E_EMFILE   24
#define NET_E_ENODEV   19
#define NET_E_TIMEDOUT 110
#define NET_E_PIPE     32
#define NET_DMA_PAGES  48
#define NET_DMA_VA     (2ULL << 39) /* root vspace, PML4 idx 2 (window is idx 1) */
#define NET_MAX_SOCK   4

static word net_pci_cap, net_bar_cap;
/* FUSION: W3 gfx section (defined below) owns the PCI-config IOPort cap
 * [0xcf8,0xcff], issued at boot in gfx_probe_boot path. Tentative decl so
 * the W2 net init can share it (see net_ensure_dev). */
static word pci_ioport_cap;
static int net_dma_ready, net_dev_state; /* 0 uninit, 1 ready, -1 failed */
static uint8_t *net_dma_va;
static uint64_t net_dma_pa;
static uint16_t net_bar_base;
static vnl_dev_t net_vdev;
static tcpip_config_t net_cfg;
static tcpip_stack_t net_st, net_dns_st;
static net_conn_t net_conn;
static int net_tcp_owner = -1;

struct netsock {
    int used, type, nonblock, connected, has_remote, rd_closed, wr_closed;
    uint32_t rip; uint16_t rport, lport;
    uint8_t dns_resp[1024]; int dns_len;
};
static struct netsock netsocks[NET_MAX_SOCK];

static void net_fmt_ip(uint32_t ip, char *buf, uint64_t cap)
{ tcpip_format_ipv4(ip, buf, (size_t)cap); }

/* ---- generic IOPort caps for PCI config (0xCF8) and virtio BAR0 ---- */
static int net_issue_ioport(word first, word last, word *cap_out)
{
    word slot = slot_alloc();
    if (!slot) return -1;
    word caps[1] = { ROOT_CNODE_CAP };
    word mrs[4] = { first, last, slot, 64 };
    word out[4];
    int e = invoke(IOPORT_CONTROL_CAP, 44 /*IOPortControl_Issue*/, mrs, 4, caps, 1, out);
    if (e) { plat_log("[net] IOPort issue [%lx,%lx] err=%d slot=%lu\n", first, last, e, slot); return -1; }
    *cap_out = slot;
    return 0;
}
static uint32_t net_io_in32(word cap, int port) { word mrs[1] = { (word)port }; word out[4]; int e = invoke(cap, 47 /*IOPortIn32*/, mrs, 1, 0, 0, out); return e ? 0xffffffffu : (uint32_t)out[0]; }
static void net_io_out32(word cap, int port, uint32_t v) { word mrs[2] = { (word)port, (word)v }; invoke(cap, 50 /*IOPortOut32*/, mrs, 2, 0, 0, 0); }
static uint8_t net_io_in8(word cap, int port) { word mrs[1] = { (word)port }; word out[4]; int e = invoke(cap, 45, mrs, 1, 0, 0, out); return e ? 0xff : (uint8_t)out[0]; }
static uint16_t net_io_in16(word cap, int port) { word mrs[1] = { (word)port }; word out[4]; int e = invoke(cap, 46, mrs, 1, 0, 0, out); return e ? 0xffff : (uint16_t)out[0]; }
static void net_io_out8(word cap, int port, uint8_t v) { word mrs[2] = { (word)port, (word)v }; invoke(cap, 48, mrs, 2, 0, 0, 0); }
static void net_io_out16(word cap, int port, uint16_t v) { word mrs[2] = { (word)port, (word)v }; invoke(cap, 49, mrs, 2, 0, 0, 0); }

static uint32_t net_pci_read32(uint32_t dev, uint32_t reg)
{ net_io_out32(net_pci_cap, 0xCF8, 0x80000000u | ((dev & 0x1fu) << 11) | (reg & 0xfcu)); return net_io_in32(net_pci_cap, 0xCFC); }
static void net_pci_write32(uint32_t dev, uint32_t reg, uint32_t v)
{ net_io_out32(net_pci_cap, 0xCF8, 0x80000000u | ((dev & 0x1fu) << 11) | (reg & 0xfcu)); net_io_out32(net_pci_cap, 0xCFC, v); }

/* ---- virtio BAR0 ops (offsets relative to discovered BAR0) ---- */
static uint32_t bar_in32(void *c, uint32_t off) { (void)c; return net_io_in32(net_bar_cap, net_bar_base + (int)off); }
static uint16_t bar_in16(void *c, uint32_t off) { (void)c; return net_io_in16(net_bar_cap, net_bar_base + (int)off); }
static uint8_t  bar_in8(void *c, uint32_t off) { (void)c; return net_io_in8(net_bar_cap, net_bar_base + (int)off); }
static void bar_out32(void *c, uint32_t off, uint32_t v) { (void)c; net_io_out32(net_bar_cap, net_bar_base + (int)off, v); }
static void bar_out16(void *c, uint32_t off, uint16_t v) { (void)c; net_io_out16(net_bar_cap, net_bar_base + (int)off, (uint16_t)v); }
static void bar_out8(void *c, uint32_t off, uint8_t v) { (void)c; net_io_out8(net_bar_cap, net_bar_base + (int)off, v); }

/* ---- frame glue (adapted from F5 pd/net_pd.c) ---- */
#define NET_SW_FRAMES 16
static uint8_t net_sw_frames[NET_SW_FRAMES][1518];
static uint16_t net_sw_len[NET_SW_FRAMES];
static unsigned net_sw_head, net_sw_tail, net_sw_count;
static void net_on_rx(void *ctx, const uint8_t *f, size_t len)
{
    (void)ctx;
    if (net_sw_count >= NET_SW_FRAMES || len > 1518) return;
    memcpy(net_sw_frames[net_sw_tail], f, len);
    net_sw_len[net_sw_tail] = (uint16_t)len;
    net_sw_tail = (net_sw_tail + 1) % NET_SW_FRAMES;
    net_sw_count++;
}
static int drv_tx(const uint8_t *f, size_t len, void *ctx)
{ (void)ctx; return vnl_send_frame(&net_vdev, f, len) == 0 ? (int)len : -1; }
static int drv_rx(uint8_t *f, size_t cap, void *ctx)
{
    (void)ctx;
    for (long spin = 0; spin < 400000 && net_sw_count == 0; spin++) {
        vnl_poll_rx(&net_vdev, net_on_rx, NULL);
        vnl_poll_tx(&net_vdev);
    }
    if (net_sw_count == 0) return 0;
    size_t len = net_sw_len[net_sw_head];
    if (len > cap) len = cap;
    memcpy(f, net_sw_frames[net_sw_head], len);
    net_sw_head = (net_sw_head + 1) % NET_SW_FRAMES;
    net_sw_count--;
    return (int)len;
}

/* Boot-time contiguous DMA reservation. Must run early (start_c, before the
 * first guest is created): allocates NET_DMA_PAGES Page caps in ONE retype
 * window from an untouched RAM untyped, verifies physical contiguity with
 * X86PageGetAddress (label 41, derived from the verified F2 label map:
 * PageUnmap=40, ASIDPoolAssign=43, IOPortIssue=44 => no IOMMU/VTX slots),
 * then maps them into the root vspace at NET_DMA_VA. Any failure leaves the
 * shell fully bootable and only disables networking, loudly logged. */
int plat_net_reserve_dma(void)
{
    int best = -1; uint64_t bestoff = ~0ULL;
    for (int i = 0; i < nuts; i++) {
        if (uts[i].is_device) continue;
        uint64_t tot = 1ULL << uts[i].size_bits;
        uint64_t off = (uts[i].offset + 4095) & ~4095ULL;
        if (uts[i].size_bits < 18) continue;
        if (off + (uint64_t)NET_DMA_PAGES * 4096 > tot) continue;
        if (off < bestoff) { bestoff = off; best = i; }
    }
    if (best < 0) { plat_log("[net] BLOCKED no untyped fits %d-page DMA window\n", NET_DMA_PAGES); return -1; }
    word base = slot_alloc();
    if (!base) { plat_log("[net] BLOCKED no slot for DMA base\n"); return -1; }
    for (int k = 1; k < NET_DMA_PAGES; k++) {
        word s = slot_alloc();
        if (s != base + (word)k) { plat_log("[net] BLOCKED DMA slots not consecutive k=%d base=%lu got=%lu\n", k, base, s); return -1; }
    }
    word caps[1] = { ROOT_CNODE_CAP }; word out[4];
    word mrs[6] = { 8 /*Page*/, 12, 0, 0, base, NET_DMA_PAGES };
    int e = invoke(uts[best].cap, 1 /*UntypedRetype*/, mrs, 6, caps, 1, out);
    if (e) { plat_log("[net] BLOCKED DMA retype window err=%d untyped=%lu bits=%u off=%lu\n", e, uts[best].cap, uts[best].size_bits, bestoff); return -1; }
    uts[best].offset = (uint32_t)(bestoff + (uint64_t)NET_DMA_PAGES * 4096);
    uint64_t p0 = 0;
    for (int k = 0; k < NET_DMA_PAGES; k++) {
        e = invoke(base + (word)k, 41 /*X86PageGetAddress*/, 0, 0, 0, 0, out);
        uint64_t pa = out[0];
        if (e || (k && pa != p0 + (uint64_t)k * 4096)) {
            plat_log("[net] BLOCKED DMA GetAddress k=%d err=%d pa=%lx p0=%lx (label41 wrong or untyped noncontiguous)\n", k, e, pa, p0);
            return -1;
        }
        if (!k) p0 = pa;
    }
    for (int k = 0; k < NET_DMA_PAGES; k++) {
        uint64_t va = NET_DMA_VA + (uint64_t)k * 4096;
        int te = ensure_tables(&root_vspace_holder, va);
        if (te) { plat_log("[net] BLOCKED DMA ensure_tables k=%d err=%d\n", k, te); return -1; }
        word pcaps[1] = { ROOT_VSPACE_CAP };
        word pm[3] = { va, 15, 0 };
        e = invoke(base + (word)k, 39 /*Page_Map*/, pm, 3, pcaps, 1, out);
        if (e) { plat_log("[net] BLOCKED DMA Page_Map k=%d err=%d va=%lx\n", k, e, va); return -1; }
    }
    net_dma_va = (uint8_t *)(uintptr_t)NET_DMA_VA;
    net_dma_pa = p0;
    memset(net_dma_va, 0, (uint64_t)NET_DMA_PAGES * 4096);
    net_dma_ready = 1;
    plat_log("[net] DMA reserved pages=%d slots=[%lu,%lu) untyped_cap=%lu paddr0=0x%lx vaddr=0x%lx\n",
             NET_DMA_PAGES, base, base + NET_DMA_PAGES, uts[best].cap, p0, NET_DMA_VA);
    return 0;
}

static int net_ensure_dev(void)
{
    if (net_dev_state == 1) return 0;
    if (net_dev_state == -1) return -NET_E_ENODEV;
    plat_log("[net] init start (PCI scan + virtio-net legacy, polling)\n");
    /* FUSION (cycle1 -> cycle2): W3 already issued [0xcf8,0xcff] at boot;
     * issuing the identical range again fails err=9 (cycle1 log:
     * "[net] IOPort issue [cf8,cff] err=9 slot=5805" -> ENODEV for every
     * socket). Share the single PCI-config cap instead of re-issuing. */
    if (pci_ioport_cap) { net_pci_cap = pci_ioport_cap; plat_log("[net] reusing W3 pci ioport cap slot=%lu for PCI config\n", net_pci_cap); }
    else if (net_issue_ioport(0xCF8, 0xCFF, &net_pci_cap)) { net_dev_state = -1; return -NET_E_ENODEV; }
    uint32_t found_dev = 0xffffffffu, bar0 = 0, cmd = 0; int found = 0;
    for (uint32_t dev = 0; dev < 32; dev++) {
        uint32_t id = net_pci_read32(dev, 0);
        if ((id & 0xffffu) != 0x1af4u) continue;
        uint32_t device = (id >> 16) & 0xffffu;
        uint32_t bb0 = net_pci_read32(dev, 0x10);
        plat_log("[net] PCI %u:0 1af4:%x BAR0=0x%x cmd=0x%x\n", dev, device, bb0, net_pci_read32(dev, 0x04) & 0xffffu);
        if (device == 0x1000u && !found) { found = 1; found_dev = dev; bar0 = bb0; cmd = net_pci_read32(dev, 0x04); }
    }
    if (!found) { plat_log("[net] BLOCKED no virtio-net legacy 1af4:1000 on PCI bus\n"); net_dev_state = -1; return -NET_E_ENODEV; }
    net_bar_base = (uint16_t)(bar0 & ~3u);
    if (net_issue_ioport(net_bar_base, net_bar_base + 0xff, &net_bar_cap)) { net_dev_state = -1; return -NET_E_ENODEV; }
    net_pci_write32(found_dev, 0x04, cmd | 0x7u); /* IO + MEM + BUSMASTER */
    plat_log("[net] virtio-net dev=%u BAR0io=0x%x pci_cap=%lu bar_cap=%lu cmd_now=0x%x\n",
             found_dev, net_bar_base, net_pci_cap, net_bar_cap, net_pci_read32(found_dev, 0x04) & 0xffffu);
    if (!net_dma_ready) { plat_log("[net] BLOCKED DMA not reserved at boot (see reserve log)\n"); net_dev_state = -1; return -NET_E_ENODEV; }
    vnl_io_ops_t io = { .ctx = NULL, .in32 = bar_in32, .in16 = bar_in16, .in8 = bar_in8,
                        .out32 = bar_out32, .out16 = bar_out16, .out8 = bar_out8 };
    uint8_t mac[6];
    int vr = vnl_init(&net_vdev, &io, net_dma_va, net_dma_pa, (uint64_t)NET_DMA_PAGES * 4096, mac);
    plat_log("[net] LINK vnl_init=%d features=0x%x qnum_rx=%u qnum_tx=%u mac=%02x:%02x:%02x:%02x:%02x:%02x dma_needed=0x%x\n",
             vr, net_vdev.host_features, net_vdev.qnum_rx, net_vdev.qnum_tx,
             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5], (unsigned)vnl_dma_size_needed());
    if (vr) { net_dev_state = -1; return -NET_E_ENODEV; }
    memset(&net_cfg, 0, sizeof(net_cfg));
    net_cfg.ip = tcpip_parse_ipv4("10.0.2.15");
    net_cfg.netmask = tcpip_parse_ipv4("255.255.255.0");
    net_cfg.gateway = tcpip_parse_ipv4("10.0.2.2");
    net_cfg.dns = tcpip_parse_ipv4("10.0.2.3");
    memcpy(net_cfg.mac, mac, 6);
    tcpip_stack_init(&net_st, &net_cfg);
    tcpip_stack_init(&net_dns_st, &net_cfg);
    net_conn_init(&net_conn, &net_st, drv_tx, drv_rx, NULL);
    net_conn.idle_rounds = 3000;
    net_dev_state = 1;
    plat_log("[net] LINK ok ip=10.0.2.15 gw=10.0.2.2 dns=10.0.2.3\n");
    return 0;
}

static struct netsock *net_sock_get(int slot)
{ if (slot < 0 || slot >= NET_MAX_SOCK || !netsocks[slot].used) return 0; return &netsocks[slot]; }

int plat_net_sock_open(int type, int nonblock, int *slot_out)
{
    int slot = -1;
    for (int i = 0; i < NET_MAX_SOCK; i++) if (!netsocks[i].used) { slot = i; break; }
    if (slot < 0) return -NET_E_EMFILE;
    if (type == 1 && net_tcp_owner >= 0) {
        plat_log("[net] socket STREAM refused EMFILE (single TCP conn, owner=%d)\n", net_tcp_owner);
        return -NET_E_EMFILE;
    }
    int e = net_ensure_dev();
    if (e) return e;
    memset(&netsocks[slot], 0, sizeof(netsocks[slot]));
    netsocks[slot].used = 1; netsocks[slot].type = type; netsocks[slot].nonblock = nonblock;
    if (type == 1) net_tcp_owner = slot;
    *slot_out = slot;
    plat_log("[net] socket type=%d slot=%d nonblock=%d\n", type, slot, nonblock);
    return 0;
}

int plat_net_sock_release(int slot)
{
    struct netsock *s = net_sock_get(slot);
    if (!s) return 0;
    if (s->type == 1 && net_tcp_owner == slot) {
        if (s->connected) {
            plat_log("[net] release slot=%d closing TCP (was %s)\n", slot, net_conn_error(&net_conn));
            net_close(&net_conn);
        }
        net_tcp_owner = -1;
    }
    memset(s, 0, sizeof(*s));
    return 0;
}

int plat_net_bind(int slot, uint32_t ip, uint16_t port)
{
    struct netsock *s = net_sock_get(slot);
    if (!s) return -NET_E_NOTSOCK;
    s->lport = port;
    char b[20]; net_fmt_ip(ip, b, sizeof(b));
    plat_log("[net] bind slot=%d %s:%u\n", slot, b, port);
    return 0;
}

static int net_map_conn_err(const char *err, int is_connect)
{
    if (err && strstr(err, "arp")) return NET_E_HOSTUNREACH;
    if (err && strstr(err, "rst")) return is_connect ? NET_E_CONNREFUSED : NET_E_CONNRESET;
    return is_connect ? NET_E_TIMEDOUT : NET_E_TIMEDOUT;
}

int plat_net_connect(int slot, uint32_t ip, uint16_t port)
{
    struct netsock *s = net_sock_get(slot);
    if (!s) return -NET_E_NOTSOCK;
    char b[20]; net_fmt_ip(ip, b, sizeof(b));
    if (s->type == 2) { s->rip = ip; s->rport = port; s->has_remote = 1; plat_log("[net] connect DGRAM slot=%d -> %s:%u\n", slot, b, port); return 0; }
    if (s->connected) return -NET_E_EISCONN;
    int e = net_ensure_dev(); if (e) return e;
    /* fresh stack per connection: tcpip_min is single-socket, no reuse state.
     * W2 fix (boot2 diag): tcpip_stack_init resets next_ephemeral to 49152 and
     * tcpip_tcp_connect derives ISS=0x1000+local_port deterministically, so a
     * second connect to the same peer reuses the exact tuple+ISS of the first
     * and slirp treats the SYN as a retransmission of the TIME_WAIT conn.
     * Preserve/increment the ephemeral counter across stack reinits. */
    { uint16_t saved_eph = net_st.next_ephemeral;
      tcpip_stack_init(&net_st, &net_cfg);
      if (saved_eph >= 49152) net_st.next_ephemeral = saved_eph; }
    net_conn_init(&net_conn, &net_st, drv_tx, drv_rx, NULL);
    net_conn.idle_rounds = 3000;
    plat_log("[net] connect STREAM slot=%d -> %s:%u (ARP+SYN)\n", slot, b, port);
    int r = net_connect_tcp(&net_conn, ip, port);
    if (r == 0) {
        s->connected = 1; s->rip = ip; s->rport = port; s->has_remote = 1;
        s->rd_closed = s->wr_closed = 0;
        plat_log("[net] TCP ESTABLISHED slot=%d local_port=%u rx_frames=%u tx_frames=%u arp=%u gw_mac_known=%d\n",
                 slot, net_st.sock.local_port, net_st.rx_frames, net_st.tx_frames, net_st.rx_arp, net_st.gateway_mac_known);
        return 0;
    }
    int en = net_map_conn_err(net_conn_error(&net_conn), 1);
    plat_log("[net] connect FAIL slot=%d r=%d err=%s -> errno=%d stack=%s rx=%u arp=%u\n",
             slot, r, net_conn_error(&net_conn), -en, tcpip_last_error(&net_st), net_st.rx_frames, net_st.rx_arp);
    return -en;
}

/* DNS-over-UDP emulation: parse guest query, resolve with F5 dns_resolve_a
 * on the dedicated dns stack, queue a synthetic response datagram. */
static int net_dns_emu(struct netsock *s, const unsigned char *q, uint64_t len, uint32_t ip, uint16_t port)
{
    if (port != 53 || ip != net_cfg.dns) {
        plat_log("[net] DGRAM to non-DNS %lx:%u unsupported (DNS emu only)\n", (uint64_t)ip, port);
        return -NET_E_NOTSUPP;
    }
    if (len < 12) return -NET_E_INVAL;
    int qd = ((int)q[4] << 8) | q[5];
    if (qd < 1) return -NET_E_INVAL;
    char name[256]; int ni = 0; uint64_t off = 12;
    while (off < len && q[off]) {
        int ll = q[off++];
        if (ll > 63 || off + (uint64_t)ll > len || ni + ll + 1 >= (int)sizeof(name)) return -NET_E_INVAL;
        if (ni) name[ni++] = '.';
        for (int i = 0; i < ll; i++) name[ni++] = (char)q[off++];
    }
    name[ni] = 0;
    off++; /* NUL label */
    if (off + 4 > len) return -NET_E_INVAL;
    unsigned qtype = ((unsigned)q[off] << 8) | q[off + 1];
    uint64_t qend = off + 4;
    uint16_t id = (uint16_t)(((unsigned)q[0] << 8) | q[1]);
    plat_log("[net] DNS-EMU query id=0x%x name=%s qtype=%u -> resolving via F5\n", id, name, qtype);
    uint8_t *resp = s->dns_resp;
    memset(resp, 0, 64);
    resp[0] = q[0]; resp[1] = q[1];
    int an = 0; uint16_t flags = 0x8180;
    if (qtype == 1) {
        uint32_t addr = 0; dns_a_result_t dr;
        int ok = dns_resolve_a(&net_dns_st, name, net_cfg.dns, drv_tx, drv_rx, NULL, &addr, 3000, &dr);
        char b[20]; net_fmt_ip(addr, b, sizeof(b));
        plat_log("[net] DNS stage %s -> %s ok=%d rcode=%u err=%s\n", name, b, ok, dr.rcode, dr.error[0] ? dr.error : "-");
        if (!ok) { flags = 0x8183; }
        else {
            an = 1;
            memcpy(resp, q, qend);
            uint64_t a = qend;
            resp[a++] = 0xC0; resp[a++] = 0x0C;
            resp[a++] = 0; resp[a++] = 1; resp[a++] = 0; resp[a++] = 1;
            resp[a++] = 0; resp[a++] = 0; resp[a++] = 0; resp[a++] = 60;
            resp[a++] = 0; resp[a++] = 4;
            resp[a++] = (uint8_t)(addr >> 24); resp[a++] = (uint8_t)(addr >> 16);
            resp[a++] = (uint8_t)(addr >> 8); resp[a++] = (uint8_t)addr;
            resp[2] = (uint8_t)(flags >> 8); resp[3] = (uint8_t)flags;
            resp[6] = 0; resp[7] = 1;
            s->dns_len = (int)a;
            s->rip = ip; s->rport = port; s->has_remote = 1;
            return (int)len;
        }
    } else {
        plat_log("[net] DNS-EMU qtype=%u answered NODATA (an=0) so resolver falls back to A\n", qtype);
    }
    memcpy(resp, q, qend);
    resp[2] = (uint8_t)(flags >> 8); resp[3] = (uint8_t)flags;
    resp[6] = 0; resp[7] = 0;
    s->dns_len = (int)qend;
    s->rip = ip; s->rport = port; s->has_remote = 1;
    return (int)len;
}

int plat_net_sendto(int slot, const unsigned char *buf, uint64_t len,
                    uint32_t ip, uint16_t port, int has_dest, int nonblock)
{
    (void)nonblock;
    struct netsock *s = net_sock_get(slot);
    if (!s) return -NET_E_NOTSOCK;
    if (s->type == 2) {
        uint32_t dip = has_dest ? ip : s->rip;
        uint16_t dport = has_dest ? port : s->rport;
        if (!has_dest && !s->has_remote) return -89; /* EDESTADDRREQ */
        return net_dns_emu(s, buf, len, dip, dport);
    }
    if (s->wr_closed) return -NET_E_PIPE;
    if (!s->connected) {
        if (!has_dest) return -NET_E_NOTCONN;
        int e = plat_net_connect(slot, ip, port);
        if (e) return e;
    } else if (has_dest && (ip != s->rip || port != s->rport)) {
        return -NET_E_EISCONN;
    }
    if (len == 0) return 0;
    int r = net_send_all(&net_conn, buf, (size_t)len);
    if (r < 0) {
        int en = net_map_conn_err(net_conn_error(&net_conn), 0);
        plat_log("[net] send FAIL slot=%d len=%lu r=%d err=%s -> errno=%d\n", slot, len, r, net_conn_error(&net_conn), -en);
        return -en;
    }
    plat_log("[net] send slot=%d len=%lu ok\n", slot, len);
    return (int)len;
}

int plat_net_recvfrom(int slot, unsigned char *buf, uint64_t len, int nonblock,
                      uint32_t *src_ip, uint16_t *src_port)
{
    struct netsock *s = net_sock_get(slot);
    if (!s) return -NET_E_NOTSOCK;
    if (s->type == 2) {
        if (s->dns_len <= 0) return -NET_E_AGAIN;
        uint64_t n = len < (uint64_t)s->dns_len ? len : (uint64_t)s->dns_len;
        memcpy(buf, s->dns_resp, n);
        s->dns_len = 0;
        if (src_ip) *src_ip = s->rip;
        if (src_port) *src_port = s->rport;
        plat_log("[net] recvfrom DGRAM slot=%d n=%lu\n", slot, n);
        return (int)n;
    }
    if (s->rd_closed) return 0;
    if (len == 0) return 0;
    int r = net_recv(&net_conn, buf, (size_t)len);
    if (r >= 0) {
        plat_log("[net] recv slot=%d n=%d (eof=%d fin=%d)\n", slot, r, r == 0, net_st.sock.fin_received);
        if (src_ip) *src_ip = s->rip;
        if (src_port) *src_port = s->rport;
        return r;
    }
    if (r == -1) { plat_log("[net] recv RST slot=%d err=%s\n", slot, net_conn_error(&net_conn)); return -NET_E_CONNRESET; }
    plat_log("[net] recv timeout slot=%d nonblock=%d err=%s\n", slot, nonblock, net_conn_error(&net_conn));
    return nonblock ? -NET_E_AGAIN : -NET_E_TIMEDOUT;
}

int plat_net_shutdown(int slot, int how)
{
    struct netsock *s = net_sock_get(slot);
    if (!s) return -NET_E_NOTSOCK;
    plat_log("[net] shutdown slot=%d how=%d connected=%d\n", slot, how, s->connected);
    if (how == 0) { s->rd_closed = 1; return 0; }
    if (s->type == 1 && s->connected && !s->wr_closed) {
        uint8_t frame[TCPIP_FRAME_MAX];
        size_t flen = tcpip_tcp_close(&net_st, frame, sizeof(frame));
        if (flen) drv_tx(frame, flen, NULL);
        plat_log("[net] shutdown WR FIN sent flen=%u state=%s\n", (unsigned)flen, tcpip_tcp_state_name(net_st.sock.state));
    }
    if (how == 1) s->wr_closed = 1;
    if (how == 2) { s->wr_closed = 1; s->rd_closed = 1; }
    return 0;
}

int plat_net_poll(int slot, int *readable, int *writable, int *hup)
{
    struct netsock *s = net_sock_get(slot);
    *readable = *writable = *hup = 0;
    if (!s) return -NET_E_NOTSOCK;
    if (s->type == 2) { *readable = s->dns_len > 0; *writable = 1; return 0; }
    if (net_tcp_owner == slot && s->connected) {
        net_pump_once(&net_conn);
        net_pump_once(&net_conn);
        *readable = net_poll_readable(&net_conn) && !s->rd_closed;
        *hup = net_st.sock.fin_received && !tcpip_tcp_has_data(&net_st);
        *writable = !s->wr_closed && net_st.sock.tx_len == 0 &&
                    (net_st.sock.state == TCPIP_TCP_ESTABLISHED || net_st.sock.state == TCPIP_TCP_FIN_WAIT);
    }
    return 0;
}

int plat_net_getpeer(int slot, uint32_t *ip, uint16_t *port)
{
    struct netsock *s = net_sock_get(slot);
    if (!s) return -NET_E_NOTSOCK;
    if (!s->has_remote && !s->connected) return -NET_E_NOTCONN;
    *ip = s->rip; *port = s->rport;
    return 0;
}
int plat_net_getsockname(int slot, uint32_t *ip, uint16_t *port)
{
    struct netsock *s = net_sock_get(slot);
    if (!s) return -NET_E_NOTSOCK;
    *ip = net_dev_state == 1 ? net_cfg.ip : 0;
    *port = s->lport ? s->lport : (s->connected ? net_st.sock.local_port : 0);
    return 0;
}

/* ---- W2 TLS: F5 tls_client (OpenSSL mem-BIO) over the same net_conn ---- *
 * Exposed to the guest only through the private dispatcher syscall 9999
 * (see syscall_core.c): the guest passes ip/port/sni/path and gets the
 * decrypted HTTP body back. Chain + hostname verification is enforced
 * (verify_peer=true, embedded self-signed CA generated for this test).
 * ENTROPY WARNING: the freestanding OpenSSL stubs derive randomness from
 * rdtsc+xorshift (F5 documented demo entropy) and time is a fixed build
 * timestamp. Handshakes complete, but this must NEVER protect real keys. */
#if defined(W2_WITH_TLS) && W2_WITH_TLS
void f5_tls_debug(const char *s) { plat_log("[net-TLS] %s\n", s); }

/* TLS-UNLOCK (002): no wrfsbase, no fake TCB. The W2 code executed
 * wrfsbase here to install a fake TCB page for OpenSSL's stack canary
 * (%fs:0x28), but the pristine first-build kernel has FSGSBASE_INST
 * disabled (CR4.FSGSBASE off), so wrfsbase raises #UD and kills the
 * rootserver. The fix removes the %fs dependency at the source: our own
 * objects are built -fno-stack-protector (base CFLAGS) and libssl/
 * libcrypto are rebuilt from OpenSSL 3.0.13 with -fno-stack-protector
 * (see 002 patch / run_qemu_tlsunlock.sh). The linked root-task contains
 * no %fs:0x28 accesses and no *fsbase instructions at all (objdump).
 * The handshake itself is unchanged: real OpenSSL verify_peer against
 * the embedded CA. */
static int f5_setup_fake_tls(void)
{
    plat_log("[net] TLS no-wrfsbase: OpenSSL built -fno-stack-protector, fs_base unused\n");
    return 0;
}

int plat_net_tls_http_get(uint32_t ip, uint16_t port, const char *sni, const char *path,
                          char *out, uint64_t cap, int *status_out, int *blen_out)
{
    char b[20]; net_fmt_ip(ip, b, sizeof(b));
    *status_out = 0; *blen_out = 0;
    if (out && cap) out[0] = 0;
    if (net_tcp_owner >= 0) {
        plat_log("[net] TLS refused EBUSY: guest TCP socket slot=%d owns the single connection\n", net_tcp_owner);
        return -16; /* EBUSY */
    }
    if (f5_setup_fake_tls()) return -95; /* EOPNOTSUPP */
    int e = net_ensure_dev(); if (e) return e;
    { uint16_t saved_eph = net_st.next_ephemeral;
      tcpip_stack_init(&net_st, &net_cfg);
      if (saved_eph >= 49152) net_st.next_ephemeral = saved_eph; }
    net_conn_init(&net_conn, &net_st, drv_tx, drv_rx, NULL);
    net_conn.idle_rounds = 3000;
    plat_log("[net] TLS tcp connect -> %s:%u sni=%s path=%s (verify=on)\n", b, port, sni, path);
    int r = net_connect_tcp(&net_conn, ip, port);
    if (r) {
        int en = net_map_conn_err(net_conn_error(&net_conn), 1);
        plat_log("[net] TLS tcp connect FAIL r=%d err=%s errno=%d\n", r, net_conn_error(&net_conn), -en);
        return -en;
    }
    plat_log("[net] TLS TCP ESTABLISHED local_port=%u, calling tls_http_get (OpenSSL handshake)\n", net_st.sock.local_port);
    char err[256]; size_t blen = 0;
    int st = tls_http_get(&net_conn, sni, f5_tls_ca_pem, f5_tls_ca_pem_len, true,
                          sni, path, out, (size_t)cap, &blen, err, sizeof(err));
    plat_log("[net] TLS result status=%d blen=%u err=%s\n", st, (unsigned)blen, err[0] ? err : "-");
    { extern size_t f5_arena_hw(void); extern size_t f5_arena_size(void); extern int f5_arena_fail(void);
      plat_log("[net] TLS arena hw=%lu size=%lu fails=%d\n", (unsigned long)f5_arena_hw(),
               (unsigned long)f5_arena_size(), f5_arena_fail()); }
    slot_report("after-tls-handshake");
    net_close(&net_conn);
    if (st <= 0) return -5; /* EIO; exact OpenSSL error is in the log line above */
    *status_out = st; *blen_out = (int)blen;
    return 0;
}
#else
int plat_net_tls_http_get(uint32_t ip, uint16_t port, const char *sni, const char *path,
                          char *out, uint64_t cap, int *status_out, int *blen_out)
{ (void)ip; (void)port; (void)sni; (void)path; (void)out; (void)cap; *status_out = 0; *blen_out = 0; return -38; }
#endif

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
    slot_report("after-spawn-objects");
    return 0;
}
static void proc_teardown_objects(struct proc *p)
{
    LOG("[slots] teardown pid=%d npages=%d nptcache=%d\n", p->pid, p->npages, p->nptcache);
    /* suspend then delete caps; pages first */
    { word out[4]; invoke(p->tcb_cap, 11 /*TCBSuspend*/, 0, 0, 0, 0, out); }
    for (int i = p->npages - 1; i >= 0; i--) vm_unmap_page(p, p->pages[i].va);
    for (int i = 0; i < p->nptcache; i++) if (p->ptcache[i].used) delete_cap(p->ptcache[i].cap);
    /* fault_ep_cap is a slot in the child's own cnode (revoked with it) */
    if (p->tcb_cap) delete_cap(p->tcb_cap);
    if (p->cnode_cap) delete_cap(p->cnode_cap);
    if (p->pml4_cap) delete_cap(p->pml4_cap);
    p->used = 0;
    slot_report("after-teardown");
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

/* ---------- W3 graphics driver (userspace, root task) ---------- */
/* seL4 x86 invocation labels (verified vs libsel4 invocation.h of the
 * Microkit SDK 2.4.0 board headers; F2 already used 39/40/44/45/48):
 *   PageMap=39 PageUnmap=40 PageGetAddress=41 ASIDPoolAssign=43
 *   IOPortControlIssue=44 IOPortIn8=45 In16=46 In32=47 Out8=48 Out16=49 Out32=50 */
static word pci_ioport_cap, vbe_ioport_cap, ps2_ioport_cap;
static int gfx_mode_w = 1024, gfx_mode_h = 768;
#define GFX_LFB_VA 0x9000000000ULL
#define GFX_MAX_LFB_PAGES 1024
static word gfx_lfb_caps[GFX_MAX_LFB_PAGES];
static volatile uint32_t *gfx_lfb;
static int gfx_lfb_mapped;
static int ut_is_offset_semantics = -1; /* learned by RAM probe below */

static int io_in8c(word cap, int port, int *val)
{
    word mrs[1] = { (word)port }; word out[4];
    int e = invoke(cap, 45, mrs, 1, 0, 0, out);
    if (e) return e;
    *val = (int)(out[0] & 0xff);
    return 0;
}
static int io_out8c(word cap, int port, int val)
{
    word mrs[2] = { (word)port, (word)val };
    return invoke(cap, 48, mrs, 2, 0, 0, 0);
}
static int io_in16c(word cap, int port, uint32_t *val)
{
    word mrs[1] = { (word)port }; word out[4];
    int e = invoke(cap, 46, mrs, 1, 0, 0, out);
    if (e) return e;
    *val = (uint32_t)(out[0] & 0xffff);
    return 0;
}
static int io_out16c(word cap, int port, uint32_t val)
{
    word mrs[2] = { (word)port, (word)val };
    return invoke(cap, 49, mrs, 2, 0, 0, 0);
}
static int io_in32c(word cap, int port, uint32_t *val)
{
    word mrs[1] = { (word)port }; word out[4];
    int e = invoke(cap, 47, mrs, 1, 0, 0, out);
    if (e) return e;
    *val = (uint32_t)out[0];
    return 0;
}
static int io_out32c(word cap, int port, uint32_t val)
{
    word mrs[2] = { (word)port, (word)val };
    return invoke(cap, 50, mrs, 2, 0, 0, 0);
}
static int issue_ioport_range(word start, word end, word *cap_out, const char *name)
{
    word slot = slot_alloc();
    word caps[1] = { ROOT_CNODE_CAP };
    word mrs[4] = { start, end, slot, 64 };
    word out[4];
    int e = invoke(IOPORT_CONTROL_CAP, 44, mrs, 4, caps, 1, out);
    LOG("[gfx] IOPort issue %s [%lx,%lx] slot=%lu err=%d\n", name, start, end, slot, e);
    if (e == 0 && cap_out) *cap_out = slot;
    return e;
}
static int page_get_addr(word cap, uint64_t *out)
{
    word o[4];
    int e = invoke(cap, 41 /*PageGetAddress*/, 0, 0, 0, 0, o);
    if (e == 0 && out) *out = o[0];
    return e;
}
/* Retype one object from a specific untyped; mr4 is passed as MR4 verbatim.
 * F2's alloc_object passes the destination slot there (depth-0 root cnode). */
static int retype_from_ut(word utcap, word type, word size_bits, word mr4, word *slot_out)
{
    (void)mr4; /* sequential semantics: MR4 is the destination slot itself
                  (the slot allocated just below; caller passes 0) */
    word slot = slot_alloc();
    if (!slot) return -100;
    word mrs[6] = { type, size_bits, 0, 0, slot, 1 };
    word rootc = ROOT_CNODE_CAP;
    int e = invoke(utcap, 1 /*Retype*/, mrs, 6, &rootc, 1, 0);
    if (e) { slot_free(slot); return e; }
    *slot_out = slot;
    return 0;
}
/* Learn Retype MR4 semantics on RAM (safe): retype a Page from an unused
 * RAM untyped with MR4 = destslot+5. GetAddress tells whether MR4 also
 * selects the offset inside the untyped (paddr=base+5*4096) or whether
 * allocation is purely sequential from the watermark (paddr=base). */
static int gfx_learn_retype_semantics(void)
{
    for (int i = 0; i < nuts; i++) {
        if (uts[i].is_device || uts[i].offset != 0 || uts[i].size_bits < 16) continue;
        /* Reserve probe_slot..probe_slot+5 in the allocator (cycle-1 bug:
         * the dest-slot+5 cap collided with the monotonic slot cursor, and
         * the freed slot was later re-handed-out by slot_alloc()). */
        word probe_slot = slot_alloc();
        if (!probe_slot) return -1;
        for (int k = 0; k < 5; k++) (void)slot_alloc();
        word mr4 = probe_slot + 5;
        word mrs[6] = { 8 /*Page*/, 12, 0, 0, mr4, 1 };
        word rootc = ROOT_CNODE_CAP;
        int e = invoke(uts[i].cap, 1, mrs, 6, &rootc, 1, 0);
        if (e) {
            LOG("[gfx] retype-semantics probe ut=%d base=%lx invoke err=%d (mr4=%lu)\n", i, uts[i].paddr, e, mr4);
            return e;
        }
        uint64_t pa = 0;
        int ge = page_get_addr(mr4, &pa);
        LOG("[gfx] retype-semantics ut=%d base=%lx mr4=%lu GetAddress err=%d paddr=%lx (base+5000=%lx)\n",
            i, uts[i].paddr, mr4, ge, pa, uts[i].paddr + 5 * 4096ULL);
        if (ge == 0 && pa == uts[i].paddr + 5 * 4096ULL) ut_is_offset_semantics = 1;
        else if (ge == 0 && pa == uts[i].paddr) ut_is_offset_semantics = 0;
        /* mirror kernel watermark for later alloc_object() users of this ut.
         * The probe cap itself is leaked (never deleted) so its slot can
         * never be re-handed-out while occupied. */
        uts[i].offset = (ut_is_offset_semantics == 1) ? 6ULL * 4096 : 4096;
        LOG("[gfx] retype MR4 semantics: %s (probe cap leaked)\n",
            ut_is_offset_semantics == 1 ? "untyped-offset" : ut_is_offset_semantics == 0 ? "dest-slot/sequential" : "INCONCLUSIVE (GetAddress failed?)");
        return 0;
    }
    LOG("[gfx] retype-semantics: no unused RAM untyped >=64K found\n");
    return -1;
}
/* Advance a device untyped's watermark to target_pa by retyping (and
 * leaking) HugePage/LargePage/Page chunks. Only used when MR4 is a plain
 * destination-slot parameter (sequential semantics). Returns 0 on hit. */
static int gfx_skip_device_ut_to(int utidx, uint64_t target_pa)
{
    uint64_t base = uts[utidx].paddr;
    uint64_t utsize = 1ULL << uts[utidx].size_bits;
    uint64_t cur_off = uts[utidx].offset;
    int iter = 0;
    while (base + cur_off < target_pa) {
        if (++iter > 4000) { LOG("[gfx] skip: too many chunks ut=%d\n", utidx); return -1; }
        uint64_t remain = target_pa - (base + cur_off);
        /* Largest pow2 chunk that is aligned at cur_off and <= remain.
         * One Untyped-object retype (type 0) of that size advances the
         * watermark by the whole chunk in a single slot (cycle-1 used
         * repeated 2M LargePages and hit a slot collision at chunk 6;
         * that allocator bug is fixed in the probe, and Untyped chunks
         * make the skip O(log) caps regardless). */
        uint64_t chunk = (cur_off == 0) ? utsize : (cur_off & (~cur_off + 1ULL));
        while (chunk > remain) chunk >>= 1;
        if (chunk < 4096) chunk = 4096;
        if (cur_off + chunk > utsize) { LOG("[gfx] skip: chunk overflow ut=%d off=%lx chunk=%lx utsize=%lx\n", utidx, cur_off, chunk, utsize); return -1; }
        word bits = 12;
        while ((1ULL << bits) < chunk) bits++;
        word type = 0; /* Untyped */
        word slot = 0;
        {
            word s = slot_alloc();
            if (!s) { LOG("[gfx] skip: no slot\n"); return -1; }
            word mrs[6] = { type, bits, 0, 0, s, 1 };
            word rootc = ROOT_CNODE_CAP;
            int e = invoke(uts[utidx].cap, 1, mrs, 6, &rootc, 1, 0);
            if (e) {
                /* fallback: single Page chunk for this iteration */
                LOG("[gfx] skip untyped-retype err=%d bits=%lu cur_off=%lx remain=%lx; falling back to Page chunk\n", e, bits, cur_off, remain);
                type = 8; bits = 12; chunk = 4096;
                mrs[0] = type; mrs[1] = bits;
                e = invoke(uts[utidx].cap, 1, mrs, 6, &rootc, 1, 0);
                if (e) { slot_free(s); LOG("[gfx] skip fallback Page retype err=%d cur_off=%lx\n", e, cur_off); return e; }
            }
            slot = s;
            LOG("[gfx] skip chunk type=%lu bits=%lu slot=%lu cur_off=%lx -> %lx (target off=%lx)\n",
                type, bits, slot, cur_off, cur_off + chunk, target_pa - base);
        }
        cur_off += chunk;
        uts[utidx].offset = cur_off;
    }
    return (base + cur_off == target_pa) ? 0 : -2;
}
/* Allocate one 4K Page frame whose physical address is exactly pa, from the
 * device untyped containing pa. Verified with PageGetAddress before use. */
static int gfx_alloc_device_page_at(uint64_t pa, word *slot_out)
{
    if (pa & 4095) return -1;
    for (int i = 0; i < nuts; i++) {
        if (!uts[i].is_device) continue;
        uint64_t base = uts[i].paddr;
        uint64_t utsize = 1ULL << uts[i].size_bits;
        if (pa < base || pa >= base + utsize) continue;
        LOG("[gfx] devpage pa=%lx in device ut=%d base=%lx bits=%d off=%lx semantics=%d\n",
            pa, i, base, uts[i].size_bits, uts[i].offset, ut_is_offset_semantics);
        word slot = 0;
        int e;
        if (ut_is_offset_semantics == 1) {
            /* MR4 selects offset in untyped (and, with nodeIndex=0, the dest
             * slot too): cap lands at slot index = page offset. */
            word mr4 = (word)((pa - base) / 4096);
            word mrs[6] = { 8, 12, 0, 0, mr4, 1 };
            word rootc = ROOT_CNODE_CAP;
            e = invoke(uts[i].cap, 1, mrs, 6, &rootc, 1, 0);
            if (e) { LOG("[gfx] devpage offset-retype err=%d mr4=%lu\n", e, mr4); return e; }
            slot = mr4;
            uts[i].offset = (pa - base) + 4096;
        } else {
            e = gfx_skip_device_ut_to(i, pa);
            if (e) { LOG("[gfx] devpage skip-to failed err=%d\n", e); return e; }
            e = retype_from_ut(uts[i].cap, 8, 12, 0, &slot);
            if (e) { LOG("[gfx] devpage sequential retype err=%d\n", e); return e; }
            uts[i].offset += 4096;
        }
        uint64_t got = 0;
        int ge = page_get_addr(slot, &got);
        LOG("[gfx] devpage slot=%lu GetAddress err=%d paddr=%lx want=%lx %s\n", slot, ge, got, pa, (ge == 0 && got == pa) ? "EXACT" : "MISMATCH");
        if (ge || got != pa) { delete_cap(slot); return -78; }
        *slot_out = slot;
        return 0;
    }
    LOG("[gfx] devpage pa=%lx: no device untyped contains it\n", pa);
    return -79;
}
/* PCI config via mechanism #1 on pci_ioport_cap. */
static uint32_t pci_rd32(int dev, int fn, int reg)
{
    uint32_t addr = 0x80000000u | ((uint32_t)dev << 11) | ((uint32_t)fn << 8) | (uint32_t)(reg & 0xfc);
    uint32_t v = 0xffffffffu;
    if (io_out32c(pci_ioport_cap, 0xcf8, addr)) return v;
    io_in32c(pci_ioport_cap, 0xcfc, &v);
    return v;
}
static void pci_wr32(int dev, int fn, int reg, uint32_t val)
{
    uint32_t addr = 0x80000000u | ((uint32_t)dev << 11) | ((uint32_t)fn << 8) | (uint32_t)(reg & 0xfc);
    io_out32c(pci_ioport_cap, 0xcf8, addr);
    io_out32c(pci_ioport_cap, 0xcfc, val);
}
static uint32_t pci_rd8(int dev, int fn, int reg)
{
    return (pci_rd32(dev, fn, reg & ~3) >> ((reg & 3) * 8)) & 0xff;
}
static void vbe_wr(uint16_t idx, uint16_t val)
{
    io_out16c(vbe_ioport_cap, 0x1ce, idx);
    io_out16c(vbe_ioport_cap, 0x1cf, val);
}
static uint16_t vbe_rd(uint16_t idx)
{
    uint32_t v = 0;
    io_out16c(vbe_ioport_cap, 0x1ce, idx);
    io_in16c(vbe_ioport_cap, 0x1cf, &v);
    return (uint16_t)v;
}
#define VBE_ID 0
#define VBE_XRES 1
#define VBE_YRES 2
#define VBE_BPP 3
#define VBE_ENABLE 4
#define VBE_BANK 5
#define VBE_VW 6
#define VBE_VH 7
static int gfx_map_device_range(uint64_t pa, uint64_t bytes, uint64_t va_base)
{
    int npages = (int)((bytes + 4095) / 4096);
    if (npages > GFX_MAX_LFB_PAGES) return -1;
    for (int i = 0; i < npages; i++) {
        word slot = 0;
        int e = gfx_alloc_device_page_at(pa + (uint64_t)i * 4096, &slot);
        if (e) { LOG("[gfx] map_range page %d failed err=%d\n", i, e); return e; }
        gfx_lfb_caps[i] = slot;
        uint64_t va = va_base + (uint64_t)i * 4096;
        e = ensure_tables(&root_vspace_holder, va);
        if (e) { LOG("[gfx] map_range ensure_tables page %d err=%d\n", i, e); return e; }
        word caps[1] = { ROOT_VSPACE_CAP };
        word out[4];
        word mrs[3] = { va, 15 /*AllRights*/, 2 /*CacheDisabled*/ };
        e = invoke(slot, 39 /*PageMap*/, mrs, 3, caps, 1, out);
        if (e) {
            LOG("[gfx] map_range PageMap attr=2 page %d err=%d, retry attr=0\n", i, e);
            mrs[2] = 0;
            e = invoke(slot, 39, mrs, 3, caps, 1, out);
            if (e) { LOG("[gfx] map_range PageMap attr=0 page %d err=%d\n", i, e); return e; }
        }
    }
    if (va_base == GFX_LFB_VA) {
        gfx_lfb = (volatile uint32_t *)(uintptr_t)va_base;
        gfx_lfb_mapped = npages;
    }
    LOG("[gfx] mapped device range pa=%lx bytes=%lu at va=%lx pages=%d\n", pa, bytes, va_base, npages);
    return 0;
}
static void gfx_fill_test_pattern(void)
{
    if (!gfx_lfb_mapped) return;
    for (uint32_t y = 0; y < (uint32_t)gfx_mode_h; y++) {
        uint32_t gg = y * 0x80u / (uint32_t)gfx_mode_h;
        for (uint32_t x = 0; x < (uint32_t)gfx_mode_w; x++) {
            uint32_t c = 0x00101830u + (gg << 8);
            if (x < 4 || y < 4 || x >= (uint32_t)gfx_mode_w - 4 || y >= (uint32_t)gfx_mode_h - 4) c = 0x00F0F0F0u;
            if (x >= 40 && x < 240 && y >= 40 && y < 140) c = 0x00FF00FFu; /* magenta block */
            gfx_lfb[(size_t)y * gfx_mode_w + x] = c;
        }
    }
    LOG("[gfx] test pattern written to LFB %dx%d (%d pages)\n", gfx_mode_w, gfx_mode_h, gfx_lfb_mapped);
}
/* ---------- virtio-gpu PCI (modern), userspace driver ---------- */
/* Spec offsets verified against the host <linux/virtio_pci.h>:
 * common cfg: feature_select@0 feature@4 guest_feature_select@8
 * guest_feature@12 msix_config@16 num_queues@18 status@20 gen@21
 * queue_select@22 queue_size@24 queue_msix@26 queue_enable@28
 * queue_notify_off@30 queue_desc@32 queue_avail@40 queue_used@48.
 * virtio_pci_cap: vndr@0 next@1 len@2 type@3 bar@4 id@5 pad@6 offset@8
 * length@12; notify cap adds notify_off_multiplier@16. */
/* VA layout (root vspace) must not overlap the Bochs LFB window at
 * GFX_LFB_VA 0x9000000000..+3MB -- cycle-6 mapped Bochs after virtio and
 * clobbered the virtio BAR/DMA mappings that sat inside that range. */
#define VG_BAR_VA   0x9000400000ULL
#define VG_DMA_VA   0x9000500000ULL /* desc page +0, avail +0x1000, used +0x2000 */
#define VG_CMD_VA   0x9000600000ULL
#define VG_RESP_VA  0x9000700000ULL
#define VG_BACKING_VA 0x9100000000ULL
#define VG_NQ 32
#define VG_BACKING_PAGES 768 /* 1024*768*4 / 4096 */
static volatile unsigned char *vg_common;
static volatile unsigned char *vg_notify_base;
static uint32_t vg_notify_mult;
static uint16_t vg_qnotify_off;
static int vg_ready;
static uint64_t vg_desc_pa, vg_avail_pa, vg_used_pa, vg_cmd_pa, vg_resp_pa;
static word vg_slots[6];
static uint64_t vg_backing_pa[VG_BACKING_PAGES];
static word vg_backing_slots[VG_BACKING_PAGES];
static uint16_t vg_avail_idx;
static void vg_w32(volatile unsigned char *b, int off, uint32_t v) { *(volatile uint32_t *)(b + off) = v; }
static uint32_t vg_r32(volatile unsigned char *b, int off) { return *(volatile uint32_t *)(b + off); }
static void vg_w16(volatile unsigned char *b, int off, uint16_t v) { *(volatile uint16_t *)(b + off) = v; }
static uint16_t vg_r16(volatile unsigned char *b, int off) { return *(volatile uint16_t *)(b + off); }
static void vg_w8(volatile unsigned char *b, int off, uint8_t v) { *(volatile uint8_t *)(b + off) = v; }
static uint8_t vg_r8(volatile unsigned char *b, int off) { return *(volatile uint8_t *)(b + off); }
static int vg_map_ram_page(uint64_t va, word *slot_out, uint64_t *pa_out)
{
    word slot = 0;
    int e = alloc_object(8 /*Page*/, 12, &slot);
    if (e) { LOG("[vgpu] alloc RAM page err=%d va=%lx\n", e, va); return e; }
    uint64_t pa = 0;
    e = page_get_addr(slot, &pa);
    if (e) { LOG("[vgpu] GetAddress err=%d slot=%lu\n", e, slot); return e; }
    e = ensure_tables(&root_vspace_holder, va);
    if (e) { LOG("[vgpu] ensure_tables err=%d va=%lx\n", e, va); return e; }
    word caps[1] = { ROOT_VSPACE_CAP };
    word mrs[3] = { va, 15, 0 };
    word out[4];
    e = invoke(slot, 39 /*PageMap*/, mrs, 3, caps, 1, out);
    if (e) { LOG("[vgpu] PageMap RAM err=%d va=%lx pa=%lx\n", e, va, pa); return e; }
    if (slot_out) *slot_out = slot;
    if (pa_out) *pa_out = pa;
    return 0;
}
static void vg_zero_page(uint64_t va)
{
    volatile unsigned char *p = (volatile unsigned char *)(uintptr_t)va;
    for (int i = 0; i < 4096; i++) p[i] = 0;
}
/* Submit one synchronous controlq command (2 descs: cmd in, resp out).
 * Returns response type (u32 at resp+0) or negative error. */
static int vg_submit(uint32_t cmdlen, uint32_t resplen)
{
    volatile unsigned char *desc = (volatile unsigned char *)(uintptr_t)VG_DMA_VA;
    volatile unsigned char *avail = (volatile unsigned char *)(uintptr_t)(VG_DMA_VA + 0x1000);
    volatile unsigned char *used = (volatile unsigned char *)(uintptr_t)(VG_DMA_VA + 0x2000);
    /* Synchronous single-outstanding submit: always desc 0 (cmd, device
     * readable) -> desc 1 (resp, device writable). The avail ring entry
     * therefore always holds descriptor index 0; the ring position cycles
     * modulo VG_NQ. Safe because we poll used-idx before reusing desc 0/1. */
    volatile unsigned char *d0 = desc + 0;
    volatile unsigned char *d1 = desc + 16;
    /* vring desc layout: addr@0 len@8 flags(u16)@12 next(u16)@14.
     * Cycle-3 bug: wrote flags+next as one u32 (=1) making next=0. */
    *(volatile uint64_t *)(d0 + 0) = vg_cmd_pa;
    *(volatile uint32_t *)(d0 + 8) = cmdlen;
    *(volatile uint16_t *)(d0 + 12) = 1; /* NEXT */
    *(volatile uint16_t *)(d0 + 14) = 1;
    *(volatile uint64_t *)(d1 + 0) = vg_resp_pa;
    *(volatile uint32_t *)(d1 + 8) = resplen;
    *(volatile uint16_t *)(d1 + 12) = 2; /* WRITE (VRING_DESC_F_WRITE=2, NEXT=1) */
    *(volatile uint16_t *)(d1 + 14) = 0;
    /* avail ring: flags(0), idx, ring[], used_event */
    vg_w16(avail, 0, 0);
    *(volatile uint16_t *)(avail + 4 + (size_t)(vg_avail_idx % VG_NQ) * 2) = 0;
    __asm__ volatile("" ::: "memory");
    vg_avail_idx++;
    vg_w16(avail, 2, vg_avail_idx);
    __asm__ volatile("" ::: "memory");
    /* notify queue 0 */
    uint64_t noff = (uint64_t)vg_qnotify_off * (vg_notify_mult ? vg_notify_mult : 1);
    *(volatile uint16_t *)(vg_notify_base + noff) = 0;
    /* poll used idx */
    uint16_t want = vg_avail_idx;
    for (long spin = 0; spin < 5000000L; spin++) {
        uint16_t uidx = *(volatile uint16_t *)(used + 2);
        if (uidx == want) {
            uint32_t rt = vg_r32((volatile unsigned char *)(uintptr_t)VG_RESP_VA, 0);
            return (int)rt;
        }
        if ((spin & 0x3fff) == 0) plat_yield();
    }
    LOG("[vgpu] submit TIMEOUT cmdlen=%u want_used=%u used=%u status=%02x\n",
        cmdlen, want, *(volatile uint16_t *)(used + 2), vg_r8(vg_common, 20));
    return -1;
}
static void vg_put_hdr(volatile unsigned char *cmd, uint32_t type)
{
    for (int i = 0; i < 64; i++) cmd[i] = 0;
    *(volatile uint32_t *)(cmd + 0) = type;
    *(volatile uint32_t *)(cmd + 4) = 0;  /* flags (NO_INTERRUPT not set: we poll) */
    *(volatile uint64_t *)(cmd + 8) = 0;  /* fence_id */
    *(volatile uint32_t *)(cmd + 16) = 0; /* ctx_id */
}
static int vg_cmd_ok(const char *what, uint32_t type, uint32_t cmdlen, uint32_t resplen)
{
    int rt = vg_submit(cmdlen, resplen);
    LOG("[vgpu] %s resp=%04x (want 1100)\n", what, rt);
    return rt == 0x1100 ? 0 : -1;
}
static int vg_try_init(int dev, int fn, uint32_t bars_raw[6])
{
    /* parse caps: find COMMON / NOTIFY */
    int common_bar = -1, notify_bar = -1;
    uint32_t common_off = 0, notify_off = 0, common_len = 0, notify_len = 0;
    uint32_t mult = 1;
    int off = (int)(pci_rd32(dev, fn, 0x34) & 0xff);
    for (int i = 0; i < 24 && off >= 0x40; i++) {
        uint32_t w0 = pci_rd32(dev, fn, off);
        int vndr = w0 & 0xff, next = (w0 >> 8) & 0xff, type = (w0 >> 24) & 0xff;
        uint32_t w1 = pci_rd32(dev, fn, off + 4);
        int bar = w1 & 0xff;
        uint32_t coff = pci_rd32(dev, fn, off + 8);
        uint32_t clen = pci_rd32(dev, fn, off + 12);
        if (vndr == 9 && type == 1) { common_bar = bar; common_off = coff; common_len = clen; }
        if (vndr == 9 && type == 2) { notify_bar = bar; notify_off = coff; notify_len = clen; mult = pci_rd32(dev, fn, off + 16); }
        LOG("[vgpu] cap off=%02x vndr=%d type=%d bar=%d offset=%08x len=%08x\n", off, vndr, type, bar, coff, clen);
        if (!next) break;
        off = next;
    }
    if (common_bar < 0 || notify_bar < 0) { LOG("[vgpu] no COMMON/NOTIFY cap (common_bar=%d notify_bar=%d)\n", common_bar, notify_bar); return -1; }
    uint64_t bar_base = bars_raw[common_bar] & 0xfffffff0ULL;
    if ((bars_raw[common_bar] & 6) == 4) bar_base |= ((uint64_t)bars_raw[common_bar + 1]) << 32;
    LOG("[vgpu] common bar=%d base=%lx off=%08x len=%08x; notify bar=%d off=%08x len=%08x mult=%u\n",
        common_bar, bar_base, common_off, common_len, notify_bar, notify_off, notify_len, mult);
    if (notify_bar != common_bar) { LOG("[vgpu] common/notify in different BARs: NOT SUPPORTED in this attempt\n"); return -2; }
    /* Map exactly what the caps describe. (Cycle-5 with -vga none:
     * SeaBIOS packed this BAR right below the IOAPIC hole, so a generous
     * 64K map ran off the end of the device untyped region.) */
    uint64_t map_bytes = notify_off + notify_len;
    if (map_bytes < common_off + common_len) map_bytes = common_off + common_len;
    map_bytes = (map_bytes + 4095) & ~4095ULL;
    if (map_bytes > 65536) map_bytes = 65536;
    int e = gfx_map_device_range(bar_base, map_bytes, VG_BAR_VA);
    if (e) { LOG("[vgpu] BAR map failed err=%d\n", e); return e; }
    vg_common = (volatile unsigned char *)(uintptr_t)(VG_BAR_VA + common_off);
    /* notify address = notify_cap_offset + queue_notify_off * multiplier
     * (cycle-3 also missed the +notify_off term; qnotify_off was 0) */
    vg_notify_base = (volatile unsigned char *)(uintptr_t)(VG_BAR_VA + notify_off);
    vg_notify_mult = mult;
    /* device status reset */
    vg_w8(vg_common, 20, 0);
    for (int i = 0; i < 100000 && vg_r8(vg_common, 20) != 0; i++) plat_yield();
    LOG("[vgpu] status after reset=%02x num_queues=%d\n", vg_r8(vg_common, 20), vg_r16(vg_common, 18));
    vg_w8(vg_common, 20, 1); /* ACKNOWLEDGE */
    vg_w8(vg_common, 20, vg_r8(vg_common, 20) | 2); /* ACK + DRIVER */
    /* features: offer none (2D-only path needs no optional features) */
    vg_w32(vg_common, 0, 0); /* device_feature_select */
    uint32_t feat0 = vg_r32(vg_common, 4);
    vg_w32(vg_common, 0, 1);
    uint32_t feat1 = vg_r32(vg_common, 4);
    LOG("[vgpu] device features lo=%08x hi=%08x (offering 0)\n", feat0, feat1);
    vg_w32(vg_common, 8, 0); vg_w32(vg_common, 12, 0);
    vg_w32(vg_common, 8, 1); vg_w32(vg_common, 12, 0);
    vg_w8(vg_common, 20, vg_r8(vg_common, 20) | 8); /* FEATURES_OK */
    if (!(vg_r8(vg_common, 20) & 8)) { LOG("[vgpu] FEATURES_OK rejected status=%02x\n", vg_r8(vg_common, 20)); return -3; }
    /* queue 0 setup */
    vg_w16(vg_common, 22, 0); /* queue_select */
    uint16_t qsize_dev = vg_r16(vg_common, 24);
    uint16_t qsize = VG_NQ;
    if (qsize_dev && qsize_dev < qsize) qsize = qsize_dev;
    LOG("[vgpu] queue0 device_size=%d using=%d notify_off=%d\n", qsize_dev, qsize, vg_r16(vg_common, 30));
    if (qsize == 0) return -4;
    vg_w16(vg_common, 24, qsize);
    vg_qnotify_off = vg_r16(vg_common, 30);
    word s_desc = 0, s_avail = 0, s_used = 0, s_cmd = 0, s_resp = 0;
    e = vg_map_ram_page(VG_DMA_VA, &s_desc, &vg_desc_pa); if (e) return e;
    e = vg_map_ram_page(VG_DMA_VA + 0x1000, &s_avail, &vg_avail_pa); if (e) return e;
    e = vg_map_ram_page(VG_DMA_VA + 0x2000, &s_used, &vg_used_pa); if (e) return e;
    e = vg_map_ram_page(VG_CMD_VA, &s_cmd, &vg_cmd_pa); if (e) return e;
    e = vg_map_ram_page(VG_RESP_VA, &s_resp, &vg_resp_pa); if (e) return e;
    vg_slots[0] = s_desc; vg_slots[1] = s_avail; vg_slots[2] = s_used; vg_slots[3] = s_cmd; vg_slots[4] = s_resp;
    vg_zero_page(VG_DMA_VA); vg_zero_page(VG_DMA_VA + 0x1000); vg_zero_page(VG_DMA_VA + 0x2000);
    vg_zero_page(VG_CMD_VA); vg_zero_page(VG_RESP_VA);
    LOG("[vgpu] dma desc=%lx avail=%lx used=%lx cmd=%lx resp=%lx\n", vg_desc_pa, vg_avail_pa, vg_used_pa, vg_cmd_pa, vg_resp_pa);
    vg_w32(vg_common, 32, (uint32_t)vg_desc_pa); vg_w32(vg_common, 36, (uint32_t)(vg_desc_pa >> 32));
    vg_w32(vg_common, 40, (uint32_t)vg_avail_pa); vg_w32(vg_common, 44, (uint32_t)(vg_avail_pa >> 32));
    vg_w32(vg_common, 48, (uint32_t)vg_used_pa); vg_w32(vg_common, 52, (uint32_t)(vg_used_pa >> 32));
    vg_w16(vg_common, 28, 1); /* queue_enable */
    LOG("[vgpu] queue_enable readback=%d size=%d status=%02x\n", vg_r16(vg_common, 28), vg_r16(vg_common, 24), vg_r8(vg_common, 20));
    vg_w8(vg_common, 20, vg_r8(vg_common, 20) | 4); /* DRIVER_OK */
    /* GET_DISPLAY_INFO */
    {
        volatile unsigned char *cmd = (volatile unsigned char *)(uintptr_t)VG_CMD_VA;
        volatile unsigned char *resp = (volatile unsigned char *)(uintptr_t)VG_RESP_VA;
        vg_put_hdr(cmd, 0x0100);
        for (int i = 0; i < 512; i++) resp[i] = 0;
        int rt = vg_submit(24, 512);
        LOG("[vgpu] GET_DISPLAY_INFO resp=%04x scanout0 rect=%u,%u %ux%u enabled=%u flags=%u\n", rt,
            vg_r32(resp, 24), vg_r32(resp, 28), vg_r32(resp, 32), vg_r32(resp, 36),
            vg_r32(resp, 40), vg_r32(resp, 44));
        if (rt != 0x1101) { LOG("[vgpu] GET_DISPLAY_INFO failed\n"); return -5; }
    }
    vg_ready = 1;
    LOG("[vgpu] SUCCESS virtio-gpu device ready (queues up; resource/backing lazy)\n");
    return 0;
}
/* FUSION-TLS cnode budget: the 768 backing frames (one root-cnode slot each)
 * are retyped/mapped on first fb use instead of at boot, so the loader, net
 * and TLS phases keep ~768 extra free slots. Called from plat_gfx_mode()
 * (FBIOGET_* ioctl) before the guest mmaps /dev/fb0. */
static int vg_backing_ready;
static int vg_backing_init(void)
{
    if (vg_backing_ready) return 0;
    if (!vg_ready) return -1;
    int e;
    /* RESOURCE_CREATE_2D id=1 format=2 (B8G8R8X8) 1024x768 */
    {
        volatile unsigned char *cmd = (volatile unsigned char *)(uintptr_t)VG_CMD_VA;
        vg_put_hdr(cmd, 0x0101);
        vg_w32(cmd, 24, 1); /* resource_id */
        vg_w32(cmd, 28, 2); /* format */
        vg_w32(cmd, 32, 1024);
        vg_w32(cmd, 36, 768);
        if (vg_cmd_ok("RESOURCE_CREATE_2D", 0x0101, 40, 24)) return -6;
    }
    /* backing pages */
    for (int i = 0; i < VG_BACKING_PAGES; i++) {
        e = vg_map_ram_page(VG_BACKING_VA + (uint64_t)i * 4096, &vg_backing_slots[i], &vg_backing_pa[i]);
        if (e) { LOG("[vgpu] backing page %d failed err=%d\n", i, e); return e; }
    }
    LOG("[vgpu] backing pages mapped first=%lx last=%lx\n", vg_backing_pa[0], vg_backing_pa[VG_BACKING_PAGES - 1]);
    /* RESOURCE_ATTACH_BACKING with run-length entries */
    {
        volatile unsigned char *cmd = (volatile unsigned char *)(uintptr_t)VG_CMD_VA;
        vg_put_hdr(cmd, 0x0106);
        vg_w32(cmd, 24, 1); /* resource_id */
        /* count runs first */
        uint32_t nr = 0;
        for (int i = 0; i < VG_BACKING_PAGES; i++) {
            if (i == 0 || vg_backing_pa[i] != vg_backing_pa[i - 1] + 4096) nr++;
        }
        vg_w32(cmd, 28, nr);
        uint32_t ei = 0;
        int i = 0;
        while (i < VG_BACKING_PAGES) {
            int j = i + 1;
            while (j < VG_BACKING_PAGES && vg_backing_pa[j] == vg_backing_pa[j - 1] + 4096) j++;
            volatile unsigned char *ent = cmd + 32 + (size_t)ei * 16;
            *(volatile uint64_t *)(ent + 0) = vg_backing_pa[i];
            vg_w32(ent, 8, (uint32_t)(j - i) * 4096);
            vg_w32(ent, 12, 0);
            ei++;
            i = j;
        }
        LOG("[vgpu] attach_backing entries=%u cmdlen=%u\n", nr, 32 + nr * 16);
        if (vg_cmd_ok("RESOURCE_ATTACH_BACKING", 0x0106, 32 + nr * 16, 24)) return -7;
    }
    /* SET_SCANOUT scanout 0 resource 1 full rect */
    {
        volatile unsigned char *cmd = (volatile unsigned char *)(uintptr_t)VG_CMD_VA;
        vg_put_hdr(cmd, 0x0103);
        vg_w32(cmd, 24, 0); vg_w32(cmd, 28, 0); vg_w32(cmd, 32, 1024); vg_w32(cmd, 36, 768); /* rect */
        vg_w32(cmd, 40, 0); /* scanout_id */
        vg_w32(cmd, 44, 1); /* resource_id */
        if (vg_cmd_ok("SET_SCANOUT", 0x0103, 48, 24)) return -8;
    }
    /* TRANSFER_TO_HOST_2D + FLUSH (zeroed backing => black, proves path) */
    {
        volatile unsigned char *cmd = (volatile unsigned char *)(uintptr_t)VG_CMD_VA;
        vg_put_hdr(cmd, 0x0105);
        vg_w32(cmd, 24, 0); vg_w32(cmd, 28, 0); vg_w32(cmd, 32, 1024); vg_w32(cmd, 36, 768);
        *(volatile uint64_t *)(cmd + 40) = 0; /* offset */
        vg_w32(cmd, 48, 1); /* resource_id */
        if (vg_cmd_ok("TRANSFER_TO_HOST_2D(init)", 0x0105, 56, 24)) return -9;
        vg_put_hdr(cmd, 0x0104);
        vg_w32(cmd, 24, 0); vg_w32(cmd, 28, 0); vg_w32(cmd, 32, 1024); vg_w32(cmd, 36, 768);
        vg_w32(cmd, 40, 1);
        if (vg_cmd_ok("RESOURCE_FLUSH(init)", 0x0104, 44, 24)) return -10;
    }
    vg_backing_ready = 1;
    LOG("[vgpu] backing ready (lazy, first fb use)\n");
    return 0;
}
static int vg_flush_rect(void)
{
    volatile unsigned char *cmd = (volatile unsigned char *)(uintptr_t)VG_CMD_VA;
    vg_put_hdr(cmd, 0x0105);
    vg_w32(cmd, 24, 0); vg_w32(cmd, 28, 0); vg_w32(cmd, 32, 1024); vg_w32(cmd, 36, 768);
    *(volatile uint64_t *)(cmd + 40) = 0;
    vg_w32(cmd, 48, 1);
    int rt = vg_submit(56, 24);
    if (rt != 0x1100) { LOG("[vgpu] flush TRANSFER resp=%04x\n", rt); return -1; }
    vg_put_hdr(cmd, 0x0104);
    vg_w32(cmd, 24, 0); vg_w32(cmd, 28, 0); vg_w32(cmd, 32, 1024); vg_w32(cmd, 36, 768);
    vg_w32(cmd, 40, 1);
    rt = vg_submit(44, 24);
    if (rt != 0x1100) { LOG("[vgpu] flush FLUSH resp=%04x\n", rt); return -1; }
    return 0;
}
/* Guest-fbdev flush hook (called from syscall_core FBIOPAN_DISPLAY):
 * copy the guest's mmap'ed fb pages to the real display (virtio-gpu
 * backing + transfer/flush if ready, else Bochs LFB directly).
 * Guest page location comes from proc.gfx_fb_va/gfx_fb_len (set by the
 * dispatcher's mmap handler for FD_FB). */
static unsigned long gfx_flush_count;
int plat_gfx_flush(struct proc *p)
{
    if (!vg_ready && !gfx_lfb_mapped) return -1;
    if (vg_ready && !vg_backing_ready) return -1;
    if (!p || !p->gfx_fb_va) return -1;
    uint64_t bytes = (uint64_t)gfx_mode_w * (uint64_t)gfx_mode_h * 4ULL;
    if (p->gfx_fb_len < bytes) bytes = p->gfx_fb_len;
    /* virtio path: guest pages -> backing RAM (device DMAs from there),
     * then TRANSFER_TO_HOST_2D + RESOURCE_FLUSH. Bochs path: direct LFB. */
    uint64_t dst_base = vg_ready ? VG_BACKING_VA : GFX_LFB_VA;
    unsigned char bounce[4096];
    uint64_t done = 0;
    while (done < bytes) {
        uint64_t chunk = bytes - done;
        if (chunk > sizeof(bounce)) chunk = sizeof(bounce);
        if (gmem_read(p, p->gfx_fb_va + done, bounce, chunk) < 0) {
            LOG("[gfx] flush gmem_read failed at off=%lu pid=%d\n", done, p->pid);
            return -1;
        }
        volatile unsigned char *dst = (volatile unsigned char *)(uintptr_t)dst_base + done;
        for (uint64_t i = 0; i < chunk; i++) dst[i] = bounce[i];
        done += chunk;
    }
    if (vg_ready && vg_flush_rect()) { LOG("[gfx] virtio flush_rect FAILED\n"); return -1; }
    gfx_flush_count++;
    if (gfx_flush_count <= 20 || (gfx_flush_count % 100) == 0)
        LOG("[gfx] flush #%lu pid=%d bytes=%lu (guest fb va=%lx)\n", gfx_flush_count, p->pid, bytes, p->gfx_fb_va);
    return 0;
}
int plat_gfx_mode(int *w, int *h)
{
    if (vg_ready && vg_backing_init()) return -1;
    if (!vg_ready && !gfx_lfb_mapped) return -1;
    if (w) *w = gfx_mode_w;
    if (h) *h = gfx_mode_h;
    return 0;
}

/* PS/2 keyboard (controller ports 0x60/0x64), polling from root idle loop. */
static unsigned char kbd_queue[512];
static int kbd_qhead, kbd_qtail;
static int kbd_shift, kbd_e0;
static int ps2_ready;
static void kbd_push(unsigned char c)
{
    int n = (kbd_qhead + 1) % (int)sizeof(kbd_queue);
    if (n == kbd_qtail) return;
    kbd_queue[kbd_qhead] = c;
    kbd_qhead = n;
}
int plat_kbd_read_byte_noblock(void)
{
    if (kbd_qtail == kbd_qhead) return -1;
    unsigned char c = kbd_queue[kbd_qtail];
    kbd_qtail = (kbd_qtail + 1) % (int)sizeof(kbd_queue);
    return c;
}
int plat_kbd_data_ready(void)
{
    plat_kbd_poll();
    return kbd_qtail != kbd_qhead;
}
static int ps2_wait_read(long spins)
{
    for (long i = 0; i < spins; i++) {
        int st = 0;
        if (io_in8c(ps2_ioport_cap, 0x64, &st) == 0 && (st & 1)) return 0;
    }
    return -1;
}
static int ps2_wait_write(long spins)
{
    for (long i = 0; i < spins; i++) {
        int st = 0;
        if (io_in8c(ps2_ioport_cap, 0x64, &st) == 0 && !(st & 2)) return 0;
    }
    return -1;
}
static void ps2_init(void)
{
    int st = 0;
    if (io_in8c(ps2_ioport_cap, 0x64, &st)) { LOG("[gfx] PS/2 status read failed\n"); return; }
    LOG("[gfx] PS/2 initial status=%02x\n", st);
    ps2_wait_write(100000);
    io_out8c(ps2_ioport_cap, 0x64, 0xAE); /* enable first port */
    ps2_wait_write(100000);
    io_out8c(ps2_ioport_cap, 0x64, 0x20); /* read config */
    if (ps2_wait_read(100000) == 0) {
        int cfg = 0;
        io_in8c(ps2_ioport_cap, 0x60, &cfg);
        LOG("[gfx] PS/2 config byte=%02x\n", cfg);
        cfg |= 0x41; /* IRQ1 enable (unused, we poll) + translate scancodes */
        cfg &= ~0x10; /* ensure first port clock enabled */
        ps2_wait_write(100000);
        io_out8c(ps2_ioport_cap, 0x64, 0x60);
        ps2_wait_write(100000);
        io_out8c(ps2_ioport_cap, 0x60, cfg);
    }
    /* flush pending output */
    for (int i = 0; i < 16; i++) {
        int s2 = 0, d = 0;
        if (io_in8c(ps2_ioport_cap, 0x64, &s2) || !(s2 & 1)) break;
        io_in8c(ps2_ioport_cap, 0x60, &d);
    }
    ps2_ready = 1;
    LOG("[gfx] PS/2 ready (polling)\n");
}
static const char kbd_map_plain[128] = {
    0,0,'1','2','3','4','5','6','7','8','9','0','-','=',8,9,
    'q','w','e','r','t','y','u','i','o','p','[',']','\n',0,
    'a','s','d','f','g','h','j','k','l',';','\'','`',0, '\\',
    'z','x','c','v','b','n','m',',','.','/',0,'*',0,' ',
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
};
static const char kbd_map_shift[128] = {
    0,0,'!','@','#','$','%','^','&','*','(',')','_','+',8,9,
    'Q','W','E','R','T','Y','U','I','O','P','{','}','\n',0,
    'A','S','D','F','G','H','J','K','L',':','"','~',0, '|',
    'Z','X','C','V','B','N','M','<','>','?',0,'*',0,' ',
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
};
static void plat_kbd_poll(void)
{
    /* Throttle: this is called from hot dispatcher spins (serial waits,
     * poll timeouts); every 8th call actually touches the controller.
     * Cycle-2 timing showed unthrottled polling made guest poll/read
     * round-trips very slow. */
    static unsigned kbd_poll_cnt;
    if ((++kbd_poll_cnt & 7) != 0) return;
    if (!ps2_ready) return;
    for (int iter = 0; iter < 16; iter++) {
        int st = 0;
        if (io_in8c(ps2_ioport_cap, 0x64, &st) || !(st & 1) || (st & 0x20)) break;
        int sc = 0;
        if (io_in8c(ps2_ioport_cap, 0x60, &sc)) break;
        unsigned char code = (unsigned char)sc;
        if (code == 0xE0) { kbd_e0 = 1; continue; }
        int release = (code & 0x80) != 0;
        code &= 0x7f;
        static int logn;
        if (logn < 200) { logn++; LOG("[gfx] PS2 scancode e0=%d code=%02x rel=%d\n", kbd_e0, code, release); }
        if (kbd_e0) {
            kbd_e0 = 0;
            if (!release) {
                if (code == 0x48) { kbd_push(0x1b); kbd_push('['); kbd_push('A'); }
                else if (code == 0x50) { kbd_push(0x1b); kbd_push('['); kbd_push('B'); }
                else if (code == 0x4D) { kbd_push(0x1b); kbd_push('['); kbd_push('C'); }
                else if (code == 0x4B) { kbd_push(0x1b); kbd_push('['); kbd_push('D'); }
            }
            continue;
        }
        if (code == 0x2A || code == 0x36) { kbd_shift = !release; continue; }
        if (release) continue;
        if (code == 0x01) { kbd_push(0x1b); continue; } /* ESC */
        if (code < 128) {
            char c = kbd_shift ? kbd_map_shift[code] : kbd_map_plain[code];
            if (c) kbd_push((unsigned char)c);
        }
    }
}
static void gfx_virtio_caps_log(int dev, int fn)
{
    uint32_t cap32 = pci_rd32(dev, fn, 0x34);
    int off = (int)(cap32 & 0xff);
    LOG("[gfx] virtio cap chain start off=%02x\n", off);
    for (int i = 0; i < 16 && off >= 0x40; i++) {
        uint32_t w0 = pci_rd32(dev, fn, off);
        uint32_t w1 = pci_rd32(dev, fn, off + 4);
        uint32_t w2 = pci_rd32(dev, fn, off + 8);
        uint32_t w3 = pci_rd32(dev, fn, off + 12);
        int vndr = w0 & 0xff, next = (w0 >> 8) & 0xff, len = (w0 >> 16) & 0xff, type = (w0 >> 24) & 0xff;
        int bar = w1 & 0xff;
        LOG("[gfx]  cap off=%02x vndr=%d next=%02x len=%d type=%d bar=%d offset=%08x id=%08x extra=%08x\n",
            off, vndr, next, len, type, bar, w2, w3, pci_rd32(dev, fn, off + 16));
        if (!next) break;
        off = next; /* cap_next is absolute offset in config space; the chain
                       also contains MSI (0x05) / MSI-X (0x11) caps before the
                       virtio vendor caps (0x09) -- cycle-1 stopped at MSI-X */
    }
}
static void gfx_probe_boot(void)
{
    LOG("[gfx] === probe start (PCI/MMIO/Bochs/virtio caps) ===\n");
    if (pci_ioport_cap) {
        int vga_dev = -1, vga_fn = 0;
        uint64_t vga_bar0 = 0;
        int gpu_dev = -1, gpu_fn = 0;
        uint32_t gpu_bars[6] = {0,0,0,0,0,0};
        for (int dev = 0; dev < 32; dev++) {
            for (int fn = 0; fn < 8; fn++) {
                uint32_t id = pci_rd32(dev, fn, 0x00);
                uint16_t vendor = (uint16_t)id, device = (uint16_t)(id >> 16);
                if (vendor == 0xffff || vendor == 0) continue;
                uint32_t cls = pci_rd32(dev, fn, 0x08);
                uint32_t cmdst = pci_rd32(dev, fn, 0x04);
                uint32_t b0 = pci_rd32(dev, fn, 0x10), b1 = pci_rd32(dev, fn, 0x14);
                uint32_t b2 = pci_rd32(dev, fn, 0x18), b3 = pci_rd32(dev, fn, 0x1c);
                uint32_t b4 = pci_rd32(dev, fn, 0x20), b5 = pci_rd32(dev, fn, 0x24);
                uint32_t hdr = pci_rd32(dev, fn, 0x0c);
                LOG("[gfx] PCI %02x:%02x.%d vendor=%04x device=%04x class=%02x sub=%02x prog=%02x rev=%02x cmd=%04x stat=%04x hdr=%02x BAR=%08x %08x %08x %08x %08x %08x\n",
                    0, dev, fn, vendor, device, (cls >> 24) & 0xff, (cls >> 16) & 0xff, (cls >> 8) & 0xff, cls & 0xff,
                    cmdst & 0xffff, (cmdst >> 16) & 0xffff, (hdr >> 16) & 0xff, b0, b1, b2, b3, b4, b5);
                if (((cls >> 24) & 0xff) == 0x03 && vga_dev < 0) {
                    vga_dev = dev; vga_fn = fn;
                    vga_bar0 = b0 & 0xfffffff0ULL;
                    if ((b0 & 6) == 4) vga_bar0 |= ((uint64_t)b1) << 32;
                    LOG("[gfx] VGA candidate %02x:%02x dev=%04x BAR0raw=%08x decoded=%lx\n", dev, fn, device, b0, vga_bar0);
                }
                if (vendor == 0x1af4 && (device == 0x1050 || device == 0x1010 || device == 0x1040)) {
                    gpu_dev = dev; gpu_fn = fn;
                    gpu_bars[0] = b0; gpu_bars[1] = b1; gpu_bars[2] = b2; gpu_bars[3] = b3; gpu_bars[4] = b4; gpu_bars[5] = b5;
                    LOG("[gfx] virtio-gpu candidate %02x:%02x device=%04x\n", dev, fn, device);
                    gfx_virtio_caps_log(dev, fn);
                }
                if (fn == 0 && (((hdr >> 16) & 0xff) & 0x80) == 0) break; /* not multifunction */
            }
        }
        LOG("[gfx] PCI scan done vga_dev=%d gpu_dev=%d\n", vga_dev, gpu_dev);
        /* enable MEM+IO+BME on both candidates */
        if (vga_dev >= 0) {
            uint32_t c = pci_rd32(vga_dev, vga_fn, 0x04);
            pci_wr32(vga_dev, vga_fn, 0x04, (c & 0xffff0000u) | ((c & 0xffffu) | 0x7u));
            LOG("[gfx] VGA cmd now=%08x\n", pci_rd32(vga_dev, vga_fn, 0x04));
        }
        if (gpu_dev >= 0) {
            uint32_t c = pci_rd32(gpu_dev, gpu_fn, 0x04);
            pci_wr32(gpu_dev, gpu_fn, 0x04, (c & 0xffff0000u) | ((c & 0xffffu) | 0x7u));
            LOG("[gfx] virtio-gpu cmd now=%08x\n", pci_rd32(gpu_dev, gpu_fn, 0x04));
        }
        gfx_learn_retype_semantics();
        if (gpu_dev >= 0) {
            int ve = vg_try_init(gpu_dev, gpu_fn, gpu_bars);
            LOG("[gfx] virtio-gpu init result=%d (%s)\n", ve,
                ve == 0 ? "READY preferred driver" : "FAILED - Bochs fallback below if VGA present");
        }
        if (vga_dev >= 0 && vga_bar0) {
            uint16_t dispi_id = vbe_ioport_cap ? vbe_rd(VBE_ID) : 0;
            LOG("[gfx] Bochs DISPI ID=%04x (expect b0c0/b0c4/b0c5)\n", dispi_id);
            int e = gfx_map_device_range(vga_bar0, (uint64_t)gfx_mode_w * gfx_mode_h * 4, GFX_LFB_VA);
            if (e == 0) {
                vbe_wr(VBE_ENABLE, 0);
                vbe_wr(VBE_XRES, (uint16_t)gfx_mode_w);
                vbe_wr(VBE_YRES, (uint16_t)gfx_mode_h);
                vbe_wr(VBE_BPP, 32);
                vbe_wr(VBE_VW, (uint16_t)gfx_mode_w);
                vbe_wr(VBE_VH, (uint16_t)gfx_mode_h);
                vbe_wr(VBE_ENABLE, 0x41); /* ENABLE|LFB */
                LOG("[gfx] Bochs mode set: id=%04x x=%d y=%d bpp=%d en=%04x\n",
                    vbe_rd(VBE_ID), vbe_rd(VBE_XRES), vbe_rd(VBE_YRES), vbe_rd(VBE_BPP), vbe_rd(VBE_ENABLE));
                gfx_fill_test_pattern();
            } else {
                LOG("[gfx] Bochs LFB map FAILED err=%d (pattern skipped)\n", e);
            }
        }
    }
    ps2_init();
    LOG("[gfx] === probe done ===\n");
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
    LOG("[boot] regions sharedFrames=[%lu,%lu) userImageFrames=[%lu,%lu) userImagePaging=[%lu,%lu) ioSpace=[%lu,%lu) extraBIPages=[%lu,%lu)\n",
        bi->sharedFrames.start, bi->sharedFrames.end, bi->userImageFrames.start, bi->userImageFrames.end,
        bi->userImagePaging.start, bi->userImagePaging.end, bi->ioSpaceCaps.start, bi->ioSpaceCaps.end,
        bi->extraBIPages.start, bi->extraBIPages.end);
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
        uts[nuts].paddr = bi->untypedList[idx].paddr;
        LOG("[boot] untyped slot=%lu paddr=%lx bits=%d dev=%d\n", s, bi->untypedList[idx].paddr, bi->untypedList[idx].sizeBits, bi->untypedList[idx].isDevice);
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
    /* W3 graphics: PCI config + Bochs VBE + PS/2 IOPort caps (userspace driver) */
    issue_ioport_range(0xcf8, 0xcff, &pci_ioport_cap, "pci-cfg");
    /* 16-bit access at data port 0x1CF touches 0x1CF+0x1D0, so the cap
     * range must include 0x1D0 (cycle-1 kernel error proved this). */
    issue_ioport_range(0x1ce, 0x1d0, &vbe_ioport_cap, "bochs-vbe");
    issue_ioport_range(0x60, 0x64, &ps2_ioport_cap, "ps2");
    gfx_probe_boot();
    slot_report("after-gfx-probe");
    /* W2: reserve contiguous DMA for virtio-net NOW, before any guest object
     * allocations fragment the slot/untyped space (nonfatal if it fails). */
    plat_net_reserve_dma();
    slot_report("after-net-dma");
    core_init();
    slot_report("after-core-init");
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
            plat_kbd_poll(); /* W3: PS/2 input while guest runs */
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
        ".section .bss\n.align 16\nroot_stack_bottom: .skip 1048576\nroot_stack_top:\n"
        ".section .data\n.align 8\n"
        ".globl init_rsp_saved\ninit_rsp_saved: .skip 8\n"
        ".globl init_rsp_magic\ninit_rsp_magic: .skip 8\n"
        ".globl entry_regs\nentry_regs: .skip 112\n"
        ".section .text\n");
