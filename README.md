# Notification Blocker (PS5 10.20)

This is an experimental **resident, best-effort process monitor**. It scans the visible process table once per second and attempts to patch `sceKernelSendNotificationRequest` in processes whose `libkernel` module exports that symbol.

- Firmware family: 10.20 (`0x10200000`; low build-suffix bits are ignored, so `0x10200006` is accepted).
- The payload stays running and continues scanning; terminate it to stop future scans.
- It checks `libkernel.sprx`, `libkernel_sys.sprx`, and `libkernel_web.sprx`.
- Processes that cannot be inspected or patched, or that do not expose the symbol, are skipped. They are checked again on later scans.
- A process may send a notification before the next scan catches it.
- This is not a kernel-wide hook and does not guarantee coverage of protected or hidden processes.

**Stability warning:** modifying executable code in another live process can race with threads executing that function. This is experimental and may crash an affected application or the console. Test only when prepared to reboot and relaunch the payload.

The payload's own notifications are also suppressed once its own process is patched. The monitor must remain running for repeated scans.
