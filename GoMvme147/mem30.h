//
//  mem30.h
//  Mvme147
//
//  68030 memory accesses (instruction fetch, data read and write):
//  inline fast path when the access falls in the page cache (pc30 / pc30w,
//  see mem30.c), otherwise call of the full function (fetchOp30, getData30,
//  putData30), which redoes the lookup, translates, accesses and fills the cache.
//
//  The fast path is an exact copy of the "hit" branch of pc30_lookup:
//  same side effects (ssw, fc, System.bus, cycles, PC), same result. The
//  full function, called on a miss, finds the same miss and then continues
//  as before: the behaviour (ATC, cycles) is identical.
//
//  To be included after system.h.
//

#ifndef MEM30_H
#define MEM30_H

#include <stdint.h>
#include <string.h>

#define PAGE_CACHE30                // comment out to go back to the original path
// #define PAGE_CACHE30_STATS        // hit rate on stderr (disables the inline path)

#define PC30_ENTRIES    512         // direct-mapped cache (power of 2)
#define PC30_GRAN       4096        // granule max

typedef struct {
    DWORD tag;                      // (logical address & ~mask) | fc
    DWORD gen;                      // validity generation
    DWORD mask;                     // granule size - 1
    BYTE  *host;                    // start of the physical granule in host memory
} PC30Entry;

// full functions (mem30.c)
void putData30(BYTE *a, DWORD d, BYTE s);
void getData30(BYTE *a, DWORD d, BYTE s);
void fetchOp30(BYTE *a);

#if defined(PAGE_CACHE30) && !defined(PAGE_CACHE30_STATS)

extern PC30Entry pc30[PC30_ENTRIES];        // reads (code and data)
extern PC30Entry pc30w[PC30_ENTRIES];       // writes
extern DWORD     pc30_gen;                  // current generation
extern PC30Entry *pc30_code;                // last entry used to read code

static inline PC30Entry *pc30_slot_in(PC30Entry *tab, DWORD la, BYTE fc) {
    return &tab[((la >> 12) ^ ((DWORD)fc << 6)) & (PC30_ENTRIES - 1)];
}

// read an instruction word at PC (PC += 2 on success)
static inline void fetch30(BYTE *a) {
    MC680x0 *c = &System.Cpu;
    const BYTE fcd = c->fc & 0x4;
    const BYTE fcp = fcd | 0x2;                 // program space
    const DWORD pc = c->PC;
    const PC30Entry *e = pc30_code;
    if (!(pc & 1) && (e != NULL) && (e->gen == pc30_gen) && (e->tag == ((pc & ~e->mask) | fcp)) &&
        ((pc & e->mask) + 2 <= e->mask + 1)) {
        const BYTE *h = e->host + (pc & e->mask);
        c->ssw = 0x5000;
        System.bus = BUS_OK;
        uint16_t w;                             // a single 16-bit write (lastOp reread without a stall)
        memcpy(&w, h, 2);
        w = __builtin_bswap16(w);
        memcpy(a, &w, 2);
        c->fc = fcd | 0x1;                      // data space
        System.dcycles += 2;
        c->PC = pc + 2;
        return;
    }
    fetchOp30(a);
}

// opcode read: exactly fetch30((BYTE *) &lastOp), but also returns its value, to
// index __ops without reading lastOp back from memory
static inline WORD fetch30op(void) {
    MC680x0 *c = &System.Cpu;
    const BYTE fcd = c->fc & 0x4;
    const BYTE fcp = fcd | 0x2;                 // program space
    const DWORD pc = c->PC;
    const PC30Entry *e = pc30_code;
    if (!(pc & 1) && (e != NULL) && (e->gen == pc30_gen) && (e->tag == ((pc & ~e->mask) | fcp)) &&
        ((pc & e->mask) + 2 <= e->mask + 1)) {
        const BYTE *h = e->host + (pc & e->mask);
        c->ssw = 0x5000;
        System.bus = BUS_OK;
        uint16_t w;
        memcpy(&w, h, 2);
        w = __builtin_bswap16(w);
        c->lastOp = w;
        c->fc = fcd | 0x1;                      // data space
        System.dcycles += 2;
        c->PC = pc + 2;
        return w;
    }
    fetchOp30((BYTE *) &c->lastOp);
    return c->lastOp;
}

// copy of s bytes in reverse order (68k big-endian <-> host little-endian):
// d[k] = o[s-1-k]. For 2 and 4 bytes, a single access of the data size, so that
// reading the register or the EAV back (.w/.l) benefits from store -> load forwarding.
static inline void mem30_copy_rev(BYTE *d, const BYTE *o, BYTE s) {
    switch (s) {
        case 1:
            d[0] = o[0];
            break;
        case 2: {
            uint16_t v;
            memcpy(&v, o, 2);
            v = __builtin_bswap16(v);
            memcpy(d, &v, 2);
            break;
        }
        case 4: {
            uint32_t v;
            memcpy(&v, o, 4);
            v = __builtin_bswap32(v);
            memcpy(d, &v, 4);
            break;
        }
        default:
            for (int i = s; i > 0; )
                *d++ = o[--i];
            break;
    }
}

// read s bytes at d (a[0] = least significant byte)
static inline void get30(BYTE *a, DWORD d, BYTE s) {
    MC680x0 *c = &System.Cpu;
    const BYTE fc = c->fc;
    const PC30Entry *e = pc30_slot_in(pc30, d, fc);
    if ((e->gen == pc30_gen) && (e->tag == ((d & ~e->mask) | fc))) {
        const DWORD off = d & e->mask;
        if (off + s <= e->mask + 1) {
            const BYTE *h = e->host + off;
            c->ssw = (s == 1) ? 0x0150 : (s == 2) ? 0x0160 : 0x0140;   // data fault read
            System.bus = BUS_OK;
            mem30_copy_rev(a, h, s);
            System.dcycles += 2;
            return;
        }
    }
    getData30(a, d, s);
}

// write s bytes at d (a[0] = least significant byte)
static inline void put30(BYTE *a, DWORD d, BYTE s) {
    MC680x0 *c = &System.Cpu;
    const BYTE fc = c->fc;
    const PC30Entry *e = pc30_slot_in(pc30w, d, fc);
    if ((e->gen == pc30_gen) && (e->tag == ((d & ~e->mask) | fc))) {
        const DWORD off = d & e->mask;
        if (off + s <= e->mask + 1) {
            BYTE *h = e->host + off;
            c->ssw = (s == 1) ? 0x0110 : (s == 2) ? 0x0120 : 0x0100;   // data fault write
            System.bus = BUS_OK;
            mem30_copy_rev(h, a, s);
            System.dcycles += 2;
            return;
        }
    }
    putData30(a, d, s);
}

#else

static inline void fetch30(BYTE *a)                  { fetchOp30(a); }
static inline WORD fetch30op(void)                  { fetchOp30((BYTE *) &System.Cpu.lastOp); return System.Cpu.lastOp; }
static inline void get30(BYTE *a, DWORD d, BYTE s)   { getData30(a, d, s); }
static inline void put30(BYTE *a, DWORD d, BYTE s)   { putData30(a, d, s); }

#endif

#endif /* MEM30_H */
