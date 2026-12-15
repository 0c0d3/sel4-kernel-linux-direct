/* dynld_adapter.h -- bridge F4 dynamic_loader core to F2 seL4 personality.
 *
 * Implements dynld_ops_t over the F2 primitives (ramfs lookup via
 * core_resolve_file, guest memory via gmem_read/write through the
 * window mapping, frame allocation via vm_map_page_at). The child
 * image must have been cleared by the caller (vm_unmap_all_except_ipc
 * in root_main.c) before dynld_sel4_load().
 */
#pragma once
#include <stdint.h>
#include "syscall_core.h"

/* ET_DYN arena: disjoint from ET_EXEC image (0x400000), fixed stack
 * (0x27800000..0x28000000), guest mmap region (0x30000000..0x38000000),
 * IPC page (0x60000000) and the root-task window (0x8000100000). */
#define DYN_ARENA_LOW   0x10000000ULL
#define DYN_ARENA_HIGH  0x20000000ULL
#define DYN_STACK_SIZE  (2ULL * 1024 * 1024)

/* Load main_path (with PT_INTERP + DT_NEEDED closure) in LD_SO mode.
 * Returns 0 on success (Linux-style negative errno otherwise:
 * -2 ENOENT for missing interp/library, -8 ENOEXEC for parse errors).
 * On success *entry_out is the interpreter entry, *stack_top_out the
 * initial rsp, *brk_base_out the page after the main object's span,
 * *stack_bottom_out the bottom of the reserved stack. */
int dynld_sel4_load(struct proc *p, const char *main_path,
                    char argv[][256], int argc,
                    char envp[][256], int envc,
                    uint64_t *entry_out, uint64_t *stack_top_out,
                    uint64_t *brk_base_out, uint64_t *stack_bottom_out);
