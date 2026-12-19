Built-in Em68030 / GoMvme147 framebuffer and input drivers for Linux/m68k (MVME147).
Based on Em68030-Guest-Linux (hha0x617, GPL-2.0-only), adapted for GoMvme147.

  ./install-em68030-drivers.sh /path/to/linux

Kernel options (in addition to the usual ones):
  CONFIG_VT=y CONFIG_VT_CONSOLE=y CONFIG_FB=y CONFIG_FB_SIMPLE=y
  CONFIG_FRAMEBUFFER_CONSOLE=y CONFIG_FONTS=y CONFIG_FONT_8x16=y
  CONFIG_INPUT=y CONFIG_INPUT_EVDEV=y
Emulator: FRAMEBUFFER 1024x768x16 (or x32; 8 bpp is refused).
Command line: earlyprintk keep_bootcon console=tty0 lpj=48640 root=/dev/sda rw
