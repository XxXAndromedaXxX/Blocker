/*
 * Notification_Blocker
 *
 * Installs a process-local entry-point patch for
 * sceKernelSendNotificationRequest. This suppresses payload notifications
 * routed through libkernel in the process hosting this payload.
 *
 * Target: PS5 firmware 10.20 (SDK kernel offset support).
 *
 * Diagnostic output is written to the PS5 kernel log via klog_printf().
 * Read it with a /dev/klog viewer such as klogsrv.
 */
#include <stdint.h>
#include <stddef.h>
#include <unistd.h>
#include <sys/mman.h>

#include <ps5/kernel.h>
#include <ps5/klog.h>

#define TARGET_FW_VERSION 0x10200000u  /* 10.20 (0x01020000 would be 1.02) */
#define FW_VERSION_MASK   0xffff0000u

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
    uint32_t fw_version;
    static const char *const libkernel_names[] = {
        "libkernel.sprx",
        "libkernel_sys.sprx",
        "libkernel_web.sprx",
    };
    const char *libkernel_name = NULL;
    size_t i;

    klog_printf("[Notification_Blocker] Started. PID=%d\n", (int)pid);

    /* Do not apply SDK kernel offsets to an unverified firmware. */
    fw_version = kernel_get_fw_version();
    klog_printf("[Notification_Blocker] Firmware value: 0x%08x (expected 0x%08x)\n",
                fw_version, TARGET_FW_VERSION);
    /* The SDK encodes patch/build data in the low 16 bits (e.g. 10.20.0.6).
     * Compare the supported firmware family, not the full encoded value.
     */
    if ((fw_version & FW_VERSION_MASK) != TARGET_FW_VERSION) {
        klog_printf("[Notification_Blocker] ERROR 1: firmware mismatch; exiting.\n");
        return 1;
    }

    /* libkernel is loaded under different names depending on the process
     * (the SDK's own loader accepts all three), so try each in turn.
     */
    for (i = 0; i < sizeof(libkernel_names) / sizeof(libkernel_names[0]); i++) {
        klog_printf("[Notification_Blocker] Looking up %s...\n", libkernel_names[i]);
        if (kernel_dynlib_handle(pid, libkernel_names[i], &libkernel_handle) == 0) {
            libkernel_name = libkernel_names[i];
            break;
        }
    }
    if (libkernel_name == NULL) {
        klog_printf("[Notification_Blocker] ERROR 2: no libkernel module found "
                    "(tried libkernel.sprx, libkernel_sys.sprx, libkernel_web.sprx).\n");
        return 2;
    }
    klog_printf("[Notification_Blocker] Found %s, handle: 0x%08x\n",
                libkernel_name, libkernel_handle);

    klog_printf("[Notification_Blocker] Resolving sceKernelSendNotificationRequest...\n");
    function_address = kernel_dynlib_dlsym(
        pid, libkernel_handle, "sceKernelSendNotificationRequest"
    );
    if (function_address == 0) {
        klog_printf("[Notification_Blocker] ERROR 3: symbol lookup failed.\n");
        return 3;
    }
    klog_printf("[Notification_Blocker] Function address: 0x%llx\n",
                (unsigned long long)(uintptr_t)function_address);

    /* Refuse an unaligned entry rather than perform a torn multi-byte patch. */
    if (((uintptr_t)function_address & (sizeof(uint64_t) - 1)) != 0) {
        klog_printf("[Notification_Blocker] ERROR 4: function address is not 8-byte aligned.\n");
        return 4;
    }

    page_size = sysconf(_SC_PAGESIZE);
    if (page_size <= 0) {
        klog_printf("[Notification_Blocker] ERROR 5: sysconf(_SC_PAGESIZE) returned %ld.\n",
                    page_size);
        return 5;
    }

    page_address = (uintptr_t)function_address &
                   ~((uintptr_t)page_size - 1);

    klog_printf("[Notification_Blocker] Querying page protection at 0x%llx (size %ld)...\n",
                (unsigned long long)page_address, page_size);
    original_protection = kernel_get_vmem_protection(
        pid, (intptr_t)page_address, (size_t)page_size
    );
    if (original_protection < 0) {
        klog_printf("[Notification_Blocker] ERROR 6: get_vmem_protection returned %d.\n",
                    original_protection);
        return 6;
    }
    klog_printf("[Notification_Blocker] Original protection: 0x%x\n",
                original_protection);

    klog_printf("[Notification_Blocker] Enabling write access...\n");
    if (kernel_mprotect(
            pid,
            (intptr_t)page_address,
            (size_t)page_size,
            original_protection | PROT_READ | PROT_WRITE | PROT_EXEC
        ) != 0) {
        klog_printf("[Notification_Blocker] ERROR 7: mprotect enabling write access failed.\n");
        return 7;
    }

    klog_printf("[Notification_Blocker] Installing entry patch...\n");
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
    klog_printf("[Notification_Blocker] Restoring original page protection...\n");
    if (kernel_mprotect(
            pid,
            (intptr_t)page_address,
            (size_t)page_size,
            original_protection
        ) != 0) {
        klog_printf("[Notification_Blocker] ERROR 8: restoring page protection failed. Patch may already be installed.\n");
        return 8;
    }

    klog_printf("[Notification_Blocker] SUCCESS: patch installed and page protection restored.\n");
    return 0;
}
