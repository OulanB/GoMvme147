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

#endif /* FB_H */
