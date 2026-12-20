Runtime Android (android-x86 9 + Houdini ARM bridge)
----------------------------------------------------
- android-x86-9.0-r2-houdini.iso : system.sfs rebuilt with Houdini
  (houdini9_y/z.sfs + enable_nativebridge) injected, xz-compressed.
  Boot-tested: reached boot_completed=1 under QEMU TCG.
- kernel / initrd.img : direct-kernel boot pair taken from the same ISO;
  initrd is patched (no interactive y/n prompt, auto data disk via
  DATA=/dev/block/vda, SRC auto-detect).

These three files must stay together in this folder.
The launcher passes -kernel/-initrd from here and attaches the ISO as a
read-only second virtio disk (proven configuration).
