//
//  bus.h
//  Mvme147
//
//  Created by Olivier De Smet on 12/10/2026. & Claude
//

#ifndef BUS_H
#define BUS_H

#include "types.h"

//
// Bus I/O
//

typedef enum BUS_STATE {
    BUS_OK,
    BUS_ERROR,
    ADDRESS_ERROR
} BUS_STATE;

// ROM banks (ROM_BANK1 / ROM_BANK2 configuration lines)
#define ROM_BANK1_BASE  0xFF800000u             // 147Bug socket
#define ROM_BANK2_BASE  0xFFA00000u             // secondary socket
#define ROM_BANK_SIZE   0x00200000u             // 2 MB per bank
#define ROM_END         0xFFC00000u

void Bus_LoadRoms(void);                        // load the banks whose file changed (emulation paused)
const char *Bus_RomLoaded(int b, DWORD *size);  // file of bank b (0/1) and bytes loaded, NULL if empty

// for disassembler

BYTE PeekBYTE(DWORD addr, BYTE fc);
WORD PeekWORD(DWORD addr, BYTE fc);
DWORD PeekDWORD(DWORD addr, BYTE fc);

// cpu access

bool RomPtrMEM30NOMMU(DWORD addr);
bool FbPtrMEM30NOMMU(DWORD addr);           // framebuffer VRAM (fb.c): write entries flagged PC30_VRAM
BYTE *GetPtrMEM30NOMMU(DWORD addr);
BYTE *ReadPtrMEM30NOMMU(DWORD addr, DWORD len);

void WriteMEM30(CPU30 *c30, BYTE *a, DWORD d, BYTE s);
void WriteMEM30NOMMU(CPU30 *c30, BYTE *a, DWORD d, BYTE s);
void ReadMEM30(CPU30 *c30, BYTE *a, DWORD d, BYTE s);
void ReadMEM30NOMMU(CPU30 *c30, BYTE *a, DWORD d, BYTE s);

#endif /* bus_h */
