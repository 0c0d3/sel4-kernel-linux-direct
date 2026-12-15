/*
 * ubuntu_exec_personality.c -- COPIA ADAPTADA (sandbox del proyecto nuevo,
 * NO compilada en la corrida B2) del loader real de
 * ../sel4-linux-integration/src/tests/exec_personality.c (EXEC0001).
 *
 * Que reproduce fielmente, porque es el UNICO camino de carga de ELF ajeno
 * que existe en el proyecto hermano:
 *   - proceso hijo con CSpace/VSpace propios y vacios
 *     (process_config_noelf + create_vspace(NULL,0)),
 *   - ELF embebido como `static const unsigned char []` en un header
 *     (aca: ubuntu_guest_payload.h, generado por
 *     scripts/make-sel4-boot-image.sh desde el /init estatico de B1),
 *   - carga con elf_newFile() + sel4utils_elf_load() y arranque con
 *     sel4utils_spawn_process().
 *
 * Diferencias respecto de exec_personality.c (deliberadas):
 *   - Sin parches CAP_MAGIC/RESULT_MAGIC: el ELF de B1 no tiene comandos
 *     seL4 embebidos; es un programa Linux/glibc comun.
 *   - Entry esperado = UBUNTU_GUEST_ENTRY (leido del ELF), no 0x400000.
 *
 * BLOQUEO (exacto, ver manifest-sel4-boot.txt): este loader NO alcanza
 * para correr B1 en seL4. El payload de EXEC0001 habla ABI seL4-Send
 * (Send(endpoint, MR0=exit)); /init habla ABI Linux (mount, mknod, uname,
 * fork, execve, waitpid, write...). No existe en el arbol hermano ningun
 * fault-endpoint dispatcher de syscalls Linux (los citados en su
 * README/STATUS, src/personality/* y src/runtime/guest_process.c, estan
 * AUSENTES: verificado por find/grep). Sin ese dispatcher, el guest va a
 * faultar en su primer syscall Linux; por eso este test solo afirma que
 * el ELF embebido SE CARGA y SE SPAWNEA, y limpia el hijo, sin afirmar
 * exito del guest. No dropear en un workspace sel4test como test verde
 * hasta implementar el dispatcher.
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
#include <elf/elf.h>
#include <string.h>
#include <stdlib.h>

#include "../helpers.h"

#ifdef CONFIG_ARCH_X86_64
#include "ubuntu_guest_payload.h"

/* Mismo patron que exec_prepare_process() en exec_personality.c:69-99. */
static int ubuntu_prepare_process(env_t env, helper_thread_t *thread)
{
    int error = vka_alloc_endpoint(&env->vka, &thread->local_endpoint);
    if (error) {
        return error;
    }
    thread->is_process = true;
    thread->fault_endpoint = env->endpoint;
    thread->num_regions = 0;

    sel4utils_process_config_t config = process_config_default_simple(&env->simple, "", OUR_PRIO - 1);
    config = process_config_asid_pool(config, env->asid_pool);
    config = process_config_noelf(config, NULL, 0);
    config = process_config_create_cnode(config, TEST_PROCESS_CSPACE_SIZE_BITS);
    config = process_config_create_vspace(config, NULL, 0);
    vka_object_t fault_endpoint = { .cptr = env->endpoint };
    config = process_config_fault_endpoint(config, fault_endpoint);
    return sel4utils_configure_process_custom(&thread->process, &env->vka, &env->vspace, config);
}

/* Sin parches: B1 /init no contiene placeholders seL4 (cf. exec_load_payload). */
static void *ubuntu_load_payload(env_t env, helper_thread_t *thread)
{
    unsigned char *image = malloc(UBUNTU_GUEST_PAYLOAD_LEN);
    if (image == NULL) {
        return NULL;
    }
    memcpy(image, ubuntu_guest_payload, UBUNTU_GUEST_PAYLOAD_LEN);

    elf_t elf;
    if (elf_newFile(image, UBUNTU_GUEST_PAYLOAD_LEN, &elf) != 0) {
        free(image);
        return NULL;
    }
    void *entry = sel4utils_elf_load(&thread->process.vspace, &env->vspace,
                                     &env->vka, &env->vka, &elf);
    free(image); /* el loader ya copio los segmentos al nuevo VSpace */
    return entry;
}

static int test_ubuntu_exec(env_t env)
{
    helper_thread_t thread = { 0 };
    void *entry;
    int error;

    error = ubuntu_prepare_process(env, &thread);
    test_assert(error == 0);

    entry = ubuntu_load_payload(env, &thread);
    test_assert(entry != NULL);
    test_eq((uintptr_t)entry, (uintptr_t)UBUNTU_GUEST_ENTRY);

    thread.process.entry_point = entry;

    /* argc=0: /init de B1 no recibe argumentos utiles en este loader. */
    error = sel4utils_spawn_process(&thread.process, &env->vka, &env->vspace, 0, NULL, 1);
    test_assert(error == 0);

    /* BLOQUEO: sin dispatcher de syscalls Linux el guest no puede dar un
     * exit code observable como en EXEC0001. Suspendemos y limpiamos en
     * vez de afirmar un exito que el codigo actual no puede producir. */
    cleanup_helper(env, &thread);
    return sel4test_get_result();
}
DEFINE_TEST(UBUNTU0001, "ubuntu-exec: load+spawn embedded B1 /init (no Linux dispatcher yet)", test_ubuntu_exec, true)

#endif /* CONFIG_ARCH_X86_64 */
