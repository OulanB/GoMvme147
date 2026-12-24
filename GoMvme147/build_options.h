//
//  build_options.h
//  Mvme147
//
//  Created by Olivier De Smet on 27/11/2026. & Claude
//
//  Compile-time options shared by the whole emulator (included by system.h).
//
//  TRACE_MODE: one switch for a deterministic run (TRACE_HASH non-regression traces).
//  It enables:
//    - TRACE_HASH : state hash written / compared (see system.c, MVME_TRACE_* variables)
//    - RTC_FIXED  : the MK48T02 starts at a fixed date and follows emulated time (io.c)
//    - NET_OFF    : no host network engine, the wire stays empty (net.c)
//    - a frozen configuration (System_TraceConfig, system.c), applied after every
//      configuration load and every UI change, whatever the config file says:
//      turbo off (also F12), no framebuffer, disks in RAM copy, the four serial
//      ports on SDL only (no pty). Since s84 everything else (CPUFREQ, RAM, RAML,
//      ROM banks, RTC_BASE, SERIAL_BAUD, LINUX_*) comes from the configuration file
//      of the reference, chosen with MVME_CONFIG, unless a TRACE_* override below
//      is defined.
//  Still up to the user: no keyboard input, disks and config not saved between runs.
//  Regression runs: tools/regress.sh (headless, MVME_TRACE_FAST, MVME_TRACE_EXIT).
//
//  Each option can also be enabled on its own below, without TRACE_MODE.
//

#ifndef BUILD_OPTIONS_H
#define BUILD_OPTIONS_H

// #define TRACE_MODE

// #define TRACE_HASH
// #define RTC_FIXED 1795608000                 // 2026-11-25 12:00:00 UTC (seconds since 1970)
// #define NET_OFF

// Frequency cap while 147Bug runs (Hz): 147Bug 2.43 checks that the MK48T02 seconds advance
// within a loop count calibrated for real boards, while the RTC follows host time; above
// about 31 MHz the check times out and 147Bug stops the clock (ST bit). 25 MHz here is seen
// as a 33 MHz 68030 by the 147Bug frequency measurement. Not applied in TRACE_MODE.
// Comment out to run 147Bug at CPUFREQ.
#define BUG_FREQ_MAX        25000000

// ----------------------------------------------------------------------------
//  Linux/m68k loader (linux.c, always built since s82): defaults of the configuration lines
//  LINUX_KERNEL, LINUX_INITRD, LINUX_CMDLINE (used when the file has no such line); the
//  other lines (LINUX_BOOT, LINUX_MEM_MAX) default to 0. Debugger command "linux [go]" at
//  the 147-Bug> prompt, or LINUX_BOOT 1 / the "Linux" window of the UI.
// ----------------------------------------------------------------------------
#define LINUX_KERNEL        "~/MVME/Linux/vmlinuxfb"            // uncompressed ELF (not vmlinux.gz)
#define LINUX_INITRD        ""                                  // "" : none
#define LINUX_CMDLINE       "earlyprintk keep_bootcon console=tty0 lpj=48640 root=/dev/sda rw"

// ----------------------------------------------------------------------------
//  Optional overrides of the TRACE_MODE configuration (s84: off, the configuration file
//  of each reference decides; ref5 uses Ref/mvme147_netbsd.config: 200 MHz, 32 MB, no
//  VME RAM, RTC_BASE 1968, 147Bug 2.42 + vxbbe2)
// ----------------------------------------------------------------------------
// #define TRACE_CPUFREQ       200              // MHz (System.freq is in Hz)
// #define TRACE_RAM_KB        32768            // on-board RAM: 32 MB
// #define TRACE_RAML_KB       0                // no VME RAM (faster NetBSD start-up)
// #define TRACE_RTC_BASE      1968             // year base of the MK48T02
// #define TRACE_SERIAL_BAUD   115200           // otherwise SERIAL_BAUD of the config file
// ROM files of the reference (otherwise the ROM_BANKx lines of the config file; the reference
// was recorded with 147Bug 2.42 in bank 1 and the VxWorks boot ROM vxbbe2 in bank 2)
// #define TRACE_ROM_BANK1     "~/MVME/Roms/bug242_147.bin"
// #define TRACE_ROM_BANK2     "~/MVME/Roms/vxbbe2.bin"

// ----------------------------------------------------------------------------
//  Default file names (an environment variable, when set, takes precedence)
// ----------------------------------------------------------------------------
#ifdef TRACE_MODE
#define CONFIG_FILE_DEFAULT     "~/MVME/Ref/mvme147_netbsd.config"                          // configuration file loaded at start-up (MVME_CONFIG overrides it)
#else
// #define CONFIG_FILE_DEFAULT     "~/MVME/mvme147_linux_net.config"                          // configuration file loaded at start-up
#define CONFIG_FILE_DEFAULT     "~/MVME/mvme147_netbsd_20GBMP.config"                          // configuration file loaded at start-up
// #define CONFIG_FILE_DEFAULT     "~/MVME/mvme147_OS9.config"                          // configuration file loaded at start-up
#endif
#define CONFIG_FILE_FALLBACK    "./mvme147.config"                                      // used if CONFIG_FILE_DEFAULT cannot be expanded
#define TRACE_FILE_DEFAULT      "~/MVME/mvme147_trace_hash.txt"            // MVME_TRACE_FILE
#define TRACE_REF_DEFAULT       "~/MVME/Ref/mvme147_trace_hash_ref5.txt"   // MVME_TRACE_REF (NULL: no comparison)
#define TRACE_SHIFT_DEFAULT     24                                                      // MVME_TRACE_SHIFT
#define OPSTATS_FILE_DEFAULT    "opstats.txt"                                           // MVME_OPSTATS (PROFILE_OPS)
#define POLLSTATS_FILE_DEFAULT  "pollstats.txt"                                         // MVME_POLLSTATS (PROFILE_POLL)

// ----------------------------------------------------------------------------
#ifdef TRACE_MODE
#ifndef TRACE_HASH
#define TRACE_HASH
#endif
#ifndef RTC_FIXED
#define RTC_FIXED 1795608000                    // 2026-11-25 12:00:00 UTC
#endif
#ifndef NET_OFF
#define NET_OFF
#endif
#endif

#endif /* BUILD_OPTIONS_H */
