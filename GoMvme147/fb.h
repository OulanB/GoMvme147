//
//  fb.h
//  Mvme147
//
//  Virtual framebuffer and keyboard / mouse (registers of the Em68030 emulator,
//  guest drivers em68030fb / em68030kbd / em68030mouse of Em68030-Guest-NetBSD).
//
//  - VRAM: in System.ram, right after the RAM (System.fbBase..System.fbEnd), seen on the
//    bus like the VME RAM (bus error when the VMEchip forbids the VME accesses), invisible
//    to 147Bug (System.ramMax and the BRAM sizes are unchanged).
//  - EMFB registers at FFFE8000 (64 bytes), EMKM registers at FFFE9000 (32 bytes),
//    only decoded when the framebuffer is enabled (FRAMEBUFFER line), bus error otherwise.
//  - SDL window shown / hidden with F11.
//
//  Created by Olivier De Smet & Claude
//

#ifndef FB_H
#define FB_H

#include "types.h"

#define FB_EMFB_BASE    0xFFFE8000u             // EMFB: framebuffer control (64 bytes)
#define FB_EMKM_BASE    0xFFFE9000u             // EMKM: keyboard / mouse (32 bytes)
#define FB_IO_END       0xFFFEA000u             // end of the decoded I/O window (excluded)

extern volatile int Fb_Dirty;                   // VRAM or palette written since the last Fb_Draw
extern volatile int Fb_FullDirty;               // s86 (B5): palette, ENABLE or reset: whole screen
extern BYTE *Fb_DirtyMap;                       // s86 (B5): one byte per 1 KB of VRAM written

#define FB_GRAN_SHIFT 10                         // dirty map granule: 1 KB of VRAM

// s86 (B5): VRAM write of s bytes at offset off from fbBase (emulation thread): marks the
// granules touched; Fb_Draw converts only the rows of the marked granules
static inline void Fb_MarkDirty(DWORD off, BYTE s) {
    Fb_DirtyMap[off >> FB_GRAN_SHIFT] = 1;
    Fb_DirtyMap[(off + s - 1) >> FB_GRAN_SHIFT] = 1;
    Fb_Dirty = 1;
}

void Fb_Layout(void);                           // fbBase / fbEnd from fbWidth / fbHeight / fbDepth (initSystem)
void Fb_Reset(void);                            // palette, ENABLE, event FIFO (System_Reset)
bool Fb_ParseConfig(const char *param);         // FRAMEBUFFER line: "none" or WxHxD
void Fb_FormatConfig(char *buf, size_t n, int w, int h, int d);   // "none" or WxHxD

void Fb_IoRead(BYTE *dataPtr, DWORD addr, BYTE s);      // bus.c: FFFE8000-FFFE9FFF, s bytes,
void Fb_IoWrite(BYTE *dataPtr, DWORD addr, BYTE s);     // dataPtr[0] = least significant byte

void Fb_Toggle(void);                           // F11: window shown / hidden (main thread)
bool Fb_Event(void *ev);                        // SDL event of the framebuffer window: handled, true
void Fb_Draw(void);                             // main loop (main thread): about 30 Hz, converted when dirty
bool Fb_PasteStatus(int *done, int *total);     // s83: paste in progress, done / total in bytes (main thread)
void Fb_PasteCancel(void);                      // s83: stops the paste in progress (main thread)
#define FB_KEYMAP_COUNT 5                        // s85 (A9): host, us, us-mac, fr, fr-mac
const char *Fb_KeymapName(int k);                // KEYMAP value -> name ("host" if out of range)
int  Fb_KeymapParse(const char *name);           // name -> KEYMAP value, -1 if unknown
bool Fb_Symbolic(void);                          // KEY_INPUT symbolic with a guest keymap

#endif /* FB_H */
