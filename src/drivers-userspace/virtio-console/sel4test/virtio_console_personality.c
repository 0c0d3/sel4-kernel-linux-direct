/*
 * Descubrimiento de virtio-console PCI en userspace (sel4test, x86_64/pc99).
 *
 * Es la versión sel4test del probe que en el árbol principal vive como
 * PD Microkit (../virtio_console_probe.c). El escaneo y cada línea de
 * log son idénticos a los del probe in-kernel original
 * (patches/kernel-driver/0001-virtio-console-pci-probe-pc99.patch):
 *
 *   virtio-console probe: FOUND 00:NN.0 vendor=0x1af4 device_id=0x1003 ...
 *
 * Mecanismo: se obtiene una cap de seL4_X86_IOPort para los puertos de
 * configuración PCI (0xCF8-0xCFF) a través del framework de sel4test
 * (env->simple / RPC al driver, exactamente como en
 * ../sel4-linux-integration/src/tests/pci_personality.c), y se usa el
 * mecanismo #1 de config space con seL4_X86_IOPort_Out32/In32. No toca
 * el kernel: la cap la emite el proceso driver de sel4test desde su
 * IOPortControl, igual que para COM1/ATA/RTC en los tests hermanos.
 *
 * Alcance (honesto, igual que el probe in-kernel): solo-lectura de
 * config space. No se mapea ninguna BAR, no se tocan registros virtio
 * ni virtqueues, no se manejan interrupciones y no se envían
 * caracteres al dispositivo. Para eso harían falta caps de frame para
 * la BAR y un canal de IRQ, que el entorno sel4test actual no entrega
 * al proceso de tests (ver la limitación documentada en
 * fb_personality.c del proyecto hermano).
 *
 * Integración (patrón del proyecto hermano, scripts/install-tests.sh):
 *   cp sel4test/virtio_console_personality.c \
 *      <sel4-work>/projects/sel4test/apps/sel4test-tests/src/tests/
 *   (cd <sel4-work>/build && cmake . && ninja)
 * y correr la suite con el dispositivo presente en QEMU:
 *   ... -device virtio-serial-pci,id=virtio0 ...
 * Este archivo es autocontenido a propósito (como fb/ata/rtc): no
 * depende del núcleo portable del PD Microkit, para que el `cp` de
 * un solo archivo sea suficiente.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <autoconf.h>
#include <stdio.h>
#include <stdint.h>
#include <sel4/sel4.h>
#include <vka/vka.h>
#include <vka/capops.h>
#include <simple/simple.h>
#include <sel4rpc/client.h>
#include <rpc.pb.h>

#include "../helpers.h"

#ifdef CONFIG_ARCH_X86

/* Puertos del mecanismo #1 de configuración PCI. */
#define PCI_CONFIG_ADDRESS 0xCF8
#define PCI_CONFIG_DATA    0xCFC

/* Bit 31: habilitar la generación de configuración. */
#define PCI_CONFIG_ENABLE 0x80000000u

/* Valor que devuelve el bus para una función inexistente. */
#define PCI_VENDOR_NONE 0xFFFFu

/* IDs virtio (mismos que el probe in-kernel). */
#define VIRTIO_PCI_VENDOR_ID     0x1af4u
#define VIRTIO_CONSOLE_LEGACY_ID 0x1003u /* 0x1000 + tipo 3 (console) */
#define VIRTIO_CONSOLE_MODERN_ID 0x1043u /* 0x1040 + tipo 3 (console) */

/* Borra la cap (si existe) y libera el slot de CSpace. */
static void vc_release_ioport_cap(env_t env, cspacepath_t *path)
{
    vka_cnode_delete(path);
    vka_cspace_free_path(&env->vka, *path);
}

/*
 * Obtiene una cap de I/O port para [start, end] y la deja en *path.
 *
 * Camino normal: simple_get_IOPort_cap(&env->simple, ...), que en
 * sel4test-tests llega a arch_simple.IOPort_cap -> get_IOPort_cap() de
 * arch/x86/arch.c -> RPC al driver -> seL4_X86_IOPortControl_Issue.
 *
 * En este árbol get_IOPort_cap() solo autoriza el rango de COM1, así
 * que para 0xCF8-0xCFF devuelve seL4_RangeError. Como el driver sí
 * tiene la cap de IOPortControl, se cae al mismo RPC protobuf que
 * usa arch.c, pero con el rango que realmente necesita PCI (mismo
 * fallback que pci_personality.c / fb_personality.c / ata_personality.c).
 * Cuando arch.c se generalice, el fallback deja de usarse.
 */
static seL4_Error vc_get_ioport_cap(env_t env, uint16_t start, uint16_t end,
                                    cspacepath_t *path)
{
    seL4_Error error;

    error = vka_cspace_alloc_path(&env->vka, path);
    if (error != seL4_NoError) {
        printf("virtio-console probe: no hay slot de CSpace para la cap "
               "de I/O port: %d\n", error);
        return error;
    }

    error = simple_get_IOPort_cap(&env->simple, start, end,
                                  path->root, path->capPtr, path->capDepth);
    if (error == seL4_NoError) {
        return seL4_NoError;
    }

    if (error != seL4_RangeError) {
        printf("virtio-console probe: simple_get_IOPort_cap(0x%x-0x%x) "
               "falló: %d\n", start, end, error);
        vc_release_ioport_cap(env, path);
        return error;
    }

    printf("virtio-console probe: el framework rechazó 0x%x-0x%x (solo "
           "COM1); se usa el RPC del driver directamente\n", start, end);

    RpcMessage rpcMsg = {
        .which_msg = RpcMessage_ioport_tag,
        .msg.ioport = {
            .start = start,
            .end = end,
        },
    };

    if (sel4rpc_call(&env->rpc_client, &rpcMsg, path->root, path->capPtr,
                     path->capDepth) < 0) {
        printf("virtio-console probe: sel4rpc_call(ioport) falló\n");
        vc_release_ioport_cap(env, path);
        return seL4_InvalidArgument;
    }

    if (rpcMsg.msg.ret.errorCode != seL4_NoError) {
        printf("virtio-console probe: el driver no pudo emitir la cap "
               "0x%x-0x%x: %d\n", start, end, rpcMsg.msg.ret.errorCode);
        vc_release_ioport_cap(env, path);
        return (seL4_Error)rpcMsg.msg.ret.errorCode;
    }

    return seL4_NoError;
}

/*
 * Lee 32 bits del config space de bus/dev/func/offset.
 * Devuelve 0 en éxito y -1 si la invocación de I/O port falló.
 */
static int vc_pci_read_config32(seL4_CPtr ioport, uint8_t bus, uint8_t dev,
                                uint8_t func, uint8_t offset, uint32_t *value)
{
    uint32_t address = PCI_CONFIG_ENABLE |
                       ((uint32_t)bus << 16) |
                       ((uint32_t)dev << 11) |
                       ((uint32_t)func << 8) |
                       (offset & 0xFC);
    seL4_Error error;

    error = seL4_X86_IOPort_Out32(ioport, PCI_CONFIG_ADDRESS, address);
    if (error != seL4_NoError) {
        printf("virtio-console probe: Out32(0x%x, 0x%08x) falló: %d\n",
               PCI_CONFIG_ADDRESS, address, error);
        return -1;
    }

    seL4_X86_IOPort_In32_t in = seL4_X86_IOPort_In32(ioport, PCI_CONFIG_DATA);
    if (in.error != seL4_NoError) {
        printf("virtio-console probe: In32(0x%x) falló: %d\n",
               PCI_CONFIG_DATA, in.error);
        return -1;
    }

    *value = in.result;
    return 0;
}

/* Lectura 16 bits sobre la 32 (misma alineación que el probe in-kernel). */
static int vc_pci_read_config16(seL4_CPtr ioport, uint8_t bus, uint8_t dev,
                                uint8_t func, uint8_t offset, uint16_t *value)
{
    uint32_t word;
    int err = vc_pci_read_config32(ioport, bus, dev, func, offset, &word);

    if (err != 0) {
        return err;
    }
    *value = (uint16_t)((word >> ((offset & 0x2u) * 8u)) & 0xFFFFu);
    return 0;
}

static int test_virtio_console_probe(env_t env)
{
    cspacepath_t ioport_path;
    seL4_Error error;
    uint32_t found = 0;
    uint32_t consoles = 0;
    uint32_t io_errors = 0;

    /* Una sola cap 0xCF8-0xCFF cubre address (0xCF8-0xCFB) y data (0xCFC-0xCFF). */
    error = vc_get_ioport_cap(env, PCI_CONFIG_ADDRESS, PCI_CONFIG_DATA + 3,
                              &ioport_path);
    test_assert(error == seL4_NoError);

    printf("virtio-console probe: scanning PCI config space for vendor "
           "0x%04x\n", VIRTIO_PCI_VENDOR_ID);

    /* Mismo recorrido que el probe in-kernel: 256 buses, dev 0..31,
     * funciones según el bit multifunción del header type (offset 0x0e). */
    for (uint32_t bus = 0; bus < 256u; bus++) {
        uint16_t vendor0;
        uint32_t max_fun = 1;
        uint32_t hdr_word;

        if (vc_pci_read_config16(ioport_path.capPtr, (uint8_t)bus, 0, 0, 0x00,
                                 &vendor0) != 0) {
            io_errors++;
            continue;
        }
        if (vendor0 == PCI_VENDOR_NONE) {
            continue;
        }
        if (vc_pci_read_config32(ioport_path.capPtr, (uint8_t)bus, 0, 0, 0x0c,
                                 &hdr_word) != 0) {
            io_errors++;
            continue;
        }
        if (((hdr_word >> 16) & 0x80u) != 0) {
            max_fun = 8;
        }

        for (uint32_t dev = 0; dev < 32u; dev++) {
            for (uint32_t fun = 0; fun < max_fun; fun++) {
                uint16_t vendor, device;
                uint32_t class_rev, bar0, bar1, class_code;

                if (vc_pci_read_config16(ioport_path.capPtr, (uint8_t)bus,
                                         (uint8_t)dev, (uint8_t)fun, 0x00,
                                         &vendor) != 0) {
                    io_errors++;
                    continue;
                }
                if (vendor != VIRTIO_PCI_VENDOR_ID) {
                    continue;
                }
                if (vc_pci_read_config16(ioport_path.capPtr, (uint8_t)bus,
                                         (uint8_t)dev, (uint8_t)fun, 0x02,
                                         &device) != 0 ||
                    vc_pci_read_config32(ioport_path.capPtr, (uint8_t)bus,
                                         (uint8_t)dev, (uint8_t)fun, 0x08,
                                         &class_rev) != 0 ||
                    vc_pci_read_config32(ioport_path.capPtr, (uint8_t)bus,
                                         (uint8_t)dev, (uint8_t)fun, 0x10,
                                         &bar0) != 0 ||
                    vc_pci_read_config32(ioport_path.capPtr, (uint8_t)bus,
                                         (uint8_t)dev, (uint8_t)fun, 0x14,
                                         &bar1) != 0) {
                    io_errors++;
                    continue;
                }

                class_code = (class_rev >> 24) & 0xFFu;
                found++;
                if (device == VIRTIO_CONSOLE_LEGACY_ID ||
                    device == VIRTIO_CONSOLE_MODERN_ID) {
                    consoles++;
                    printf("virtio-console probe: FOUND %02x:%02x.%x "
                           "vendor=0x%04x device_id=0x%04x class=0x%02x "
                           "BAR0=0x%08x BAR1=0x%08x <- virtio-console "
                           "(device type 3)\n",
                           bus, dev, fun, vendor, device, class_code,
                           bar0, bar1);
                } else {
                    printf("virtio-console probe: device %02x:%02x.%x "
                           "vendor=0x%04x device_id=0x%04x class=0x%02x "
                           "BAR0=0x%08x BAR1=0x%08x\n",
                           bus, dev, fun, vendor, device, class_code,
                           bar0, bar1);
                }
            }
        }
    }

    printf("virtio-console probe: %u virtio PCI device(s), %u "
           "virtio-console device(s) found\n", found, consoles);
    if (consoles == 0) {
        printf("virtio-console probe: no virtio-console present "
               "(QEMU: add -device virtio-serial-pci)\n");
    }

    /*
     * El test pasa si el mecanismo IOPort funcionó (escaneo completo
     * sin errores de invocación): que haya o no un virtio-console en
     * esta corrida de QEMU es configuración, no un fallo del probe.
     * Con -device virtio-serial-pci la línea FOUND de arriba aparece.
     */
    test_check(io_errors == 0);

    vc_release_ioport_cap(env, &ioport_path);

    return sel4test_get_result();
}

DEFINE_TEST(VIRTIOCONSOLE001,
            "virtio-console: PCI discovery in userspace through IOPort caps",
            test_virtio_console_probe, true)

#endif /* CONFIG_ARCH_X86 */
