//
//  linux.c
//  Mvme147
//
//  Linux/m68k loader for the MVME147 (LINUX_xxx configuration lines, s82): see linux.h.
//
//  Bootinfo (arch/m68k/include/uapi/asm/bootinfo.h, bootinfo-vme.h): a list of records
//  { be16 tag, be16 size (whole record), data } ending with BI_LAST, placed right after
//  the kernel image (setup_mm.c parses it at _end; head.S reads it before the MMU is on).
//
//  Memory layout built by Linux_Stage (physical = virtual for Linux on MVME147, RAM at 0):
//
//    0          lo (link address of the first PT_LOAD, 0x1000)        hi (= _end)
//    | 147Bug   | final place of the kernel, written by the relay     | bootinfo
//    ...
//    relay      staged image: kernel lo..hi + bootinfo                 initrd     top
//
//  top = memory given to Linux (min(RAM, LINUX_MEM_MAX MB, 3 GB)), lowered below the 147Bug stack
//  when that stack is in the upper half of it.
//
//  Created by Olivier De Smet on 16/12/2026. & Claude
//

#include "system.h"

#include "linux.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifndef LINUX_KERNEL
#define LINUX_KERNEL    ""
#endif
#ifndef LINUX_INITRD
#define LINUX_INITRD    ""
#endif
#ifndef LINUX_CMDLINE
#define LINUX_CMDLINE   ""
#endif
// Memory given to Linux: all the emulated RAM, capped at LINUX_MEM_CAP. RAM is mapped 1:1
// (PAGE_OFFSET 0), vmalloc sits between the end of RAM + 8 MB and KMAP_START (0xD0000000),
// and the MVME147 transparent translation covers 0xE0000000-0xFFFFFFFF (I/O, PROM):
// 3 GB leaves ~248 MB of vmalloc. LINUX_MEM_MAX (configuration, MB) lowers it.
#define LINUX_MEM_CAP   0xC0000000

// bootinfo tags and values (uapi/asm/bootinfo.h, bootinfo-vme.h)
#define BI_LAST             0x0000
#define BI_MACHTYPE         0x0001
#define BI_CPUTYPE          0x0002
#define BI_FPUTYPE          0x0003
#define BI_MMUTYPE          0x0004
#define BI_MEMCHUNK         0x0005
#define BI_RAMDISK          0x0006
#define BI_COMMAND_LINE     0x0007
#define BI_RNG_SEED         0x0008
#define BI_VME_TYPE         0x8000

#define MACH_MVME147        6
#define CPU_68030           (1 << 1)
#define FPU_68881           (1 << 0)
#define FPU_68882           (1 << 1)
#define MMU_68030           (1 << 1)
#define VME_TYPE_MVME147    0x0147
#define BOOTINFOV_MAGIC     0x4249561A
#define CL_SIZE             256         // kernel command line limit (uapi/asm/setup.h)

#define RELAY_SIZE          0x100       // room reserved for the relay code

static bool direct = false;             // Linux_DirectBoot in progress (messages)
#define STACK_MARGIN        0x10000     // kept free under the 147Bug stack

// ----------------------------------------------------------------------------
//  helpers
// ----------------------------------------------------------------------------
static DWORD be32(const BYTE *p) { return ((DWORD)p[0] << 24) | ((DWORD)p[1] << 16) | ((DWORD)p[2] << 8) | p[3]; }
static WORD  be16(const BYTE *p) { return (WORD)((p[0] << 8) | p[1]); }
static void  put32(BYTE *p, DWORD v) { p[0] = (BYTE)(v >> 24); p[1] = (BYTE)(v >> 16); p[2] = (BYTE)(v >> 8); p[3] = (BYTE)v; }
static void  put16(BYTE *p, WORD v)  { p[0] = (BYTE)(v >> 8); p[1] = (BYTE)v; }

// whole file in memory (NULL on error, msg set)
static BYTE *load_file(const char *path, size_t *size, char *msg, size_t len) {
    char xpath[1024];
    FILE *f = fopen(expandPathOr(path, xpath), "rb");
    if (f == NULL) { snprintf(msg, len, "linux: cannot open %s", path); return NULL; }
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    BYTE *b = (n > 0) ? malloc((size_t)n) : NULL;
    if (b == NULL || fread(b, 1, (size_t)n, f) != (size_t)n) {
        snprintf(msg, len, "linux: cannot read %s", path);
        free(b);
        fclose(f);
        return NULL;
    }
    fclose(f);
    *size = (size_t)n;
    return b;
}

// bootinfo record: tag, data of dlen bytes, padded to 4 (the size counts the header)
static size_t bi_add(BYTE *bi, size_t pos, WORD tag, const void *data, size_t dlen) {
    size_t rsize = (4 + dlen + 3) & ~(size_t)3;
    put16(bi + pos, tag);
    put16(bi + pos + 2, (WORD)rsize);
    memset(bi + pos + 4, 0, rsize - 4);
    if (dlen) memcpy(bi + pos + 4, data, dlen);
    return pos + rsize;
}
static size_t bi_add32(BYTE *bi, size_t pos, WORD tag, DWORD v) {
    BYTE d[4];
    put32(d, v);
    return bi_add(bi, pos, tag, d, 4);
}
static size_t bi_add2x32(BYTE *bi, size_t pos, WORD tag, DWORD a, DWORD b) {
    BYTE d[8];
    put32(d, a);
    put32(d + 4, b);
    return bi_add(bi, pos, tag, d, 8);
}

// Bootinfo header of the kernel (head.S, at the start of .text): BOOTINFOV_MAGIC then
// (machine, version) pairs ended by 0. Warns if MVME147 is not in the list.
static void check_machine(const BYTE *text, size_t n, size_t scan) {
    for (size_t i = 0; i + 4 <= n && i < scan; i += 2) {
        if (be32(text + i) != BOOTINFOV_MAGIC) continue;
        for (size_t j = i + 4; j + 8 <= n; j += 8) {
            DWORD mach = be32(text + j);
            if (mach == 0) break;
            if (mach == MACH_MVME147) {
                fprintf(stderr, "linux: kernel built for MVME147 (bootinfo version %08X)\n", be32(text + j + 4));
                return;
            }
        }
        fprintf(stderr, "linux: WARNING: MVME147 is not in the kernel machine list\n");
        return;
    }
    fprintf(stderr, "linux: WARNING: no bootinfo header before the kernel entry\n");
}

// 68k relay (position dependent, built for its address): moves nlongs long words from
// src to dst (dst < src: forward copy is safe), then jumps to the kernel.
static size_t build_relay(BYTE *p, DWORD src, DWORD dst, DWORD nlongs, DWORD sp, DWORD entry) {
    size_t k = 0;
    put16(p + k, 0x46FC); put16(p + k + 2, 0x2700); k += 4;        // move.w  #$2700,sr
    put16(p + k, 0x203C); put32(p + k + 2, 0x00000808); k += 6;    // move.l  #$0808,d0   (CD | CI)
    put16(p + k, 0x4E7B); put16(p + k + 2, 0x0002); k += 4;        // movec   d0,cacr     (clear, both off)
    put16(p + k, 0x41F9); put32(p + k + 2, src); k += 6;           // lea     src,a0
    put16(p + k, 0x43F9); put32(p + k + 2, dst); k += 6;           // lea     dst,a1
    put16(p + k, 0x203C); put32(p + k + 2, nlongs); k += 6;        // move.l  #nlongs,d0
    put16(p + k, 0x22D8); k += 2;                                  // 1: move.l (a0)+,(a1)+
    put16(p + k, 0x5380); k += 2;                                  //    subq.l #1,d0
    put16(p + k, 0x66FA); k += 2;                                  //    bne.s  1b
    put16(p + k, 0x4FF9); put32(p + k + 2, sp); k += 6;            // lea     sp,a7
    put16(p + k, 0x4EF9); put32(p + k + 2, entry); k += 6;         // jmp     entry
    return k;
}

// ----------------------------------------------------------------------------
//  Linux_Stage
// ----------------------------------------------------------------------------
bool Linux_Stage(DWORD *relay, char *msg, size_t len) {
    MC680x0 *cpu = &System.Cpu;
    BYTE *elf = NULL, *ird = NULL;
    size_t esize = 0, isize = 0;
    bool ok = false;

    if (cpu->TC.l & 0x80000000) {
        snprintf(msg, len, "linux: MMU enabled (TC %08X): not at the 147-Bug> prompt", cpu->TC.l);
        return false;
    }
    if (!direct && (cpu->PC < 0xFF800000 || cpu->PC >= 0xFF840000))
        fprintf(stderr, "linux: WARNING: PC %08X is not in 147Bug\n", cpu->PC);

    // ---- kernel: ELF32 big-endian, 68k, executable
    const char *kpath = System.linuxKernel;
    if (kpath[0] == 0) { snprintf(msg, len, "linux: no kernel (LINUX_KERNEL)"); return false; }
    elf = load_file(kpath, &esize, msg, len);
    if (elf == NULL) return false;
    if (esize >= 2 && elf[0] == 0x1F && elf[1] == 0x8B) {
        snprintf(msg, len, "linux: %s is gzipped: gunzip it (vmlinux ELF expected)", kpath);
        goto out;
    }
    if (esize < 52 || memcmp(elf, "\177ELF", 4) || elf[4] != 1 || elf[5] != 2 || be16(elf + 18) != 4) {
        snprintf(msg, len, "linux: %s is not a 68k ELF32 big-endian file", kpath);
        goto out;
    }
    DWORD entry = be32(elf + 24);
    DWORD phoff = be32(elf + 28);
    WORD  phentsize = be16(elf + 42);
    WORD  phnum = be16(elf + 44);
    if (phnum == 0 || phentsize < 32 || (size_t)phoff + (size_t)phnum * phentsize > esize) {
        snprintf(msg, len, "linux: bad ELF program headers");
        goto out;
    }

    DWORD lo = 0xFFFFFFFF, hi = 0;
    for (int i = 0; i < phnum; i++) {
        const BYTE *ph = elf + phoff + (size_t)i * phentsize;
        if (be32(ph) != 1) continue;                    // PT_LOAD only
        DWORD paddr = be32(ph + 12), memsz = be32(ph + 20);
        if (memsz == 0) continue;
        if (paddr < lo) lo = paddr;
        if (paddr + memsz > hi) hi = paddr + memsz;
    }
    if (lo >= hi) { snprintf(msg, len, "linux: no PT_LOAD segment"); goto out; }
    if (hi & 1)
        fprintf(stderr, "linux: WARNING: odd _end %08X\n", hi);
    if (entry < lo || entry >= hi) {                    // no usable e_entry: start of the image (_stext)
        fprintf(stderr, "linux: ELF entry %08X outside the image, using %08X\n", entry, lo);
        entry = lo;
    }

    // ---- initrd (optional)
    if (System.linuxInitrd[0]) {
        ird = load_file(System.linuxInitrd, &isize, msg, len);
        if (ird == NULL) goto out;
    }

    // ---- memory given to Linux, top of the staging area
    DWORD mem = System.ramMax;
    if (System.linuxMemMax && (mem >> 20) > System.linuxMemMax)
        mem = System.linuxMemMax << 20;
    if (mem > LINUX_MEM_CAP) mem = LINUX_MEM_CAP;
    mem &= ~(DWORD)0xFFFFF;                             // whole MB
    DWORD top = mem;
    DWORD bsp = cpu->R[15].l;                           // 147Bug stack: keep it alive until G
    if (bsp < mem && bsp > mem / 2)
        top = ((bsp & ~(DWORD)0xFFF) - STACK_MARGIN);

    // ---- bootinfo
    BYTE bi[1024];
    size_t bn = 0;
    char cmdline[CL_SIZE];
    snprintf(cmdline, sizeof(cmdline), "%s", System.linuxCmdline);
    if (strlen(System.linuxCmdline) >= CL_SIZE)
        fprintf(stderr, "linux: WARNING: command line truncated to %d characters\n", CL_SIZE - 1);

    DWORD ird_addr = 0;
    if (ird) {
        if (isize > top) { snprintf(msg, len, "linux: initrd too large"); goto out; }
        ird_addr = (top - (DWORD)isize) & ~(DWORD)0x1FFF;
    }

    bn = bi_add32(bi, bn, BI_MACHTYPE, MACH_MVME147);
    bn = bi_add32(bi, bn, BI_CPUTYPE, CPU_68030);
    if (System.is68881)
        bn = bi_add32(bi, bn, BI_FPUTYPE, System.is68882 ? FPU_68882 : FPU_68881);
    bn = bi_add32(bi, bn, BI_MMUTYPE, MMU_68030);
    bn = bi_add32(bi, bn, BI_VME_TYPE, VME_TYPE_MVME147);
    bn = bi_add2x32(bi, bn, BI_MEMCHUNK, 0, mem);
    if (ird)
        bn = bi_add2x32(bi, bn, BI_RAMDISK, ird_addr, (DWORD)isize);
    bn = bi_add(bi, bn, BI_COMMAND_LINE, cmdline, strlen(cmdline) + 1);
    {
        BYTE seed[2 + 32];                              // BI_RNG_SEED: be16 length, then the bytes
        put16(seed, 32);
#ifdef TRACE_MODE
        srand(0x147u);                                  // s84: fixed seed, the run must be deterministic
#else
        srand((unsigned)time(NULL) ^ (unsigned)System.cycles);
#endif
        for (int i = 0; i < 32; i++) seed[2 + i] = (BYTE)(rand() >> 7);
        bn = bi_add(bi, bn, BI_RNG_SEED, seed, sizeof(seed));
    }
    put16(bi + bn, BI_LAST); put16(bi + bn + 2, 4); bn += 4;

    // ---- staged image: kernel lo..hi then bootinfo, long-word multiple
    DWORD img = ((hi - lo) + (DWORD)bn + 3) & ~(DWORD)3;
    DWORD base = ird ? ird_addr : top;
    if (base < img + RELAY_SIZE) { snprintf(msg, len, "linux: not enough RAM"); goto out; }
    DWORD stg = (base - img) & ~(DWORD)0xFFF;
    DWORD rly = stg - RELAY_SIZE;
    if (rly < lo + img) {
        snprintf(msg, len, "linux: not enough RAM (kernel %u KB, initrd %u KB, memory %u KB)",
                 (hi - lo) >> 10, (DWORD)(isize >> 10), mem >> 10);
        goto out;
    }

    BYTE *ram = System.ram;
    memset(ram + stg, 0, img);                          // bss included
    for (int i = 0; i < phnum; i++) {
        const BYTE *ph = elf + phoff + (size_t)i * phentsize;
        if (be32(ph) != 1) continue;
        DWORD off = be32(ph + 4), paddr = be32(ph + 12), filesz = be32(ph + 16), memsz = be32(ph + 20);
        if (memsz == 0) continue;
        if ((size_t)off + filesz > esize || filesz > memsz) {
            snprintf(msg, len, "linux: bad PT_LOAD segment %d", i);
            goto out;
        }
        memcpy(ram + stg + (paddr - lo), elf + off, filesz);
    }
    // header at _stext, the start of .text (7.4: $1000, ELF entry $2000; the first PT_LOAD
    // starts at 0 with the ELF headers): searched from the start of the image to the entry
    check_machine(ram + stg, hi - lo, (entry - lo) + 64);
    memcpy(ram + stg + (hi - lo), bi, bn);
    if (ird)
        memcpy(ram + ird_addr, ird, isize);

    DWORD sp = (lo >= 0x800) ? lo : rly;                // stack under the kernel (147Bug area, free by then)
    memset(ram + rly, 0, RELAY_SIZE);
    build_relay(ram + rly, stg, lo, img / 4, sp, entry);

    fprintf(stderr, "linux: kernel  %08X-%08X entry %08X (staged at %08X)\n", lo, hi, entry, stg);
    fprintf(stderr, "linux: bootinfo at %08X (%u bytes), memory %u KB\n", hi, (unsigned)bn, mem >> 10);
    if (ird)
        fprintf(stderr, "linux: initrd  %08X-%08X (%u KB)\n", ird_addr, ird_addr + (DWORD)isize, (DWORD)(isize >> 10));
    fprintf(stderr, "linux: command line \"%s\"\n", cmdline);
    if (!direct)
        fprintf(stderr, "linux: at the 147-Bug> prompt type:  G %08X\n", rly);

    snprintf(msg, len, "linux staged: type G %08X at the 147-Bug> prompt (or: linux go)", rly);
    *relay = rly;
    System.linuxRunning = true;                         // kernel text below $8000 is not 147Bug
    ok = true;
out:
    free(elf);
    free(ird);
    return ok;
}

// ----------------------------------------------------------------------------
//  Linux_DirectBoot (s80): Linux at every reset (power-up, UI RESET, SYSRESET), no 147Bug.
//  After the reset the devices are in their reset state; Linux only needs, from what
//  147Bug sets up:
//   - PCC interrupt vector base $40 (the MVME147 IRQ numbers assume it; reset value 0);
//   - SCC channel A transmitter enabled (early console: polls RR0 Tx empty, writes data);
//  VME master access is allowed after reset (master_addr_mod 0, only $80 forbids it),
//  the LANCE address is in the BBRAM (BRAM lines), the MK48T02 runs. CPU: supervisor,
//  MMU off, caches off; the relay does the rest (copy to the link address, jump).
// ----------------------------------------------------------------------------
void Linux_DirectBoot(void) {
    static const BYTE scc_a[][2] = {
        { 4, 0x44 },        // x16 clock, 1 stop bit, no parity
        { 3, 0xC1 },        // Rx 8 bits, Rx enable
        { 5, 0xEA },        // DTR, Tx 8 bits, Tx enable, RTS
        { 1, 0x00 },        // no interrupt (the early console polls)
    };
    DWORD relay;
    char msg[160];

    Pcc_Write(0x2D, 0x40);                              // interrupt vector base
    for (size_t i = 0; i < sizeof(scc_a) / sizeof(scc_a[0]); i++) {
        Serial_Write(&System.Io.Serial1, 2, scc_a[i][0]);   // channel A control: pointer
        Serial_Write(&System.Io.Serial1, 2, scc_a[i][1]);   // value
    }

    direct = true;
    bool ok = Linux_Stage(&relay, msg, sizeof(msg));
    direct = false;
    if (!ok) {
        fprintf(stderr, "%s\nlinux: direct boot failed, 147Bug starts\n", msg);
        return;
    }
    System.Cpu.PC = relay;                              // relay: SR $2700, caches off, copy, jmp
    fprintf(stderr, "linux: direct boot (no 147Bug), relay at %08X\n", relay);
}

// ----------------------------------------------------------------------------
//  configuration defaults and UI information (s82)
// ----------------------------------------------------------------------------
void Linux_ConfigDefaults(void) {
    System.linuxBoot = false;
    System.linuxMemMax = 0;
    snprintf(System.linuxKernel, sizeof(System.linuxKernel), "%s", LINUX_KERNEL);
    snprintf(System.linuxInitrd, sizeof(System.linuxInitrd), "%s", LINUX_INITRD);
    snprintf(System.linuxCmdline, sizeof(System.linuxCmdline), "%s", LINUX_CMDLINE);
}

const char *Linux_KernelInfo(const char *path) {
    static char last[1024] = { 1, 0 };          // never a real path: first call computes
    static char info[96];
    if (strcmp(path, last) == 0) return info;
    snprintf(last, sizeof(last), "%s", path);
    if (path[0] == 0) { snprintf(info, sizeof(info), "no kernel"); return info; }

    char xpath[1024];
    FILE *f = fopen(expandPathOr(path, xpath), "rb");
    if (f == NULL) { snprintf(info, sizeof(info), "file not found"); return info; }
    BYTE h[52];
    size_t n = fread(h, 1, sizeof(h), f);
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fclose(f);
    if (n >= 2 && h[0] == 0x1F && h[1] == 0x8B)
        snprintf(info, sizeof(info), "gzipped: gunzip it (vmlinux expected)");
    else if (n < 52 || memcmp(h, "\177ELF", 4) || h[4] != 1 || h[5] != 2 || be16(h + 18) != 4)
        snprintf(info, sizeof(info), "not a 68k ELF32 big-endian file");
    else
        snprintf(info, sizeof(info), "ELF 68k, %.1f MB, entry %08X", size / 1048576.0, be32(h + 24));
    return info;
}
