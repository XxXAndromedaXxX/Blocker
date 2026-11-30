/*
 * Notification_Blocker
 *
 * Installs a process-local entry-point patch for
 * sceKernelSendNotificationRequest. This suppresses payload notifications
 * routed through libkernel in the process hosting this payload.
 *
 * Target: PS5 firmware 10.20 (SDK kernel offset support).
 */
#include <stdint.h>
#include <stddef.h>
#include <unistd.h>
#include <sys/mman.h>

#include <ps5/kernel.h>

#define TARGET_FW_VERSION 0x01020000u

/*
 * x86-64: mov eax, 0 ; ret ; nop ; nop
 * An aligned 64-bit store makes the entry replacement indivisible.
 */
#define BLOCK_STUB 0x9090C300000000B8ULL

int
main(void) {
    const pid_t pid = getpid();
    uint32_t libkernel_handle = 0;
    intptr_t function_address;
    long page_size;
    uintptr_t page_address;
    int original_protection;

    /* Do not apply SDK kernel offsets to an unverified firmware. */
    if (kernel_get_fw_version() != TARGET_FW_VERSION) {
        return 1;
    }

    if (kernel_dynlib_handle(pid, "libkernel.sprx", &libkernel_handle) != 0) {
        return 2;
    }

    function_address = kernel_dynlib_dlsym(
        pid, libkernel_handle, "sceKernelSendNotificationRequest"
    );
    if (function_address == 0) {
        return 3;
    }

    /* Refuse an unaligned entry rather than perform a torn multi-byte patch. */
    if (((uintptr_t)function_address & (sizeof(uint64_t) - 1)) != 0) {
        return 4;
    }

    page_size = sysconf(_SC_PAGESIZE);
    if (page_size <= 0) {
        return 5;
    }

    page_address = (uintptr_t)function_address &
                   ~((uintptr_t)page_size - 1);

    original_protection = kernel_get_vmem_protection(
        pid, (intptr_t)page_address, (size_t)page_size
    );
    if (original_protection < 0) {
        return 6;
    }

    if (kernel_mprotect(
            pid,
            (intptr_t)page_address,
            (size_t)page_size,
            original_protection | PROT_READ | PROT_WRITE | PROT_EXEC
        ) != 0) {
        return 7;
    }

    __atomic_store_n(
        (volatile uint64_t *)function_address,
        BLOCK_STUB,
        __ATOMIC_SEQ_CST
    );
    __builtin___clear_cache(
        (char *)function_address,
        (char *)function_address + sizeof(uint64_t)
    );

    /* Restore the page's previous permissions after installing the stub. */
    if (kernel_mprotect(
            pid,
            (intptr_t)page_address,
            (size_t)page_size,
            original_protection
        ) != 0) {
        return 8;
    }

    return 0;
}
