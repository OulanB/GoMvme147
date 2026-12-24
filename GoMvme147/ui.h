//
//  ui.h
//  Mvme147
//
//  Created by Olivier De Smet on 19/05/2026. & Claude
//
//  Configuration interface (microui, SDL rendering), rewritten on 2026-11-26,
//  reorganised by kind of setting on 2026-11-30 (s53).
//

#ifndef UI_H
#define UI_H

typedef struct {
    bool isSDL;
    bool isPseudo;
    char ptty[256];
} UI_TERM;

typedef struct {
    // SCSI: type chosen for each lun (SCSIBUS code: 0 empty, 1 disk, 2 cdrom, 3 tape)
    int  lun[7];

    // memory
    uint32_t ramIN;             // bytes (up to 3 GB of VME RAM: unsigned)
    uint32_t ramL;
    char ramINText[40];
    char ramLText[40];

    // framebuffer (FRAMEBUFFER line: 0 x 0 x 0 = none)
    int  fbW, fbH, fbD;
    int  mmap[7];                       // SCSIMODE per lun (checkbox)
    char fbText[40];

    // processor
    int  freq;
    int  turbo;                 // desired turbo (forced to false while the UI is shown)
    int  ncpu;                  // s96: NCPU
    int  smpThreads;            // s98: SMP_THREADS
    int  fpu882;                // 0 : 68881, 1 : 68882
    char frequencyText[40];
    char fpuText[40];

    // serial
    int     baud;
    char    baudText[40];
    UI_TERM term[4];

    // firmware
    char romFile[2][1024];      // ROM_BANK1 / ROM_BANK2 ("" = empty bank)
    int  rtcBase;               // RTC_BASE: 0 = 1968 (NetBSD), 1970 (Linux), 1900 (OS-9), other year
    int  syncTime;              // CLOCK

    // debugger
    char symFile[1024];         // SYMBOLS ("" = none)
    char dumpFile[1024];        // DUMP_CONSOLE ("" = none)

    // Linux loader (s82: LINUX_BOOT, LINUX_KERNEL, LINUX_INITRD, LINUX_CMDLINE, LINUX_MEM_MAX)
    int  linuxBoot;             // checkbox: Linux at every reset, without 147Bug
    bool linuxBootNow;          // "Boot now": reset + Linux on exit
    int  linuxMemMax;           // MB, 0 = all the RAM (3 GB max)
    char linuxKernel[1024];
    char linuxInitrd[1024];
    char linuxCmdline[256];

    // keyboard (s83: PASTE_RATE)
    int  pasteRate;             // characters/s, 0 = unlimited
    int  keymap;                // s85: KEYMAP (fb.h), guest layout
    int  keySymbolic;           // s85: KEY_INPUT symbolic (checkbox)

    // network (NET_SLIRP_HOSTNAME, NET_HOSTFWD_TCP / _UDP: applied at the next start)
    char netHost[33];
    char netTcp[256];
    char netUdp[256];

    // miscellaneous
    int  ctrlH;
    int  puTest;                // 147Bug confidence test at start-up and on RESET
    int  locked;                // layout locked (positions and sizes kept)
    bool abort;                 // ABORT button pressed (released on leaving the UI)
    bool reset;                 // RESET armed: done on leaving the UI (or on save)

    volatile bool reload;       // configuration reloaded by the dialog: reread System
    char status[256];           // last message (load, save, refused values)
} UI_CONF;

extern UI_CONF ui;

void OpenDialogLoad(int what);  // 0..6: image of a lun, 7: configuration, 8/9: ROM bank 1/2, 10: symbols,
                                // 12/13: Linux kernel / initrd
void OpenDialogSave(int what);  // 1: configuration, 2: console dump

void ui_init(SDL_Window *window, SDL_Renderer *renderer);
void ui_do(SDL_Renderer *renderer);
void ui_event(SDL_Event *event);

void ui_enter(bool turbo);      // turbo: turbo state before entering the UI
bool ui_leave(void);            // applies the settings; then System.turbo = ui.turbo

// called by the file dialogs (main.c)
void ui_load_disk(int lun, const char *path);
bool ui_load_config(const char *path);
bool ui_save_config(const char *path);
void ui_set_path(int what, const char *path);  // ROM bank (8, 9), symbols (10), console dump (11),
                                                // Linux kernel (12) or initrd (13) chosen in a dialog

#endif
