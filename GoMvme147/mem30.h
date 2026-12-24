//
//  mem30.h
//  Mvme147
//
//  68030 memory accesses (instruction fetch, data read and write):
//  inline fast path when the access falls in the page cache (Mmu->rd / Mmu->wr,
//  see mem30.c), otherwise call of the full function (fetchOp30, getData30,
//  putData30), which redoes the lookup, translates, accesses and fills the cache.
//
//  The fast path is an exact copy of the "hit" branch of pc30_lookup:
//  same side effects (ssw, fc, c->bus, cycles, PC), same result. The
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

// PC30Entry and the tables (one set per CPU, c30->Mmu): see mmu30.h
#define Mmu (&c30->Mmu)

// full functions (mem30.c)
void putData30(CPU30 *c30, BYTE *a, DWORD d, BYTE s);
void getData30(CPU30 *c30, BYTE *a, DWORD d, BYTE s);
void fetchOp30(CPU30 *c30, BYTE *a);
#ifdef CPU30_MT
BYTE *Mem30_RmwPtr(CPU30 *c30, DWORD la, BYTE s);
#endif

#if defined(PAGE_CACHE30) && !defined(PAGE_CACHE30_STATS)

static inline PC30Entry *pc30_slot_in(PC30Entry *tab, DWORD la, BYTE fc) {
    return &tab[((la >> 12) ^ ((DWORD)fc << 6)) & (PC30_ENTRIES - 1)];
}

// read an instruction word at PC (PC += 2 on success)
static inline void fetch30(CPU30 *c30, BYTE *a) {
    MC680x0 *c = &c30->Cpu;
    const BYTE fcd = c->fc & 0x4;
    const BYTE fcp = fcd | 0x2;                 // program space
    const DWORD pc = c->PC;
    const PC30Entry *e = Mmu->code;
    if (!(pc & 1) && (e != NULL) && (e->gen == Mmu->gen) && (e->tag == ((pc & ~e->mask) | fcp)) &&
        ((pc & e->mask) + 2 <= e->mask + 1)) {
        const BYTE *h = e->host + (pc & e->mask);
        c->ssw = 0x5000;
        c->bus = BUS_OK;
        uint16_t w;                             // a single 16-bit write (lastOp reread without a stall)
        memcpy(&w, h, 2);
        w = __builtin_bswap16(w);
        memcpy(a, &w, 2);
        c->fc = fcd | 0x1;                      // data space
        c->dcycles += 2;
        c->PC = pc + 2;
        return;
    }
    fetchOp30(c30, a);
}

// opcode read: exactly fetch30((BYTE *) &lastOp), but also returns its value, to
// index __ops without reading lastOp back from memory
static inline WORD fetch30op(CPU30 *c30) {
    MC680x0 *c = &c30->Cpu;
    const BYTE fcd = c->fc & 0x4;
    const BYTE fcp = fcd | 0x2;                 // program space
    const DWORD pc = c->PC;
    const PC30Entry *e = Mmu->code;
    if (!(pc & 1) && (e != NULL) && (e->gen == Mmu->gen) && (e->tag == ((pc & ~e->mask) | fcp)) &&
        ((pc & e->mask) + 2 <= e->mask + 1)) {
        const BYTE *h = e->host + (pc & e->mask);
        c->ssw = 0x5000;
        c->bus = BUS_OK;
        uint16_t w;
        memcpy(&w, h, 2);
        w = __builtin_bswap16(w);
        c->lastOp = w;
        c->fc = fcd | 0x1;                      // data space
        c->dcycles += 2;
        c->PC = pc + 2;
        return w;
    }
    fetchOp30(c30, (BYTE *) &c->lastOp);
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
#ifdef CPU30_MT
// s98: core for one host thread per CPU (cpu30_mt.c). The guest expects the memory order of the 68030,
// where every CPU sees the stores of another one in their order: acquire loads and release stores.
// Aligned words and long words are one access of the host.
static inline void mem30_load(BYTE *d, const BYTE *o, BYTE s) {
    if (s == 4 && !((uintptr_t)o & 3)) {
        uint32_t v = __builtin_bswap32(__atomic_load_n((const uint32_t *)o, __ATOMIC_ACQUIRE)); memcpy(d, &v, 4);
    } else if (s == 2 && !((uintptr_t)o & 1)) {
        uint16_t v = __builtin_bswap16(__atomic_load_n((const uint16_t *)o, __ATOMIC_ACQUIRE)); memcpy(d, &v, 2);
    } else if (s == 1) {
        d[0] = __atomic_load_n(o, __ATOMIC_ACQUIRE);
    } else { mem30_copy_rev(d, o, s); __atomic_thread_fence(__ATOMIC_ACQUIRE); }
}
static inline void mem30_store(BYTE *d, const BYTE *o, BYTE s) {
    if (s == 4 && !((uintptr_t)d & 3)) {
        uint32_t v; memcpy(&v, o, 4); __atomic_store_n((uint32_t *)d, __builtin_bswap32(v), __ATOMIC_RELEASE);
    } else if (s == 2 && !((uintptr_t)d & 1)) {
        uint16_t v; memcpy(&v, o, 2); __atomic_store_n((uint16_t *)d, __builtin_bswap16(v), __ATOMIC_RELEASE);
    } else if (s == 1) {
        __atomic_store_n(d, o[0], __ATOMIC_RELEASE);
    } else { __atomic_thread_fence(__ATOMIC_RELEASE); mem30_copy_rev(d, o, s); }
}
#else
#define mem30_load  mem30_copy_rev
#define mem30_store mem30_copy_rev
#endif

static inline void get30(CPU30 *c30, BYTE *a, DWORD d, BYTE s) {
    MC680x0 *c = &c30->Cpu;
    const BYTE fc = c->fc;
    const PC30Entry *e = pc30_slot_in(Mmu->rd, d, fc);
    if ((e->gen == Mmu->gen) && (e->tag == ((d & ~e->mask) | fc))) {
        const DWORD off = d & e->mask;
        if (off + s <= e->mask + 1) {
            const BYTE *h = e->host + off;
            c->ssw = (s == 1) ? 0x0150 : (s == 2) ? 0x0160 : 0x0140;   // data fault read
            c->bus = BUS_OK;
            mem30_load(a, h, s);
            c->dcycles += 2;
            return;
        }
    }
    getData30(c30, a, d, s);
}

// write s bytes at d (a[0] = least significant byte)
static inline void put30(CPU30 *c30, BYTE *a, DWORD d, BYTE s) {
    MC680x0 *c = &c30->Cpu;
    const BYTE fc = c->fc;
    const PC30Entry *e = pc30_slot_in(Mmu->wr, d, fc);
    if ((e->gen == Mmu->gen) && (e->tag == ((d & ~e->mask) | fc))) {
        const DWORD off = d & e->mask;
        if (off + s <= e->mask + 1) {
            BYTE *h = e->host + off;
            c->ssw = (s == 1) ? 0x0110 : (s == 2) ? 0x0120 : 0x0100;   // data fault write
            c->bus = BUS_OK;
            mem30_store(h, a, s);
            c->dcycles += 2;
            return;
        }
    }
    putData30(c30, a, d, s);
}

#else

static inline void fetch30(CPU30 *c30, BYTE *a)                  { fetchOp30(c30, a); }
static inline WORD fetch30op(CPU30 *c30)                  { fetchOp30(c30, (BYTE *) &c30->Cpu.lastOp); return c30->Cpu.lastOp; }
static inline void get30(CPU30 *c30, BYTE *a, DWORD d, BYTE s)   { getData30(c30, a, d, s); }
static inline void put30(CPU30 *c30, BYTE *a, DWORD d, BYTE s)   { putData30(c30, a, d, s); }

#endif

#endif /* MEM30_H */
