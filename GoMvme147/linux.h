//
//  linux.h
//  Mvme147
//
//  Linux/m68k loader (configuration lines LINUX_xxx, defaults in build_options.h, s82).
//
//  At the 147-Bug> prompt, the debugger command "linux" reads LINUX_KERNEL (vmlinux,
//  uncompressed ELF) and LINUX_INITRD, and builds in RAM:
//    - the kernel image, staged high in RAM (147Bug keeps its work area in low RAM, where
//      the kernel must run: it cannot be written there while 147Bug is alive),
//    - the bootinfo records right after the image (= at _end once moved),
//    - the initrd at the top of the memory given to Linux,
//    - a small 68k relay that masks interrupts, turns the caches off, moves the image to
//      its link address and jumps to the kernel entry.
//  The user then types "G <relay>" at the 147-Bug> prompt (or "linux go" in the debugger),
//  as a disk loader (vmelilo) would do after reading the files.
//
//  Created by Olivier De Smet on 16/12/2026. & Claude
//

#ifndef LINUX_H
#define LINUX_H

#include "types.h"
#include <stdbool.h>
#include <stddef.h>

// Builds everything in RAM (emulation must be stopped). Returns true and the relay
// address on success; msg receives a one-line summary (or the error).
bool Linux_Stage(DWORD *relay, char *msg, size_t len);

// LINUX_DIRECT (s80): called by System_Reset, after the CPU reset. Sets up what 147Bug
// would have left and Linux relies on (PCC vector base $40, SCC channel A transmitter for
// the early console), stages Linux and starts the relay: no 147Bug at all.
void Linux_DirectBoot(void);

// s82: build_options.h defaults of the LINUX_xxx configuration lines (before a config load)
void Linux_ConfigDefaults(void);

// s82: short description of a kernel file for the UI ("ELF 68k, 5.9 MB, entry 00002000",
// or the error). Cached on the path.
const char *Linux_KernelInfo(const char *path);

#endif /* LINUX_H */
