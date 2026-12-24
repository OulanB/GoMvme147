//
//  bus.c
//  Mvme147
//
//  Created by Olivier De Smet on 12/01/2017. & Claude
//

#include <string.h>
#include <stdio.h>
#include <time.h>
#include <stdlib.h>

#include "system.h"

#ifndef CPU30_MT                                   // s98: cpu30_mt.c only takes the CPU accesses below
// ROM banks (MVME147 sockets): bank 1 FF800000-FF9FFFFF (147Bug), bank 2 FFA00000-FFBFFFFF
// (secondary: VxWorks boot ROM, OS-9 RomBug + ROM bootfile...). Each bank is a 2 MB buffer
// filled with FF and loaded from the file of the ROM_BANK1 / ROM_BANK2 configuration line
// (at most 2 MB). A bank without a file is not allocated (System.rom[b] == NULL) and reads FF.
// The files are raw images, bytes in 68k order (e.g. the 147Bug EPROM pair interleaved).

static char romLoaded[2][1024];                     // file actually loaded in each bank
static DWORD romSize[2];                            // bytes read from that file
static bool romDone[2];                             // bank set up at least once

static inline int rom_bank(DWORD addr) {            // addr in FF800000-FFBFFFFF
    return (addr >= ROM_BANK2_BASE) ? 1 : 0;
}

// (Re)load the banks whose ROM_BANKx file changed. Called at start-up and by
// System_Restart, emulation paused (the page caches are flushed by Cpu30_Reset).
void Bus_LoadRoms(void) {
    static const DWORD base[2] = { ROM_BANK1_BASE, ROM_BANK2_BASE };
    for (int b = 0; b < 2; b++) {
        const char *name = System.romFile[b];
        if (romDone[b] && (strcmp(name, romLoaded[b]) == 0))
            continue;                               // unchanged
        romDone[b] = true;
        free(System.rom[b]);
        System.rom[b] = NULL;
        romLoaded[b][0] = 0;
        romSize[b] = 0;
        if (name[0] == 0) {
            fprintf(stderr, "ROM bank %d (%08X): empty (reads FF)\n", b + 1, base[b]);
            continue;
        }
        char path[1024];
        if (!expandPath(name, path))
            snprintf(path, sizeof(path), "%s", name);
        FILE *f = fopen(path, "rb");
        if (f == NULL) {
            fprintf(stderr, "ROM bank %d (%08X): cannot open %s, bank left empty (reads FF)\n", b + 1, base[b], path);
            continue;
        }
        BYTE *m = malloc(ROM_BANK_SIZE);
        if (m == NULL) {
            fclose(f);
            fprintf(stderr, "ROM bank %d (%08X): out of memory, bank left empty (reads FF)\n", b + 1, base[b]);
            continue;
        }
        memset(m, 0xFF, ROM_BANK_SIZE);
        size_t n = fread(m, 1, ROM_BANK_SIZE, f);
        bool more = (fgetc(f) != EOF);
        fclose(f);
        System.rom[b] = m;
        romSize[b] = (DWORD)n;
        snprintf(romLoaded[b], sizeof(romLoaded[b]), "%s", name);
        fprintf(stderr, "ROM bank %d (%08X): %s, %zu bytes loaded%s\n", b + 1, base[b], path, n,
                more ? " (file larger than 2 MB: truncated)" : "");
    }
}

// UI: file loaded in bank b (0/1), NULL if the bank is empty; *size = bytes loaded
const char *Bus_RomLoaded(int b, DWORD *size) {
    *size = romSize[b];
    return System.rom[b] ? romLoaded[b] : NULL;
}

//################
//#
//#    Public functions
//#
//################
////////////////////////////////////////////////////////////////////////////////
//
//   Bus Commands: for mc68000
//      be carefull for endianness
//
////////////////////////////////////////////////////////////////////////////////

// for MMU translation

BYTE *GetPtrMEM30NOMMU(DWORD addr) {
    if (addr < System.ramMax) {     // RAM
        return &System.ram[addr];
    } else if (addr - System.fbBase < System.fbSize) {     // framebuffer (after the RAM)
        return &System.ram[addr];
    } else if ((addr >= ROM_BANK1_BASE) && (addr < ROM_END)) {     // ROM banks
        BYTE *img = System.rom[rom_bank(addr)];
        if (img)
            return &img[addr & (ROM_BANK_SIZE - 1)];
    }
    return NULL;
}
// true if addr is in the framebuffer VRAM: its write entries of the page cache carry PC30_VRAM
// (pc30_fill), so that putData30 sets Fb_Dirty (the inline put30 never matches them)
bool FbPtrMEM30NOMMU(DWORD addr) {
    return (addr - System.fbBase < System.fbSize);
}
bool RomPtrMEM30NOMMU(DWORD addr) {
    if (addr < System.ramMax) {     // RAM
        return false;
    } else if ((addr >= ROM_BANK1_BASE) && (addr < ROM_END)) {     // both ROM banks
        return true;
    }
    return false;
}

// Host pointer to [addr, addr+len[ if the WHOLE range is plain memory,
// readable without side effects and giving exactly the same result as ReadMEM30NOMMU:
// RAM (with the "no VME access" rule -> bus error beyond on-board RAM),
// or a loaded ROM bank (range within one bank). NULL otherwise (I/O, hole, empty bank, etc.).
//
BYTE *ReadPtrMEM30NOMMU(DWORD addr, DWORD len) {
    DWORD end = addr + len;                         // excluded
    if (end < addr) return NULL;                    // 32-bit overflow
    if (end <= System.ramMax) {                     // RAM
        if ((System.Io.Vme.r.master_addr_mod.b == 0x80) && (end > System.size_ramIN))
            return NULL;                            // VME RAM not accessible: bus error
        return &System.ram[addr];
    }
    if ((addr >= System.fbBase) && (end <= System.fbEnd) && System.fbSize) {    // framebuffer: as VME RAM
        if (System.Io.Vme.r.master_addr_mod.b == 0x80)
            return NULL;                            // VME not accessible: bus error
        return &System.ram[addr];
    }
    if ((addr >= ROM_BANK1_BASE) && (end <= ROM_END)) {               // ROM banks
        int b = rom_bank(addr);
        DWORD base = b ? ROM_BANK2_BASE : ROM_BANK1_BASE;
        if (System.rom[b] && (end - base <= ROM_BANK_SIZE))
            return &System.rom[b][addr - base];
    }
    return NULL;
}
#endif

//
// for read/write in CPU space (bug147 after Netbsd halt)
//
// CIR of the 68881/68882 (offsets A4-A0)
#define CIR_RESPONSE    0x00    // R  16
#define CIR_CONTROL     0x02    // W  16
#define CIR_SAVE        0x04    // R  16
#define CIR_RESTORE     0x06    // RW 16
#define CIR_OPWORD      0x08    // RW 16
#define CIR_COMMAND     0x0A    // W  16
#define CIR_CONDITION   0x0E    // W  16
#define CIR_OPERAND     0x10    // RW 32
#define CIR_REGSELECT   0x14    // R  16
#define CIR_INSTADDR    0x18    // W  32
#define CIR_OPADDR      0x1C    // RW 32

// returns false -> bus error
static bool CpuSpace_Read(CPU30 *c30, BYTE *a, DWORD addr, BYTE s) {
    fprintf(stderr, "CPU space Read at %08X:%d\n", addr, s);
    switch ((addr >> 16) & 0xF) {
        case 0x2:                                   // coprocesseur
            if ((((addr >> 13) & 7) == 1) && System.is68881) {
                switch (addr & 0x1F) {
                    case CIR_RESPONSE:  *(WORD *)(a) = 0x0802; return true;   // Null, idle, done
                    case CIR_SAVE:      *(WORD *)(a) = Fpu_SaveFormatWord(c30); return true;
                    case CIR_REGSELECT: *(WORD *)(a) = 0; return true;
                    default:            *(WORD *)(a) = 0; return true;
                }
            }
            return false;
        default:
            return false;
    }
}

static bool CpuSpace_Write(BYTE *a, DWORD addr, BYTE s) {
    fprintf(stderr, "CPU space Write at %08X:%d <- %02X %02X\n", addr, s, *a, *(a+1));
    if ((((addr >> 16) & 0xF) == 0x2) && (((addr >> 13) & 7) == 1) && System.is68881) {
        if ((addr & 0x1F) == CIR_CONTROL) {
            // bit 1 AB (abort), bit 0 XA (exception acknowledge):
            // drop a pending FPU exception if fpu881.c keeps one
        }
        return true;                                // other CIRs: ignored
    }
    return false;
}
#ifndef CPU30_MT
//
// read for 030 system
//
void ReadMEM30NOMMU(CPU30 *c30, BYTE *dataPtr, DWORD addr, BYTE s) {
    if (addr < System.ramMax) {     // RAM
        if (System.Io.Vme.r.master_addr_mod.b == 0x80) { // no vme access
            if (addr >= System.size_ramIN) {
                c30->Cpu.bus = BUS_ERROR;
                if (System.Io.Vme.r.timer_cfg.lbto != 2)
                    System.Io.Vme.r.bus_err_stat.lbto = 1;
                return;
            }
        }
        addr += s;
        while (s--) {
            *dataPtr++ = System.ram[--addr];
        } return;
    } else if (addr - System.fbBase < System.fbSize) {     // framebuffer: seen as VME RAM
        if (System.Io.Vme.r.master_addr_mod.b == 0x80) { // no vme access
            c30->Cpu.bus = BUS_ERROR;
            if (System.Io.Vme.r.timer_cfg.lbto != 2)
                System.Io.Vme.r.bus_err_stat.lbto = 1;
            return;
        }
        addr += s;
        while (s--) {
            *dataPtr++ = System.ram[--addr];
        } return;
    } else if (addr < 0xFF800000) {     // nothing
        c30->Cpu.bus = BUS_ERROR;
        if (System.Io.Vme.r.master_addr_mod.b == 0x80) { // no vme access
            if (System.Io.Vme.r.timer_cfg.lbto != 2)
                System.Io.Vme.r.bus_err_stat.lbto = 1;
        } else {                                      // no vme here
            if (System.Io.Vme.r.timer_cfg.acto != 2)
                System.Io.Vme.r.bus_err_stat.acto = 1;
        }
        return;
    } else if (addr < ROM_END) {        // ROM banks (empty bank: FF)
        addr += s;
        while (s--) {
            --addr;
            const BYTE *img = System.rom[rom_bank(addr)];
            *dataPtr++ = img ? img[addr & (ROM_BANK_SIZE - 1)] : 0xFF;
        }
        return;
    } else if (addr < 0xFFFE0000) {     // reserved
        c30->Cpu.bus = BUS_ERROR;
        if (System.Io.Vme.r.timer_cfg.lbto != 2)
            System.Io.Vme.r.bus_err_stat.lbto = 1;
        return;
    } else if (addr < 0xFFFE5000) {     // local I/O
        Io_Read(dataPtr, (WORD)(addr & 0x7FFF), s);
        return;
    } else if ((addr >= FB_EMFB_BASE) && (addr < FB_IO_END) && System.fbEnabled) {  // EMFB / EMKM
        Fb_IoRead(dataPtr, addr, s);
        return;
    } else if ((addr - SMP_BASE < SMP_SIZE) && (Smp.n > 1)) {   // s95: SMP controller
        Smp_IoRead(c30, dataPtr, addr, s);
        return;
    } else if (addr < 0xFFFF0000) {     // nothing
        c30->Cpu.bus = BUS_ERROR;
        if (System.Io.Vme.r.timer_cfg.lbto != 2)
            System.Io.Vme.r.bus_err_stat.lbto = 1;
        return;
    } else {                            // VME short I/O
        Io_Read_Short(dataPtr, (WORD)(addr & 0x7FFF), s);
        return;
    }
}

void WriteMEM30NOMMU(CPU30 *c30, BYTE *dataPtr, DWORD addr, BYTE s) {
    if (addr < System.ramMax) {     // RAM
        if (System.Io.Vme.r.master_addr_mod.b == 0x80) { // no vme access
            if (addr >= System.size_ramIN) {
                c30->Cpu.bus = BUS_ERROR;
                if (System.Io.Vme.r.timer_cfg.lbto != 2)
                    System.Io.Vme.r.bus_err_stat.lbto = 1;
                return;
            }
        }
        addr += s;
        while (s--) {
            System.ram[--addr] = *dataPtr++;
        } return;
    } else if (addr - System.fbBase < System.fbSize) {     // framebuffer: seen as VME RAM
        if (System.Io.Vme.r.master_addr_mod.b == 0x80) { // no vme access
            c30->Cpu.bus = BUS_ERROR;
            if (System.Io.Vme.r.timer_cfg.lbto != 2)
                System.Io.Vme.r.bus_err_stat.lbto = 1;
            return;
        }
        Fb_MarkDirty(addr - System.fbBase, s);  // s86: dirty granules (before addr is moved)
        addr += s;
        while (s--) {
            System.ram[--addr] = *dataPtr++;
        }
        return;
    } else if (addr < 0xFF800000) {     // nothing
        c30->Cpu.bus = BUS_ERROR;
        if (System.Io.Vme.r.master_addr_mod.b == 0x80) { // no vme access
            if (System.Io.Vme.r.timer_cfg.lbto != 2)
                System.Io.Vme.r.bus_err_stat.lbto = 1;
        } else {                                      // no vme here
            if (System.Io.Vme.r.timer_cfg.acto != 2)
                System.Io.Vme.r.bus_err_stat.acto = 1;
        }
        return;
    } else if (addr < 0xFFC00000) {     // ROM
        c30->Cpu.bus = BUS_ERROR;
        if (System.Io.Vme.r.timer_cfg.lbto != 2)
            System.Io.Vme.r.bus_err_stat.lbto = 1;
        return;
    } else if (addr < 0xFFFE0000) {     // reserved
        if (System.Io.Vme.r.timer_cfg.lbto != 2)
            System.Io.Vme.r.bus_err_stat.lbto = 1;
        return;
    } else if (addr < 0xFFFE5000) {     // local I/O
        Io_Write(dataPtr, (WORD)(addr & 0x7FFF), s);
        return;
    } else if ((addr >= FB_EMFB_BASE) && (addr < FB_IO_END) && System.fbEnabled) {  // EMFB / EMKM
        Fb_IoWrite(dataPtr, addr, s);
        return;
    } else if ((addr - SMP_BASE < SMP_SIZE) && (Smp.n > 1)) {   // s95: SMP controller
        Smp_IoWrite(c30, dataPtr, addr, s);
        return;
    } else if (addr < 0xFFFF0000) {     // nothing
        if (System.Io.Vme.r.timer_cfg.lbto != 2)
            System.Io.Vme.r.bus_err_stat.lbto = 1;
        return;
    } else {                            // VME short I/O
        Io_Write_Short(dataPtr, (WORD)(addr & 0xFFFF), s);
        return;
    }
}

#else
// s98: one host thread per CPU: RAM directly (aligned words and long words in one access), devices,
// controller and bus errors of the I/O space with the I/O lock
static inline bool ram_mt(DWORD addr) {
    return addr < System.ramMax && (addr < System.size_ramIN || System.Io.Vme.r.master_addr_mod.b != 0x80);
}
void ReadMEM30NOMMU(CPU30 *c30, BYTE *dataPtr, DWORD addr, BYTE s) {
    if (ram_mt(addr) && ram_mt(addr + s - 1)) { mem30_load(dataPtr, &System.ram[addr], s); return; }
    const int me = Smp_Index(c30);
    Smp_Lock(me);
    Bus_ReadNoMmu(c30, dataPtr, addr, s);
    Smp_Unlock();
}
void WriteMEM30NOMMU(CPU30 *c30, BYTE *dataPtr, DWORD addr, BYTE s) {
    if (ram_mt(addr) && ram_mt(addr + s - 1)) { mem30_store(&System.ram[addr], dataPtr, s); return; }
    const int me = Smp_Index(c30);
    Smp_Lock(me);
    Bus_WriteNoMmu(c30, dataPtr, addr, s);
    Smp_Unlock();
}
#endif

void ReadMEM30(CPU30 *c30, BYTE *a, DWORD d, BYTE s) { // , BYTE fc) {
    DWORD ad = d;
    c30->Cpu.bus = BUS_OK;
    switch (c30->Cpu.fc) {
        case 0:
            fprintf(stderr, "read FC 0 user reserved ");
            if (System.Io.Vme.r.timer_cfg.lbto != 2) {
                System.Io.Vme.r.bus_err_stat.lbto = 1;
                goto bus_error;
            } else {
                fprintf(stderr, "no time-out intercept \n");
            }
            return;
        case 1:
        case 2:
            ad = Mmu30_Translate(c30, c30->Cpu.fc, d, false);
            break;
        case 3:
            fprintf(stderr, "read FC 3 user reserved ");
            if (System.Io.Vme.r.timer_cfg.lbto != 2) {
                System.Io.Vme.r.bus_err_stat.lbto = 1;
                goto bus_error;
            } else {
                fprintf(stderr, "no time-out intercept \n");
            }
            return;
        case 4:
            fprintf(stderr, "read FC 4 reserved ");
            if (System.Io.Vme.r.timer_cfg.lbto != 2) {
                System.Io.Vme.r.bus_err_stat.lbto = 1;
                goto bus_error;
            } else {
                fprintf(stderr, "no time-out intercept \n");
            }
            return;
        case 5:
        case 6:
            ad = Mmu30_Translate(c30, c30->Cpu.fc, d, false);
            break;
        default:
            if (CpuSpace_Read(c30, a, d, s)) return;
            goto bus_error;
            break;      // no translation .....
    }
    if (c30->Cpu.bus != BUS_OK) goto bus_error;
    ReadMEM30NOMMU(c30, a, ad, s);
    if (c30->Cpu.bus == BUS_OK) return;
bus_error:
    c30->Cpu.lastMEM = d;             // address of last access for error, full 32 bits of it
    c30->Cpu.lastRW = 0x10;           // read access
    c30->Cpu.bus = BUS_ERROR;
    c30->Cpu.ssw |= c30->Cpu.fc;
    return;
}

void WriteMEM30(CPU30 *c30, BYTE *a, DWORD d, BYTE s) { // , BYTE fc) {
    DWORD ad = d;
    c30->Cpu.bus = BUS_OK;
    switch (c30->Cpu.fc) {
        case 0:
            fprintf(stderr, "write FC 0 reserved ");
            if (System.Io.Vme.r.timer_cfg.lbto != 2) {
                System.Io.Vme.r.bus_err_stat.lbto = 1;
                goto bus_error;
            } else {
                fprintf(stderr, "no time-out intercept \n");
            }
            return;
        case 1:
        case 2:
            ad = Mmu30_Translate(c30, c30->Cpu.fc, d, true);
            break;
        case 3:
            fprintf(stderr, "write FC 3 reserved ");
            if (System.Io.Vme.r.timer_cfg.lbto != 2) {
                System.Io.Vme.r.bus_err_stat.lbto = 1;
                goto bus_error;
            } else {
                fprintf(stderr, "no time-out intercept \n");
            }
            return;
        case 4:
            fprintf(stderr, "write FC 4 reserved ");
            if (System.Io.Vme.r.timer_cfg.lbto != 2) {
                System.Io.Vme.r.bus_err_stat.lbto = 1;
                goto bus_error;
            } else {
                fprintf(stderr, "no time-out intercept \n");
            }
            return;
        case 5:
        case 6:
            ad = Mmu30_Translate(c30, c30->Cpu.fc, d, true);
            break;
        default:
            if (CpuSpace_Write(a, d, s)) return;
            goto bus_error;
    }
    if (c30->Cpu.bus != BUS_OK) goto bus_error;
        
    WriteMEM30NOMMU(c30, a, ad, s);
    if (c30->Cpu.bus == BUS_OK) return;
bus_error:
    c30->Cpu.lastMEM = d;             // address of last access for error, full 32 bits of it
    c30->Cpu.lastRW = 0x00;           // write access
    c30->Cpu.bus = BUS_ERROR;
    c30->Cpu.ssw |= c30->Cpu.fc;
}

#ifndef CPU30_MT
static void PeekMEM30MMU(BYTE *dataPtr, DWORD addr, BYTE s) {
    CPU30 *const c30 = Dbg_Cpu;                 // s96: CPU shown by the debugger (CPU 0 by default)
    DWORD ad = Mmu30_FindTranslate(c30, c30->Cpu.fc, addr, false);
    if (ad == 0xFFFFFFFF) {
        System.bus_peek = BUS_ERROR;
        fprintf(stderr, "peek no translation from MMU for %06X\n", addr & 0x00FFFFFF);
        return;
    }
    ReadMEM30NOMMU(c30, dataPtr, ad, s);
    if (c30->Cpu.bus != BUS_OK) {
        System.bus_peek = BUS_ERROR;
        fprintf(stderr, "peek bus error at %06X for %08X\n", ad, addr);
    }
}

BYTE PeekBYTE(DWORD addr, BYTE fc) {
    CPU30 *const c30 = Dbg_Cpu;                 // s96: CPU shown by the debugger (CPU 0 by default)
    System.bus_peek = BUS_OK;
    BYTE b;
    BUS_STATE bus_cur = c30->Cpu.bus;
    BYTE fc_cur = c30->Cpu.fc;
    c30->Cpu.fc = fc;
    PeekMEM30MMU((BYTE *)&b, addr, 1);
    c30->Cpu.fc = fc_cur;
    c30->Cpu.bus = bus_cur;
    return b;
}
WORD PeekWORD(DWORD addr, BYTE fc) {
    CPU30 *const c30 = Dbg_Cpu;                 // s96: CPU shown by the debugger (CPU 0 by default)
    System.bus_peek = BUS_OK;
    WORD w;
    BUS_STATE bus_cur = c30->Cpu.bus;
    BYTE fc_cur = c30->Cpu.fc;
    c30->Cpu.fc = fc;
    PeekMEM30MMU((BYTE *)&w, addr, 2);
    c30->Cpu.fc = fc_cur;
    c30->Cpu.bus = bus_cur;
    return w;
}
DWORD PeekDWORD(DWORD addr, BYTE fc) {
    CPU30 *const c30 = Dbg_Cpu;                 // s96: CPU shown by the debugger (CPU 0 by default)
    System.bus_peek = BUS_OK;
    DWORD dw;
    BUS_STATE bus_cur = c30->Cpu.bus;
    BYTE fc_cur = c30->Cpu.fc;
    c30->Cpu.fc = fc;
    PeekMEM30MMU((BYTE *)&dw, addr, 4);
    c30->Cpu.fc = fc_cur;
    c30->Cpu.bus = bus_cur;
    return dw;
}

// s98: for cpu30_mt.c, whose own ReadMEM30NOMMU / WriteMEM30NOMMU have another name
void Bus_ReadNoMmu(CPU30 *c30, BYTE *dataPtr, DWORD addr, BYTE s)  { ReadMEM30NOMMU(c30, dataPtr, addr, s); }
void Bus_WriteNoMmu(CPU30 *c30, BYTE *dataPtr, DWORD addr, BYTE s) { WriteMEM30NOMMU(c30, dataPtr, addr, s); }
#endif
