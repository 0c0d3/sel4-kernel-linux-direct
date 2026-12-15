/*
 * sel4test_personality_dyn.c -- REFERENCE ADAPTER (NOT COMPILED in F4).
 *
 * Why not compiled: there is no sel4test workspace on this host (the
 * sibling project built its image elsewhere; `find` for a sel4test tree
 * finds none) and F2's dispatcher (`src/personality-dispatcher/`) was
 * empty when F4 started.  Building this file needs (a) a sel4test
 * workspace, (b) F2's ops from INTERFACE.md (ramfs read_file, remote
 * read/write, F2 fault loop).  The process-creation half below copies
 * the verified pattern of ../sel4-linux-integration/src/tests/
 * exec_personality.c (exec_prepare_process) and ubuntu_exec_personality.c;
 * the ops half is written against INTERFACE.md and marked TODO(F2) where
 * F2's exact helper signatures must be filled in.  Do not drop this into
 * a sel4test tree expecting a green test until those TODOs are resolved
 * and the file is actually compiled -- see RESULT.md.
 *
 * Intended test (DYNLD0001): spawn hello_dyn from the embedded ramfs,
 * service its faults via F2, assert banner on serial + exit code 42.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <autoconf.h>
#include <sel4/sel4.h>
#include <vka/object.h>
#include <vka/capops.h>
#include <vspace/vspace.h>
#include <sel4utils/process.h>
#include <sel4utils/elf.h>
#include <sel4utils/api.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>

#include "../helpers.h"
#include "dynamic_loader.h"

/* ------------------------------------------------------------------ */
/* ops over the CHILD vspace (parent performs them).                  */
/* TODO(F2): reserve/write/read must use F2's remote-vspace helpers  */
/* (temp-map a frame in the parent, copy, unmap) and protect() must  */
/* remap frames because seL4 page rights are immutable after mapping. */
/* ------------------------------------------------------------------ */
typedef struct {
    env_t env;
    helper_thread_t *thread;
    uint64_t arena_cursor; /* ET_DYN anywhere-allocation in the child */
    /* TODO(F2): embedded ramfs table {path, bytes, len} for
       /hello_dyn, /lib64/ld-linux-x86-64.so.2,
       /lib/x86_64-linux-gnu/libc.so.6 (generated at build, INTERFACE §2) */
} dynld_sel4_ctx_t;

static int s4_read_file(void *ctx, const char *path, const unsigned char **buf,
                        size_t *len, void **owner_out)
{
    (void)ctx; (void)path; (void)buf; (void)len; (void)owner_out;
    /* TODO(F2): look up `path` in the embedded ramfs table (§4/INTERFACE). */
    return -1;
}
static int s4_reserve(void *ctx, uint64_t want, uint64_t size, int prot, uint64_t *out)
{
    dynld_sel4_ctx_t *c = (dynld_sel4_ctx_t *)ctx;
    (void)prot;
    /* TODO(F2): allocate frames (vka_alloc_frame) and map them into
       thread->process.vspace at `want` (or arena_cursor bump when 0). */
    *out = want ? want : c->arena_cursor;
    c->arena_cursor = *out + size;
    return -1; /* NOT IMPLEMENTED until F2 helpers are wired */
}
static int s4_write(void *ctx, uint64_t dst, const void *src, size_t len)
{ (void)ctx; (void)dst; (void)src; (void)len; return -1; /* TODO(F2): remote copy */ }
static int s4_read(void *ctx, uint64_t src, void *dst, size_t len)
{ (void)ctx; (void)src; (void)dst; (void)len; return -1; /* TODO(F2): remote copy */ }
static int s4_protect(void *ctx, uint64_t a, uint64_t sz, int prot)
{ (void)ctx; (void)a; (void)sz; (void)prot; return -1; /* TODO(F2): remap rights */ }
static int s4_set_fs(void *ctx, uint64_t fs)
{ (void)ctx; (void)fs; return -1; /* INTERFACE §4: applied via arch_prctl/TCB FS base */ }
static void s4_log(void *ctx, const char *line) { (void)ctx; printf("%s\n", line); }

/* Process creation: identical verified recipe to exec_prepare_process() in
 * ../sel4-linux-integration/src/tests/exec_personality.c (fresh CSpace and
 * empty VSpace, fault endpoint = env->endpoint). */
static int dynld_prepare_process(env_t env, helper_thread_t *thread)
{
    int error = vka_alloc_endpoint(&env->vka, &thread->local_endpoint);
    if (error) return error;
    thread->is_process = true;
    thread->fault_endpoint = env->endpoint;
    thread->num_regions = 0;
    sel4utils_process_config_t config =
        process_config_default_simple(&env->simple, "", OUR_PRIO - 1);
    config = process_config_asid_pool(config, env->asid_pool);
    config = process_config_noelf(config, NULL, 0);
    config = process_config_create_cnode(config, TEST_PROCESS_CSPACE_SIZE_BITS);
    config = process_config_create_vspace(config, NULL, 0);
    vka_object_t fault_endpoint = { .cptr = env->endpoint };
    config = process_config_fault_endpoint(config, fault_endpoint);
    return sel4utils_configure_process_custom(&thread->process, &env->vka,
                                              &env->vspace, config);
}

static int test_dynld_hello(env_t env)
{
    helper_thread_t thread = { 0 };
    /* F2 + workspace required before this body can run (see header). */
    test_assert(dynld_prepare_process(env, &thread) == 0);

    dynld_sel4_ctx_t ctx = { .env = env, .thread = &thread,
                             .arena_cursor = 0x0000700000000000ULL };
    dynld_ops_t ops = { 0 };
    ops.ctx = &ctx;
    ops.read_file = s4_read_file; ops.release_file = NULL;
    ops.reserve = s4_reserve; ops.write_mem = s4_write; ops.read_mem = s4_read;
    ops.protect = s4_protect; ops.set_fs = s4_set_fs; ops.log = s4_log;

    dynld_t ld; dynld_result_t res;
    const char *argv_[] = { "/hello_dyn", NULL };
    const char *envp_[] = { "PATH=/lib:/usr/lib:/bin", NULL };
    dynld_opts_t opts = { 0 };
    opts.main_path = "/hello_dyn"; opts.argv = argv_; opts.argc = 1;
    opts.envp = envp_; opts.mode = DYNL_MODE_LD_SO;

    int rc = dynld_load(&ld, &ops, &opts, &res);
    test_assert(rc == DYNL_OK); /* fails today: ops are TODO(F2) stubs */

    /* TODO(F2): TCB_WriteRegisters(child, IP=res.entry, SP=res.stack_top,
       GP[rdx]=0), resume child, then loop
       linux_personality_service_one_fault(&exit_code) (INTERFACE §3-4)
       until exit; assert exit_code == 42 and banner seen on serial. */
    cleanup_helper(env, &thread);
    return sel4test_get_result();
}
DEFINE_TEST(DYNLD0001,
            "dynld: load+run embedded dynamic hello (needs F2 dispatcher)",
            test_dynld_hello, false)
