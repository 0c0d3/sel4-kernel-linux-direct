/*
 * dynamic_loader.h -- portable ELF Linux x86_64 dynamic loader core (F4).
 *
 * Address-space agnostic: every guest-memory access, file read and
 * reservation goes through dynld_ops_t, so the same code runs on the host
 * (open/mmap ops), as /init in a scaffold initramfs (raw-syscall ops), and
 * in the seL4 personality (remote-vspace ops; see INTERFACE.md).
 *
 * Modes:
 *   DYNL_MODE_LD_SO    load main + PT_INTERP + DT_NEEDED closure, build a
 *                      Linux initial stack, return interp entry.  ld.so
 *                      then does the definitive relocations/TLS (like
 *                      execve).  The loader still parses/tallies every
 *                      relocation and logs unsupported *parse* conditions.
 *   DYNL_MODE_SELF_RELOC additionally apply relocations eagerly
 *                      (RELATIVE/GLOB_DAT/JUMP_SLOT/64/PC32/PLT32/COPY/
 *                      SIZE64/TLS_TPOFF64; IRELATIVE only in-process) and
 *                      set up a minimal static TLS block via set_fs.
 *
 * No fake success: unsupported reloc types, unresolved libraries/symbols
 * and missing TLS support are counted in result->errors and fail the call.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef DYNAMIC_LOADER_H
#define DYNAMIC_LOADER_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
#define DYNL_PAGE_SIZE 4096ULL
#define DYNL_MAX_OBJECTS 32
#define DYNL_MAX_NEEDED 16
#define DYNL_PATH_MAX 256
#define DYNL_NAME_MAX 96
#define DYNL_PROT_READ 1
#define DYNL_PROT_WRITE 2
#define DYNL_PROT_EXEC 4
#define DYNL_OK 0
#define DYNL_ERR_INVAL (-1)
#define DYNL_ERR_NOT_ELF (-2)
#define DYNL_ERR_UNSUPPORTED (-3)
#define DYNL_ERR_FILE_NOT_FOUND (-4)
#define DYNL_ERR_NO_INTERP (-5)
#define DYNL_ERR_UNRESOLVED (-6)
#define DYNL_ERR_OPS (-7)
#define DYNL_ERR_TLS (-8)
#define DYNL_MODE_LD_SO 0
#define DYNL_MODE_SELF_RELOC 1

typedef struct dynld_ops {
    void *ctx;
    int (*read_file)(void *ctx, const char *path, const unsigned char **buf,
                     size_t *len, void **owner_out);
    void (*release_file)(void *ctx, void *owner);
    int (*reserve)(void *ctx, uint64_t want_addr, uint64_t size, int prot,
                   uint64_t *out_addr);
    int (*write_mem)(void *ctx, uint64_t dst, const void *src, size_t len);
    int (*read_mem)(void *ctx, uint64_t src, void *dst, size_t len);
    int (*protect)(void *ctx, uint64_t addr, uint64_t size, int prot);
    int (*set_fs)(void *ctx, uint64_t fsbase); /* NULL = unsupported */
    int (*get_random)(void *ctx, unsigned char *buf, size_t len);
    void (*log)(void *ctx, const char *line);
    uint32_t uid, gid, euid, egid;
    uint64_t hwcap;
    int secure;
} dynld_ops_t;

typedef struct dynld_obj {
    char name[DYNL_NAME_MAX];
    char soname[DYNL_NAME_MAX];
    const unsigned char *file;
    size_t file_len;
    void *file_owner;
    uint16_t type; /* 2=ET_EXEC 3=ET_DYN */
    uint64_t entry_raw;
    uint64_t bias;
    uint64_t base;
    uint64_t load_span;
    uint64_t phdr_vaddr; /* link-time vaddr of program headers (for AT_PHDR) */
    int phnum;
    uint64_t symtab, strtab, strsz, syment, hash, gnu_hash;
    uint64_t rela, relasz, relaent, jmprel, pltrelsz;
    uint32_t pltrel_type;
    uint64_t init_array, init_array_sz;
    int bind_now;
    int has_tls;
    uint64_t tls_vaddr, tls_filesz, tls_memsz;
    uint32_t tls_align;
    uint64_t tls_mod_offset;
    char needed[DYNL_MAX_NEEDED][DYNL_NAME_MAX];
    int nneeded;
    char interp[DYNL_PATH_MAX];
    int has_interp;
    int is_main, is_interp;
    uint64_t reloc_total, reloc_unsupported;
} dynld_obj_t;

typedef struct dynld_result {
    uint64_t entry, stack_top, main_bias, interp_bias, phdr_addr, entry_main;
    int errors, err_code;
    char error_detail[192];
} dynld_result_t;

typedef struct dynld_opts {
    const char *main_path;
    const char *const *argv; /* NULL -> {main_path} */
    int argc;
    const char *const *envp; /* NULL-terminated or NULL */
    const char *search_dirs[8];
    int nsearch; /* 0 -> /lib/x86_64-linux-gnu,/usr/lib/x86_64-linux-gnu,/lib,/usr/lib,/lib64,"" */
    int mode;
    uint64_t stack_size; /* 0 -> 8MiB */
} dynld_opts_t;

typedef struct dynld {
    dynld_ops_t *ops;
    dynld_opts_t opts;
    dynld_obj_t objs[DYNL_MAX_OBJECTS];
    int nobjs, main_idx, interp_idx, errors, err_code;
    char error_detail[192];
    uint64_t tls_total, tls_block;
} dynld_t;

int dynld_load(dynld_t *ld, dynld_ops_t *ops, const dynld_opts_t *opts,
               dynld_result_t *res);
uint64_t dynld_lookup(dynld_t *ld, const char *name, uint64_t *size_out);
const char *dynld_strerror(int err);
#ifdef __cplusplus
}
#endif
#endif
