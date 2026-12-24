//
//  ea30.h
//  Mvme147
//
//  Created by Olivier De Smet on 25/11/2026. & Claude
//
//  Computation, read and write of 68030 EAs, inline and with the addressing
//  mode as a parameter: called with a constant mode (generated fast
//  functions, cpu30_ops.c), the switch disappears at compile time; called with
//  ea->imode (doEa30 / writeEa30, ea30.c), it is the original generic code.
//  The body is the old doEa30 / writeEa30 of mc68030.c (ea30.c), unchanged.
//
//  To be included after system.h (uses mem30.h).
//

#ifndef EA30_H
#define EA30_H

#include "mem30.h"

void Mmu30_ReadReg(CPU30 *c30, const EA *ea, EAV *v);              // mmu30.c
void Mmu30_WriteReg(CPU30 *c30, const EA *ea);                     // mmu30.c
void ea30_bad_write(CPU30 *c30, const EA *ea);                  // ea30.c: error message (unknown mode)
void doEa30(CPU30 *c30, const EA *ea, EAV *v, bool inc, bool read);   // ea30.c: variable mode (FPU, PMMU)
void writeEa30(CPU30 *c30, const EA *ea, EAV *v);                      // ea30.c

typedef union EXTW30 {
    WORD w;
    struct {
        union {
            BYTE d8   : 8;
            struct {
                BYTE ii   : 3;
                BYTE      : 1;
                BYTE bdsz : 2;
                BYTE is   : 1;
                BYTE bs   : 1;
            };
        };
        BYTE f    : 1;
        BYTE sc   : 2;
        BYTE wl   : 1;
        BYTE reg  : 4;
    };
} EXTW30;

// USP : 16 ISP : 17 MSP : 18
static inline void doSSP30(CPU30 *c30) {
    MC680x0 *const cpu = &c30->Cpu;
    BYTE new = (cpu->SR.S) ? ((cpu->SR.M) ? 2 : 1) : 0;
    if (cpu->SSP != new) {              // change to do
        cpu->R[16+cpu->SSP].l = cpu->R[15].l;       // put old stack back
        cpu->R[15].l = cpu->R[16+new].l;
        cpu->SSP = new;                 // 2 = MSP (M bit set: used by OS-9, not by NetBSD)
    }
    if (cpu->SR.S) {
        cpu->fc = 0x5;          // supervisor space, data
    } else {
        cpu->fc = 0x1;          // user space, data
    }
}

static inline __attribute__((always_inline)) void ea30_do(CPU30 *c30, const int mode, const EA *ea, EAV *v, bool inc, bool read) {
    MC680x0 *const c = &c30->Cpu;
    MEM offset;
    EXTW30 ext;
    v->addr.l = 0x00000000;
    switch (mode) {
        case EA_D:                                            // direct Dn
            v->addr.l = c->R[ea->reg].l;                     // for some 68020 opcodes see BFxxx
            v->data.l = c->R[ea->reg].l;                     // for some 68881 opcodes see FMOVE.L Dn, CRs, BFINS Dn, ...
            if (read) {
                if (ea->isize == 1) {
                    v->data.b[0] = c->R[ea->reg].b[0];
                } else if (ea->isize == 2) {
                    v->data.sl = c->R[ea->reg].sw[0];            // with sign extension
                }
            }
            return;
        case EA_A:                                            // direct An
            v->addr.l = c->R[ea->reg].l;                     // for some 68020 opcodes see BFxxx
            v->data.l = c->R[ea->reg].l;                     // for some 68881 opcodes see FMOVE.L Dn, CRs
            if (read) {
                if (ea->isize == 2) {
                    v->data.sl = c->R[ea->reg].sw[0];            // with sign extension
                }
            }
            return;
        case EA_IA:                                            // indirect (An)
            v->addr.l = c->R[ea->reg].l;
            if (read) {
                get30(c30, (BYTE *) &v->data, v->addr.l, ea->isize);
                if (ea->isize == 2) {               // sign extension on .W
                    v->data.sl = v->data.sw[0];
                }
            }
            return;
        case EA_IAI:                                        // indirect (An)+
            v->addr.l = c->R[ea->reg].l;
            if (read) {
                if (inc) { // || (System.CpuId > 1)) {
                    if (ea->reg == 15) {
                        c->R[15].l += (ea->isize == 1) ? 2 : ea->isize;            // force word align on SP
                    } else {
                        c->R[ea->reg].l += ea->isize;
                    }
                }
                get30(c30, (BYTE *) &v->data, v->addr.l, ea->isize);
                if (ea->isize == 2) {               // sign extension on .W
                    v->data.sl = v->data.sw[0];
                }
            }
            return;
        case EA_IAD:                                        // indirect -(An)
            if (ea->reg == 15) {
                v->addr.l = c->R[15].l - ((ea->isize == 1) ? 2 : ea->isize);    // force word align on SP
            } else {
                v->addr.l = c->R[ea->reg].l - ea->isize;
            }
            if (read) {
                if (inc) { // || (System.CpuId > 1)) {
                    c->R[ea->reg].l = v->addr.l;
                }
                get30(c30, (BYTE *) &v->data, v->addr.l, ea->isize);
                if (ea->isize == 2) {               // sign extension on .W
                    v->data.sl = v->data.sw[0];
                }
            }
            return;
        case EA_IDA:                                        // indirect (d16,An)
            v->addr.l = c->R[ea->reg].l;
            fetch30(c30, (BYTE *) & offset.w[0]);
            if (c30->Cpu.bus != BUS_OK) return;
            v->addr.sl += offset.sw[0];                    // with sign extension
            if (read) {
                get30(c30, (BYTE *) &v->data, v->addr.l, ea->isize);
                if (c30->Cpu.bus != BUS_OK) return;
                if (ea->isize == 2) {               // sign extension on .W
                    v->data.sl = v->data.sw[0];
                }
            }
            return;
        case EA_IDAX:                                        // indirect (d8, Xn.s, An)
            v->addr.l = c->R[ea->reg].l;
            fetch30(c30, (BYTE *) &ext.w);
            if (c30->Cpu.bus != BUS_OK) return;
            if (ext.f) {    // new modes
                // c->desassOne = 1;
                // fprintf(stderr, "020 adressing mode at %08X\n", c->PC-4);
                MEM outer, disp;
                outer.l = 0;
                disp.l = 0;
                if (ext.bs) v->addr.l = 0;                         // base register is v->addr
                if (ext.is) offset.l = 0;                           // index register is offset
                else {
                    if (ext.wl) offset.l = c->R[ext.reg].l;
                    else offset.sl = c->R[ext.reg].sw[0];
                    offset.sl <<= ext.sc;
                }
                if (ext.bdsz == 2) {                                // base displacement is disp
                    fetch30(c30, (BYTE *) &disp.w[0]); disp.sl = disp.sw[0];
                    if (c30->Cpu.bus != BUS_OK) return;
                } else if (ext.bdsz == 3) {
                    fetch30(c30, (BYTE *) &disp.w[1]);
                    if (c30->Cpu.bus != BUS_OK) return;
                    fetch30(c30, (BYTE *) &disp.w[0]);
                    if (c30->Cpu.bus != BUS_OK) return;
                }
                v->addr.l += disp.l;
                if (ext.ii == 0) {
                    v->addr.l += offset.l;
                } else {
                    if ((ext.ii & 3) == 2) {
                        fetch30(c30, (BYTE *) &outer.w[0]); outer.sl = outer.sw[0];
                        if (c30->Cpu.bus != BUS_OK) return;
                    } else if ((ext.ii & 3) == 3) {
                        fetch30(c30, (BYTE *) &outer.w[1]);
                        if (c30->Cpu.bus != BUS_OK) return;
                        fetch30(c30, (BYTE *) &outer.w[0]);
                        if (c30->Cpu.bus != BUS_OK) return;
                    }
                    if (ext.ii & 4) {                           // postindexed
                        get30(c30, (BYTE *) &v->addr.l, v->addr.l, 4);
                        v->addr.l += offset.l;
                    } else {
                        get30(c30, (BYTE *) &v->addr.l, v->addr.l + offset.l, 4);
                    }
                    if (c30->Cpu.bus != BUS_OK) return;
                    v->addr.l += outer.l;
                }
            } else {        // old plus scale
                if (ext.wl) { offset.l = c->R[ext.reg].l; }
                else { offset.sl = c->R[ext.reg].sw[0]; }
                v->addr.sl += (offset.sl << ext.sc);
                v->addr.sl += (SBYTE) ext.d8;                 // with sign extension
            }
            if (read) {
                get30(c30, (BYTE *) &v->data, v->addr.l, ea->isize);
                if (ea->isize == 2) {               // sign extension on .W
                    v->data.sl = v->data.sw[0];
                }
            }
            return;
        case EA_IXW:
            fetch30(c30, (BYTE *) & v->addr.w[0]);
            if (c30->Cpu.bus != BUS_OK) return;
            v->addr.sl = v->addr.sw[0];                           // sign extension
            if (read) {
                get30(c30, (BYTE *) &v->data.w[0], v->addr.l, ea->isize);
                if (ea->isize == 2) {               // sign extension on .W
                    v->data.sl = v->data.sw[0];
                }
            }
            return;
        case EA_IXL:
            fetch30(c30, (BYTE *) & v->addr.w[1]);
            if (c30->Cpu.bus != BUS_OK) return;
            fetch30(c30, (BYTE *) & v->addr.w[0]);
            if (c30->Cpu.bus != BUS_OK) return;
            if (read) {
                get30(c30, (BYTE *) &v->data, v->addr.l, ea->isize);
                if (ea->isize == 2) {               // sign extension on .W
                    v->data.sl = v->data.sw[0];
                }
            }
            return;
        case EA_IDP:                                        // indirect (d16,PC)
            v->addr.l = c->PC;
            fetch30(c30, (BYTE *) & offset.w[0]);
            if (c30->Cpu.bus != BUS_OK) return;
            v->addr.sl += offset.sw[0];                    // with sign extension
            if (read) {
                c->fc ^= 3;                                   // in program space
                get30(c30, (BYTE *) &v->data, v->addr.l, ea->isize);
                c->fc ^= 3;                                   // back in data space
                if (ea->isize == 2) {               // sign extension on .W
                    v->data.sl = v->data.sw[0];
                }
            }
            return;
        case EA_IDPX:                                        // indirect (d8, Xn.s, PC)
            v->addr.l = c->PC;
            fetch30(c30, (BYTE *) &ext.w);
            if (c30->Cpu.bus != BUS_OK) return;
            if (ext.f) {    // new modes
//                    c->desassOne = 1;
//                    fprintf(stderr, "020 adressing mode at %08X\n", c->PC-2);
                MEM outer, disp;
                outer.l = 0;
                disp.l = 0;
                if (ext.bs) v->addr.l = 0;                         // base register is v->addr
                if (ext.is) offset.l = 0;                           // index register is offset
                else {
                    if (ext.wl) offset.l = c->R[ext.reg].l;
                    else offset.sl = c->R[ext.reg].sw[0];
                    offset.sl <<= ext.sc;
                }
                if (ext.bdsz == 2) {                                // base displacement is disp
                    fetch30(c30, (BYTE *) &disp.w[0]); disp.sl = disp.sw[0];
                    if (c30->Cpu.bus != BUS_OK) return;
                } else if (ext.bdsz == 3) {
                    fetch30(c30, (BYTE *) &disp.w[1]);
                    if (c30->Cpu.bus != BUS_OK) return;
                    fetch30(c30, (BYTE *) &disp.w[0]);
                    if (c30->Cpu.bus != BUS_OK) return;
                }
                v->addr.l += disp.l;
                if (ext.ii == 0) {
                    v->addr.l += offset.l;
                } else {
                    if ((ext.ii & 3) == 2) {
                        fetch30(c30, (BYTE *) &outer.w[0]); outer.sl = outer.sw[0];
                        if (c30->Cpu.bus != BUS_OK) return;
                    } else if ((ext.ii & 3) == 3) {
                        fetch30(c30, (BYTE *) &outer.w[1]);
                        if (c30->Cpu.bus != BUS_OK) return;
                        fetch30(c30, (BYTE *) &outer.w[0]);
                        if (c30->Cpu.bus != BUS_OK) return;
                    }
                    if (ext.ii & 4) {                           // postindexed
                        get30(c30, (BYTE *) &v->addr.l, v->addr.l, 4);
                        v->addr.l += offset.l;
                    } else {
                        get30(c30, (BYTE *) &v->addr.l, v->addr.l + offset.l, 4);
                    }
                    if (c30->Cpu.bus != BUS_OK) return;
                    v->addr.l += outer.l;
                }
            } else {        // old plus scale
                if (ext.wl) { offset.l = c->R[ext.reg].l; }
                else { offset.sl = c->R[ext.reg].sw[0]; }
                v->addr.l += (offset.l << ext.sc);
                v->addr.sl += (SBYTE) ext.d8;                 // with sign extension
            }
            if (read) {
                c->fc ^= 3;                                   // in program space
                get30(c30, (BYTE *) &v->data, v->addr.l, ea->isize);
                c->fc ^= 3;                                   // back in data space
                if (ea->isize == 2) {               // sign extension on .W
                    v->data.sl = v->data.sw[0];
                }
            }
            return;
        case EA_IMM:  // always get it ?? NO cause of FPU who can read more than 2 WORDS ;)
            v->addr.l = c->PC;
            if (read) { // no read for FPU
                if (ea->isize == 4) {
                    fetch30(c30, (BYTE *) &v->data.w[1]);
                    if (c30->Cpu.bus != BUS_OK) return;
                    fetch30(c30, (BYTE *) &v->data.w[0]);
                    if (c30->Cpu.bus != BUS_OK) return;
                } else {                                            // always get a word
                    fetch30(c30, (BYTE *) &v->data.w[0]);
                    if (c30->Cpu.bus != BUS_OK) return;
                    v->data.sl = v->data.sw[0];                   // sign extension used for example by LINK.W / LINK.L
                }
            }   // the inc of PC will be done at read (see FPU_read)
            return;
        case EA_BCC:
            v->addr.l = c->PC;
            if (v->data.b[0] == 0x00) {                            // word displacement
                fetch30(c30, (BYTE *) &v->data.w[0]);
                v->data.sl = (SWORD)(v->data.w[0]);
                if (c30->Cpu.bus != BUS_OK) return ;
            } else if (v->data.b[0] == 0xFF) {                        // long displacement
                // fprintf(stderr, "EA_BCC long seen\n");
                fetch30(c30, (BYTE *) & v->data.w[1]);
                if (c30->Cpu.bus != BUS_OK) return ;
                fetch30(c30, (BYTE *) & v->data.w[0]);
                if (c30->Cpu.bus != BUS_OK) return ;
            }
            v->addr.sl += v->data.sl;                             // with sign extension
            return;
        case EA_DBCC:
            v->addr.l = c->PC;
            fetch30(c30, (BYTE *) & offset.w[0]);
            if (c30->Cpu.bus != BUS_OK) return;
            v->addr.sl += offset.sw[0];                            // with sign extension
            return;
        case EA_CCR:
            v->data.w[0] = c->SR.r[0];
            return;
        case EA_SR:
            v->data.w[0] = c->SR.sr;
            return;
        case EA_USP:                                                // always in Super
            if (c->SSP > 0) {
                v->data.l = c->R[16].l;
            } else {
                fprintf(stderr, "USP acces in USER ???\n");
                v->data.l = c->R[15].l;
            }
            return;
        case EA_PREG:
            if (read) {
                Mmu30_ReadReg(c30, ea, v);
            } else {
                // fprintf(stderr, "do a loose PREG without read ...\n");
            }
            break;
        default:
            fprintf(stderr, "do a loose ea : %d\n", ea->imode);
            break;
    }
}

static inline __attribute__((always_inline)) void ea30_write(CPU30 *c30, const int mode, const EA *ea, EAV *v) {   // always in data space here
    MC680x0 *const c = &c30->Cpu;
    switch (mode) {
        case EA_D:                                            // direct Dn
            if (ea->isize == 1) {
                c->R[ea->reg].b[0] = c->result.b[0];
            } else if (ea->isize == 2) {
                c->R[ea->reg].w[0] = c->result.w[0];
            } else {
                c->R[ea->reg].l = c->result.l;
            }
            return;
        case EA_A:                                            // direct An
            if (ea->isize == 4) {
                c->R[ea->reg].l = c->result.l;
            } else {
                c->R[ea->reg].sl = c->result.sw[0];     // with sign extension (perhaps already done ???)
            }
            return;
        case EA_IAI:                                        // indirect (An)+
            if (ea->reg == 15) {
                c->R[15].l += (ea->isize == 4) ? 4 : 2;        // force word align on SP
            } else {
                c->R[ea->reg].l += ea->isize;
            }
            put30(c30, (BYTE *) (& c->result), v->addr.l, ea->isize);
            return;
        case EA_IAD:                                        // indirect -(An)
            c->R[ea->reg].l = v->addr.l;
            put30(c30, (BYTE *) (& c->result), v->addr.l, ea->isize);
            return;
        case EA_IA:                                            // indirect (An)
        case EA_IDA:                                        // indirect (d16,An)
        case EA_IDAX:                                        // indirect (d8, Xn.s, An)
        case EA_IXW:
        case EA_IXL:
        // case EA_IDP:                                        // indirect (d16,PC) is source, no write
        // case EA_IDPX:                                    // indirect (d8, Xn.s, PC) is source, no write
            put30(c30, (BYTE *) (& c->result), v->addr.l, ea->isize);
            return;
        case EA_CCR:
            c->SR.r[0] = c->result.b[0] & 0x1F;
            return;
        case EA_SR:
            c->SR.sr = c->result.w[0] & c->SRmask;
            doSSP30(c30);
            return;
        case EA_USP:                                        // always in super
            if (c->SSP > 0) {
                c->R[16].l = c->result.l;
            } else {
                fprintf(stderr, "USP acces in USER ???\n");
                c->R[15].l = c->result.l;
            }
            return;
        case EA_PREG:
            Mmu30_WriteReg(c30, ea);
            // PMOVE to TC, SRP, CRP, TT0, TT1: the ATC is flushed unless FD (bit 8) = 1
            if ((ea->reg != 4) && !(c->lastPop & 0x0100)) Mmu30_AtcFlushAll(c30);
            break;
        default:
            ea30_bad_write(c30, ea);
            return;
    }
}

#endif /* EA30_H */
