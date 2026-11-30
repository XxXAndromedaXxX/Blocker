/*
 * Notification_Blocker
 *
 * Resident process monitor for PS5 firmware 10.20.
 * Periodically enumerates processes and installs a process-local
 * sceKernelSendNotificationRequest stub wherever libkernel exposes it.
 *
 * This is intentionally best-effort: processes that deny access, do not
 * expose the symbol, or exit during a scan are skipped and retried later.
 * The monitor remains alive until it is terminated.
 */
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/sysctl.h>
#include <sys/proc.h>
#include <sys/user.h>

#include <ps5/kernel.h>
#include <ps5/klog.h>

#define TARGET_FW_VERSION 0x10200000u
#define FW_VERSION_MASK   0xffff0000u
#define SCAN_INTERVAL_SEC 1

/* x86-64: mov eax, 0 ; ret ; nop ; nop */
#define BLOCK_STUB 0x9090C300000000B8ULL

static const char *const libkernel_names[] = {
    "libkernel.sprx",
    "libkernel_sys.sprx",
    "libkernel_web.sprx",
};

static int
patch_process(pid_t pid)
{
    uint32_t handle = 0;
    intptr_t address;
    long page_size;
    uintptr_t page_address;
    int original_protection;
    size_t i;
    uint64_t current = 0;
    uint64_t stub = BLOCK_STUB;
    const char *found_name = NULL;

    if (pid <= 0)
        return 0;

    for (i = 0; i < sizeof(libkernel_names) / sizeof(libkernel_names[0]); i++) {
        if (kernel_dynlib_handle(pid, libkernel_names[i], &handle) == 0) {
            found_name = libkernel_names[i];
            break;
        }
    }
    if (found_name == NULL)
        return 0;

    address = kernel_dynlib_dlsym(pid, handle,
                                  "sceKernelSendNotificationRequest");
    if (address == 0)
        return 0;

    if (((uintptr_t)address & (sizeof(uint64_t) - 1)) != 0)
        return -6;

    if (kernel_proc_copyout(pid, address, &current, sizeof(current)) == 0 &&
        current == BLOCK_STUB)
        return 2;

    page_size = sysconf(_SC_PAGESIZE);
    if (page_size <= 0)
        return -1;

    page_address = (uintptr_t)address & ~((uintptr_t)page_size - 1);
    original_protection = kernel_get_vmem_protection(
        pid, (intptr_t)page_address, (size_t)page_size);
    if (original_protection < 0)
        return -2;

    if (kernel_mprotect(pid, (intptr_t)page_address, (size_t)page_size,
                        original_protection | PROT_READ | PROT_WRITE | PROT_EXEC) != 0)
        return -3;

    if (kernel_proc_copyin(pid, &stub, address, sizeof(stub)) != 0) {
        (void)kernel_mprotect(pid, (intptr_t)page_address, (size_t)page_size,
                              original_protection);
        return -4;
    }

    if (kernel_mprotect(pid, (intptr_t)page_address, (size_t)page_size,
                        original_protection) != 0)
        return -5;

    klog_printf("[Notification_Blocker] Patched PID=%d via %s at 0x%llx\n",
                (int)pid, found_name, (unsigned long long)(uintptr_t)address);
    return 1;
}

static int
scan_processes(void)
{
    int mib[4] = { CTL_KERN, KERN_PROC, KERN_PROC_PROC, 0 };
    size_t size = 0;
    void *buffer = NULL;
    int patched = 0;
    int already = 0;
    int examined = 0;

    if (sysctl(mib, 4, NULL, &size, NULL, 0) != 0 || size == 0) {
        klog_printf("[Notification_Blocker] Process-list size query failed.\n");
        return -1;
    }

    buffer = malloc(size);
    if (buffer == NULL) {
        klog_printf("[Notification_Blocker] Out of memory for process list (%zu bytes).\n", size);
        return -1;
    }

    if (sysctl(mib, 4, buffer, &size, NULL, 0) != 0) {
        free(buffer);
        buffer = NULL;
        size = 0;
        if (sysctl(mib, 4, NULL, &size, NULL, 0) != 0 || size == 0)
            return -1;
        buffer = malloc(size);
        if (buffer == NULL)
            return -1;
        if (sysctl(mib, 4, buffer, &size, NULL, 0) != 0) {
            free(buffer);
            return -1;
        }
    }

    for (char *cursor = (char *)buffer; cursor < (char *)buffer + size; ) {
        struct kinfo_proc *info = (struct kinfo_proc *)cursor;
        int result;

        if (info->ki_structsize == 0 ||
            cursor + info->ki_structsize > (char *)buffer + size)
            break;

        cursor += info->ki_structsize;
        if (info->ki_pid <= 0)
            continue;

        examined++;
        result = patch_process(info->ki_pid);
        if (result == 1)
            patched++;
        else if (result == 2)
            already++;
    }

    free(buffer);
    klog_printf("[Notification_Blocker] Scan complete: processes=%d newly_patched=%d already_patched=%d\n",
                examined, patched, already);
    return patched;
}

int
main(void)
{
    uint32_t fw_version = kernel_get_fw_version();

    klog_printf("[Notification_Blocker] Resident monitor starting. PID=%d\n",
                (int)getpid());
    klog_printf("[Notification_Blocker] Firmware value: 0x%08x (target family 0x%08x)\n",
                fw_version, TARGET_FW_VERSION);

    if ((fw_version & FW_VERSION_MASK) != TARGET_FW_VERSION) {
        klog_printf("[Notification_Blocker] ERROR: unsupported firmware family; exiting.\n");
        return 1;
    }

    klog_printf("[Notification_Blocker] Monitoring visible processes every %d second(s).\n",
                SCAN_INTERVAL_SEC);

    for (;;) {
        (void)scan_processes();
        sleep(SCAN_INTERVAL_SEC);
    }

    return 0;
}
