Motorola MVME 147 Emulator

Build from an old (~ 10 years old) code base and Claude help.

- 68030 optimized with Claude help. No real cache done (fail some 147Bug tests) (up to 500 MHz on an M4 Max)
- 68881/2 optimized with Claude help.
- Debugger
- Scc with 4 serials, on SDL emulated VT52 or ptty connection (screen)
- Serial 0 : console dumped on file if needed.
- Full Pcc chipset
- Partial Vme chipset, Vme ram is cached so no penalty for NetBSD
- Scsi tape as file SIMH compatible format, file modified in real time.
- Scsi disk (size multiple of 512 bytes, upto 8 GB ?), cd-rom, memory mapped or loaded in ram (don't forget to save !)
- Rtc & Bram: synchronised for NetBSD or os-9/68k
- Lance ethernet with libslirp configured as Qemu (ssh -p 2222 user@localhost, scp -P 2222 ... works from host, remote X display also)
- New : frame buffer inspired from [LINK](https://github.com/hha0x617/Em68030-Guest-NetBSD)
- Xcode project, it can be compiled from Build on Linux, NetBSD and MacOs, see Makefiles

You need to download the 147-Bug v2.42 image file somewhere, now works with 2.43, 2.44 and 2.50 versions

You need to install SDL3 and libslirp.

On mac, for SDL3 use a framework and for libslirp you can compile it yoursel -> /usr/local/lib

Main window :
- left click : show next serial SDL emulated VT100 terminal (0(console) -> 1 -> 2-> 3 -> 0 ...)
- right click : ui for configuration
- CTRL F10 : show debugger window
- CTRL F11 : show frame buffer window (SHIFT-CTRL-V -> paste on wscons or X11)
- CTRL F12 : toggle turbo mode (on an M4 Max -> upto 500-600 MHz)
  
NetBSD 11.1 mvme68k: (infos in Doc and Wiki)
- patch the BOOTST file in TAPEIMAGE (change 0x30 at offset 0x19C to 0x38) to allow the loading of the whole kernel.
- build tape with mixtape.py with 8192 block size
- need a patch to avoid a race condition for serial (boot NetBSD with serial at 1200 Baud to avoid it)
- with 4 KB pages, ram upto 768 MB, 1536 MB with 8 KB pages(change in kernel).
- patch for kernel to allow 3 GB+ ram (Lance buffers not allocated otherwise).
- patch for kernel to support frame-buffer, mouse, keyboard as a classic wscons.
- use mac68k Xserver.tgz for using X11R7 with the frame-buffer.
- patched kernels can be downloaded ([LINK](https://drive.google.com/file/d/1htGGnGbQGTyjnjATQKfy1WrrTLyJd5Lz/view?usp=sharing)).
  - Serial patch (can use all serial speeds)
  - Frame buffer patch, 4KB or 8KB pages.
- configuration file for NetBSD install given (create an image disk of 300 MB for a minimal install)
- tape for booting ([LINK](https://drive.google.com/file/d/1aQ6Qcu8-FypZ0qqRlF8g4QusZuZ5owLC/view?usp=sharing))
- to use wsconsole add wscons=YES in /etc/rc.conf, see etc_ttys.txt for ttys config
- for ptty copy/paste, add kern.tty.qsize=16384 in /etc/sysctl.conf
  
OS-9/68k: use sdk_v12 files (find them yourself ...) (info in wiki)
- not very well tested, it boot and can be used on terminals see wiki

System V/68 R3v7 
- now ok, boot from tape is ok, install on hard drive too
- network not tested, lack of tape.

Last release:
- performance update : serial/lance ...

