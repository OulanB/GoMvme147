//
//  ui.c
//  Mvme147
//
//  Created by Olivier De Smet on 19/05/2026. & Claude
//
//  Configuration interface (microui, SDL rendering). Rewritten on 2026-11-26, reorganised
//  on 2026-11-30 (s53): one window per kind of setting, every line of the configuration
//  file (except the BRAM, saved by Save Config and shown by the debugger):
//  - Board: frequency, turbo, FPU, RAM, VME RAM, framebuffer, power-up test;
//  - Firmware: ROM_BANK1 / ROM_BANK2 files, RTC year base, clock synchronisation;
//  - SCSI: type, image and SCSIMODE (RAM copy / mmap) of each lun;
//  - Serial: rate, Backspace -> DEL, SDL / pty / link of each port;
//  - Network: fixed addresses (information), DHCP host name, TCP / UDP port forwarding;
//  - Debugger: SYMBOLS file, DUMP_CONSOLE file;
//  - Linux (s82): kernel, initrd, command line, memory, boot at reset, boot now; hidden by
//    default, opened from "Windows..." over the others;
//  - Keyboard (s83): framebuffer paste rate (PASTE_RATE), paste in progress, Cancel; s85: guest layout
//    (KEYMAP) and symbolic typing (KEY_INPUT); hidden by default;
//  - Session: config file, Save / Save As / Load, RESET, ABORT, layout, status line.
//  Settings are applied with the emulation paused (ui_apply) when leaving the UI or before
//  a save. Marks: (R) applied by a reset (armed automatically), (S) at the next start.
//  Windows can be moved, resized, scrolled and closed (Session excepted); "Lock layout"
//  freezes positions and sizes, "Default layout" restores the tiling below. The layout
//  is not saved: every start uses the default tiling.
//

#include "microui.h"
#include <strings.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <arpa/inet.h>

#include "system.h"
#include "net.h"
#include "linux.h"
#include "fb.h"

// #include "atlas.inl"
#include "Roms/monaco.inl"

#include "SDL3/SDL.h"

#include "SDL3/SDL_keycode.h"
#include "SDL3/SDL_mouse.h"

#include "microui.h"
#include "ui.h"

/*
 * UI DEFINITION
 */

static float bg[3] = { 90, 95, 100 };
static SDL_Window *ui_window;
static bool ui_loaded_turbo;                // turbo read by Load Config (for ui.reload)

UI_CONF ui;

static const char *lun_type[4] = { "Empty", "Hard disk", "Cdrom", "Tape" };
static TERMINAL *ui_terms[4] = { &System.TermA, &System.TermB, &System.TermC, &System.TermD };
static const char *ui_term_name[4] = { "SCC1 A tty00", "SCC1 B tty01", "SCC2 A tty02", "SCC2 B tty03" };

// file chosen in a dialog (callback possibly on another thread): taken by ui_do
static char ui_pending_path[1024];
static int  ui_pending_what;
static SDL_AtomicInt ui_pending_on;

//
// windows and default layout (pixels of the 800x600 window)
//
enum { W_BOARD, W_FIRMWARE, W_SCSI, W_SERIAL, W_NETWORK, W_SESSION, W_DEBUGGER, W_LINUX, W_KEYBOARD, W_COUNT };

typedef struct {
    const char *title;                      // also the microui id: never change it at run time
    const char *shortName;                  // "Windows..." menu
    mu_Rect     def;                        // default layout
    int         opt;
    bool        hidden;                     // closed by default (opened from "Windows...")
} UI_WIN;

static const UI_WIN ui_win[W_COUNT] = {
    [W_SESSION]  = { "Session",          "Session",  {   5,   5, 415, 126 }, MU_OPT_NOCLOSE },
    [W_BOARD]    = { "Board",            "Board",    { 425,   5, 370, 126 }, 0 },
    [W_SCSI]     = { "SCSI",             "SCSI",     {   5, 135, 790, 198 }, 0 },
    [W_SERIAL]   = { "Serial ports",     "Serial",   {   5, 337, 470, 150 }, 0 },
    [W_NETWORK]  = { "Network",          "Network",  { 480, 337, 315, 150 }, 0 },
    [W_FIRMWARE] = { "Firmware",         "Firmware", {   5, 491, 470, 102 }, 0 },
    [W_DEBUGGER] = { "Debugger",         "Debugger", { 480, 491, 315, 102 }, 0 },
    [W_LINUX]    = { "Linux",            "Linux",    {  60, 150, 680, 172 }, 0, true },
    [W_KEYBOARD] = { "Keyboard",         "Keyboard", {  80, 340, 470, 150 }, 0, true },
};

static mu_Container *ui_cnt[W_COUNT];       // fetched at root level each frame
static mu_Rect ui_lockRect[W_COUNT];        // positions kept while the layout is locked
static bool ui_layoutReset = true;          // request: default tiling at the next frame (first frame too)
static bool ui_layoutNow;                   // request taken for the frame being built

static int win_begin(mu_Context *ctx, int w) {
    mu_Container *cnt = ui_cnt[w];
    if (ui_layoutNow || (cnt->rect.w == 0)) {
        if (cnt->rect.w == 0 && ui_win[w].hidden) cnt->open = 0;   // first frame: stays closed
        cnt->rect = ui_win[w].def;
        ui_lockRect[w] = ui_win[w].def;             // also the locked layout
        if (ui_layoutNow) cnt->open = ui_win[w].hidden ? 0 : 1;
    }
    if (ui.locked) cnt->rect = ui_lockRect[w];
    else ui_lockRect[w] = cnt->rect;
    return mu_begin_window_ex(ctx, ui_win[w].title, ui_win[w].def, ui_win[w].opt | (ui.locked ? MU_OPT_NORESIZE : 0));
}

static void win_end(mu_Context *ctx, int w) {
    if (ui.locked) ui_cnt[w]->rect = ui_lockRect[w];   // title bar drag cancelled
    mu_end_window(ctx);
}

static void raj_texts(void) {
    snprintf(ui.ramINText, sizeof(ui.ramINText), "RAM %u MB", ui.ramIN >> 20);
    snprintf(ui.ramLText, sizeof(ui.ramLText), "VME %u MB", ui.ramL >> 20);
    char fb[24];
    Fb_FormatConfig(fb, sizeof(fb), ui.fbW, ui.fbH, ui.fbD);
    snprintf(ui.fbText, sizeof(ui.fbText), "FB %s", fb);
    snprintf(ui.frequencyText, sizeof(ui.frequencyText), "CPU %d MHz", ui.freq / 1000000);
    snprintf(ui.fpuText, sizeof(ui.fpuText), "FPU MC%s", ui.fpu882 ? "68882" : "68881");
    if (ui.baud)
        snprintf(ui.baudText, sizeof(ui.baudText), "Serial : %d bauds", ui.baud);
    else
        snprintf(ui.baudText, sizeof(ui.baudText), "Serial : instantaneous");
}

static void close_popup(mu_Container *pop) {
    raj_texts();
    if (pop)
        pop->open = 0;
}

// current System state -> UI fields
static void ui_fill(bool turbo) {
    for (int lun = 0; lun < 7; lun++)
        ui.lun[lun] = System.Io.ScsiLun[lun];
    ui.ramIN = System.size_ramIN;
    ui.ramL = System.size_ramVMEL;
    for (int i = 0; i < 7; i++)
        ui.mmap[i] = System.scsiMmap[i] ? 1 : 0;
    ui.fbW = System.fbWidth;
    ui.fbH = System.fbHeight;
    ui.fbD = System.fbDepth;
    ui.freq = System.freq;
    ui.turbo = turbo ? 1 : 0;
    ui.fpu882 = System.is68882 ? 1 : 0;
    ui.ncpu = System.ncpu > 1 ? System.ncpu : 1;
    ui.smpThreads = System.smpThreads;
    ui.baud = (int)System.serial_baud;
    for (int i = 0; i < 4; i++) {
        ui.term[i].isSDL = ui_terms[i]->isSDL;
        ui.term[i].isPseudo = ui_terms[i]->isPseudo;
        strncpy(ui.term[i].ptty, ui_terms[i]->ptty, sizeof(ui.term[i].ptty) - 1);
        ui.term[i].ptty[sizeof(ui.term[i].ptty) - 1] = 0;
    }
    ui.syncTime = System.syncTime ? 1 : 0;
    ui.ctrlH = System.ctrlH_del ? 1 : 0;
    ui.puTest = System.puTest ? 1 : 0;
    ui.abort = System.Io.Pcc.r.abort_int_ctrl.abort ? true : false;
    for (int b = 0; b < 2; b++)
        snprintf(ui.romFile[b], sizeof(ui.romFile[b]), "%s", System.romFile[b]);
    ui.rtcBase = System.rtcBase;
    snprintf(ui.symFile, sizeof(ui.symFile), "%s", System.symFile);
    snprintf(ui.dumpFile, sizeof(ui.dumpFile), "%s", System.dumpConsole);
    ui.pasteRate = (int)System.pasteRate;
    ui.keymap = System.keymap;
    ui.keySymbolic = System.keySymbolic ? 1 : 0;
    ui.linuxBoot = System.linuxBoot ? 1 : 0;
    ui.linuxBootNow = false;
    ui.linuxMemMax = (int)System.linuxMemMax;
    snprintf(ui.linuxKernel, sizeof(ui.linuxKernel), "%s", System.linuxKernel);
    snprintf(ui.linuxInitrd, sizeof(ui.linuxInitrd), "%s", System.linuxInitrd);
    snprintf(ui.linuxCmdline, sizeof(ui.linuxCmdline), "%s", System.linuxCmdline);
    snprintf(ui.netHost, sizeof(ui.netHost), "%s", NetCfg.hostname);
    Net_FormatFwd(ui.netTcp, sizeof(ui.netTcp), NetCfg.tcp, NetCfg.nTcp);
    Net_FormatFwd(ui.netUdp, sizeof(ui.netUdp), NetCfg.udp, NetCfg.nUdp);
    raj_texts();
}

static void status_add(const char *msg) {
    size_t l = strlen(ui.status);
    snprintf(ui.status + l, sizeof(ui.status) - l, "%s%s", l ? " / " : "", msg);
    fprintf(stderr, "UI: %s\n", msg);
}

// UI fields -> System, emulation paused; full reset if armed
static void ui_apply(void) {
    System_Pause();
#ifdef TRACE_MODE
    // frozen configuration: UI changes ignored, the values of the reference's
    // configuration file are kept (s84: they are no longer fixed by build_options.h)
    ui.freq = System.freq;                          // Hz
    ui.turbo = 0;
    ui.ramIN = System.size_ramIN;
    ui.ramL = System.size_ramVMEL;
    ui.fbW = ui.fbH = ui.fbD = 0;                   // no framebuffer
    for (int i = 0; i < 7; i++)
        ui.mmap[i] = 0;                             // RAM copies: images never written
    ui.rtcBase = System.rtcBase;
    ui.linuxBoot = System.linuxBoot ? 1 : 0;
    ui.linuxBootNow = false;
#ifdef TRACE_SERIAL_BAUD
    ui.baud = TRACE_SERIAL_BAUD;
#endif
#ifdef TRACE_ROM_BANK1
    snprintf(ui.romFile[0], sizeof(ui.romFile[0]), "%s", TRACE_ROM_BANK1);
#endif
#ifdef TRACE_ROM_BANK2
    snprintf(ui.romFile[1], sizeof(ui.romFile[1]), "%s", TRACE_ROM_BANK2);
#endif
    for (int i = 0; i < 4; i++) {
        ui.term[i].isSDL = true;
        ui.term[i].isPseudo = false;
        ui.term[i].ptty[0] = 0;
    }
#endif
    bool restart = ui.reset;
#ifndef TRACE_MODE
    System.smpThreads = ui.smpThreads != 0;                 // s98: from the next slice, no reset
    if (ui.ncpu != (System.ncpu > 1 ? System.ncpu : 1)) {   // s96: controller and secondaries, reset required
        System.ncpu = ui.ncpu;
        restart = true;
    }
#endif
    if ((ui.ramIN != System.size_ramIN) || (ui.ramL != System.size_ramVMEL)) {
        System.size_ramIN = ui.ramIN;
        System.size_ramVMEL = ui.ramL;
        restart = true;                             // new RAM: reset required
    }
    for (int i = 0; i < 7; i++)                     // SCSIMODE: applied at the next load of the image
        System.scsiMmap[i] = (ui.mmap[i] != 0);
    if ((ui.fbW != System.fbWidth) || (ui.fbH != System.fbHeight) || (ui.fbD != System.fbDepth)) {
        System.fbWidth = (WORD)ui.fbW;
        System.fbHeight = (WORD)ui.fbH;
        System.fbDepth = (BYTE)ui.fbD;
        restart = true;                             // VRAM after the RAM: reset required
    }
    if ((ui.fpu882 != 0) != (System.is68882 != 0)) {
        System.is68882 = ui.fpu882 ? 1 : 0;
        restart = true;                             // FSAVE frames of the other model: reset required
    }
    for (int b = 0; b < 2; b++) {                   // ROM banks: loaded by the reset (System_Restart)
        if (strcmp(ui.romFile[b], System.romFile[b]) != 0) {
            snprintf(System.romFile[b], sizeof(System.romFile[b]), "%s", ui.romFile[b]);
            restart = true;
        }
    }
    if (ui.freq != (int)System.freq) {
        System.freq = ui.freq;
        freqChange();
    }
    System.serial_baud = (DWORD)ui.baud;
    System.ctrlH_del = (ui.ctrlH != 0);
    System.syncTime = (ui.syncTime != 0);
    System.puTest = (ui.puTest != 0);
    int base = ui.rtcBase;
    if (base != System.rtcBase) {                   // year register rewritten with the new base
        System.rtcBase = base;
        if (System.syncTime)
            Io_Clock_Sync();
    }
    if (strcmp(ui.symFile, System.symFile) != 0) {  // debugger symbols
        if (ui.symFile[0] == 0) {
            Dbg_ClearSymbols();
        } else {
            char path[1024];
            if (!expandPath(ui.symFile, path)) snprintf(path, sizeof(path), "%s", ui.symFile);
            if (!Dbg_LoadSymbols(path)) {
                status_add("SYMBOLS: not a valid map file (see stderr), previous table kept");
                snprintf(ui.symFile, sizeof(ui.symFile), "%s", System.symFile);
            }
        }
    }
    if (strcmp(ui.dumpFile, System.dumpConsole) != 0) {    // console dump
        snprintf(System.dumpConsole, sizeof(System.dumpConsole), "%s", ui.dumpFile);
        Terminal_SetDump(&System.TermA, System.dumpConsole);
    }
    System.pasteRate = (DWORD)ui.pasteRate;         // keyboard: used by the next paste pass
    System.keymap = ui.keymap;                      // s85: paste and symbolic typing
    System.keySymbolic = (ui.keySymbolic != 0);
    System.linuxBoot = (ui.linuxBoot != 0);         // Linux loader: used at the next reset
    System.linuxMemMax = (DWORD)ui.linuxMemMax;
    snprintf(System.linuxKernel, sizeof(System.linuxKernel), "%s", ui.linuxKernel);
    snprintf(System.linuxInitrd, sizeof(System.linuxInitrd), "%s", ui.linuxInitrd);
    snprintf(System.linuxCmdline, sizeof(System.linuxCmdline), "%s", ui.linuxCmdline);
    if (ui.linuxBootNow) {                          // "Boot now": reset, then Linux once
        System.linuxBootOnce = true;
        ui.linuxBootNow = false;
        restart = true;
    }
    if (Net_HostnameOk(ui.netHost)) {               // network: used at the next start
        snprintf(NetCfg.hostname, sizeof(NetCfg.hostname), "%s", ui.netHost);
    } else {
        status_add("host name: 1 to 32 letters, digits, '-' or '.'");
        snprintf(ui.netHost, sizeof(ui.netHost), "%s", NetCfg.hostname);
    }
    if (!Net_ParseFwd(ui.netTcp, NetCfg.tcp, &NetCfg.nTcp)) {
        status_add("TCP forwards: host:guest[,host:guest...] or none");
        Net_FormatFwd(ui.netTcp, sizeof(ui.netTcp), NetCfg.tcp, NetCfg.nTcp);
    }
    if (!Net_ParseFwd(ui.netUdp, NetCfg.udp, &NetCfg.nUdp)) {
        status_add("UDP forwards: host:guest[,host:guest...] or none");
        Net_FormatFwd(ui.netUdp, sizeof(ui.netUdp), NetCfg.udp, NetCfg.nUdp);
    }
    for (int lun = 0; lun < 7; lun++)               // types: taken into account at restart
        System.Io.ScsiLun[lun] = (BYTE)ui.lun[lun];
    for (int i = 0; i < 4; i++) {
        TERMINAL *t = ui_terms[i];
        if ((t->isSDL != ui.term[i].isSDL) || (t->isPseudo != ui.term[i].isPseudo) || strcmp(t->ptty, ui.term[i].ptty)) {
            Terminal_Reconfigure(t, ui.term[i].isSDL, ui.term[i].isPseudo, ui.term[i].ptty);
            ui.term[i].isSDL = t->isSDL;            // what was actually obtained (pty refused...)
            ui.term[i].isPseudo = t->isPseudo;
        }
    }
    if (restart) {
        System_Restart();                           // also releases ABORT, PURESET according to puTest; ROM banks
        ui.reset = false;
        ui.abort = false;
    }
    System_Resume();
}

static void ui_abort(void) {
    System_Pause();
    Pcc_Abort(ui.abort);                            // press: INT + NMI if IEN; release: ABS only
    System_Resume();
    snprintf(ui.status, sizeof(ui.status), ui.abort ? "ABORT pressed (released by a second click or when leaving the UI)" : "ABORT released");
}

//
// file dialogs (called from main.c)
//
void ui_load_disk(int lun, const char *path) {
    if ((lun < 0) || (lun > 6) || (path == NULL))
        return;
    System_Pause();
    System.scsiMmap[lun] = (ui.mmap[lun] != 0);     // mode of the checkbox for this load
    if ((ui.lun[lun] != 0) && (Scsi_DeviceType(lun) == ui.lun[lun])) {
        bool ok = Scsi_LoadDevice(lun, path);       // device attached: image replaced
        snprintf(ui.status, sizeof(ui.status), "lun %d : %s %s", lun, ok ? "loaded" : "LOAD FAILED", path);
    } else {                                        // type changed: image for the restart
        strncpy(System.scsiNextPath[lun], path, sizeof(System.scsiNextPath[lun]) - 1);
        snprintf(ui.status, sizeof(ui.status), "lun %d : %s at next start", lun, path);
    }
    System_Resume();
}

bool ui_load_config(const char *path) {
    TERMINAL *t;
    UI_TERM old[4], neu[4];
    System_Pause();
    for (int i = 0; i < 4; i++) {                   // actual state of the terminals
        t = ui_terms[i];
        old[i].isSDL = t->isSDL;
        old[i].isPseudo = t->isPseudo;
        memcpy(old[i].ptty, t->ptty, sizeof(old[i].ptty));
    }
    System.cfgRuntime = true;
    bool ok = loadSystemConfig((char *)path);
    System.cfgRuntime = false;
    if (ok) {
        for (int i = 0; i < 4; i++) {               // loadSystemConfig wrote the fields: put them
            t = ui_terms[i];                        // back and reconfigure cleanly
            neu[i].isSDL = t->isSDL;
            neu[i].isPseudo = t->isPseudo;
            memcpy(neu[i].ptty, t->ptty, sizeof(neu[i].ptty));
            t->isSDL = old[i].isSDL;
            t->isPseudo = old[i].isPseudo;
            memcpy(t->ptty, old[i].ptty, sizeof(t->ptty));
            Terminal_Reconfigure(t, neu[i].isSDL, neu[i].isPseudo, neu[i].ptty);
        }
        Terminal_SetDump(&System.TermA, System.dumpConsole);   // DUMP_CONSOLE of the new file
        ui_loaded_turbo = System.turbo;
        if (System.ui)
            System.turbo = false;                   // normal speed while the UI is shown
        freqChange();
        System_Restart();                           // RAM, FPU, BRAM: full reset
        ui.reset = false;
        ui.reload = true;                           // reread System in the UI (ui_do)
        snprintf(ui.status, sizeof(ui.status), "config loaded (reset done; SCSI bus and network at next start)");
    } else {
        snprintf(ui.status, sizeof(ui.status), "CONFIG LOAD FAILED : %s", path);
    }
    System_Resume();
    return ok;
}

bool ui_save_config(const char *path) {
    ui_apply();                                     // what is shown is what is saved
    System_Pause();                                 // BRAM and state consistent
    bool t = System.turbo;
    System.turbo = ui.turbo;                        // turbo is forced to false while in the UI
    bool ok = saveSystemConfig((char *)path);
    System.turbo = t;
    System_Resume();
    snprintf(ui.status, sizeof(ui.status), "%s %s", ok ? "config saved :" : "CONFIG SAVE FAILED :", path);
    return ok;
}

//
// dialogs: ROM banks (8, 9) and symbols (10)
//
void ui_set_path(int what, const char *path) {
    if (path == NULL) return;
    snprintf(ui_pending_path, sizeof(ui_pending_path), "%s", path);
    ui_pending_what = what;
    SDL_SetAtomicInt(&ui_pending_on, 1);
}

static void ui_take_path(void) {
    if (SDL_GetAtomicInt(&ui_pending_on) == 0) return;
    if ((ui_pending_what == 8) || (ui_pending_what == 9))
        snprintf(ui.romFile[ui_pending_what - 8], sizeof(ui.romFile[0]), "%s", ui_pending_path);
    else if (ui_pending_what == 10)
        snprintf(ui.symFile, sizeof(ui.symFile), "%s", ui_pending_path);
    else if (ui_pending_what == 11)
        snprintf(ui.dumpFile, sizeof(ui.dumpFile), "%s", ui_pending_path);
    else if (ui_pending_what == 12)
        snprintf(ui.linuxKernel, sizeof(ui.linuxKernel), "%s", ui_pending_path);
    else if (ui_pending_what == 13)
        snprintf(ui.linuxInitrd, sizeof(ui.linuxInitrd), "%s", ui_pending_path);
    SDL_SetAtomicInt(&ui_pending_on, 0);
}

static void color_text_begin(mu_Context *ctx, bool on, int r, int g, int b, mu_Color *save) {
    *save = ctx->style->colors[MU_COLOR_TEXT];
    if (on) {
        ctx->style->colors[MU_COLOR_TEXT].r = r;
        ctx->style->colors[MU_COLOR_TEXT].g = g;
        ctx->style->colors[MU_COLOR_TEXT].b = b;
    }
}

//
// windows
//
static void board_window(mu_Context *ctx) {
    static const int mhz[] = { 16, 20, 25, 33, 50, 100, 200, 300, 400 };
    static const int ramIN_kb[] = { 8192, 16384, 32768 };
    static const int ramL_mb[] = { 0, 4, 8, 16, 32, 64, 128, 256, 512, 1024, 2048, 3072 };
    static const int fbModes[][3] = {
        { 0, 0, 0 }, { 640, 480, 8 }, { 800, 600, 8 }, { 1024, 768, 8 }, { 1152, 900, 8 },
        { 1280, 1024, 8 }, { 1024, 768, 16 }, { 1152, 722, 16 }, { 1280, 720, 16 }, { 1280, 1024, 16 },
        { 1728, 1084, 16 }, { 1024, 768, 32 }, { 1152, 722, 32 }, { 1280, 720, 32 }, { 1728, 1084, 32 }
    };
    char buf[32];
    if (!win_begin(ctx, W_BOARD)) return;

    mu_push_id(ctx, "cpu", 3);                     // the "change" buttons need distinct ids
    mu_layout_row(ctx, 3, (int[]) { 150, 60, -1 }, 0);
    mu_label(ctx, ui.frequencyText);
    if (mu_button(ctx, "change")) { mu_open_popup(ctx, "FrequencyT"); }
    if (mu_begin_popup(ctx, "FrequencyT")) {
        mu_Container *pop = mu_get_current_container(ctx);
        mu_layout_row(ctx, 1, (int[]) { 100 }, 24);
        for (int k = 0; k < (int)(sizeof(mhz) / sizeof(mhz[0])); k++) {
            snprintf(buf, sizeof(buf), "%3d MHz", mhz[k]);
            if (mu_button(ctx, buf)) { ui.freq = mhz[k] * 1000000; close_popup(pop); }
        }
        mu_end_popup(ctx);
    }
    mu_checkbox(ctx, "Turbo", &ui.turbo);
    mu_pop_id(ctx);

    mu_layout_row(ctx, 3, (int[]) { 150, 60, -1 }, 0);
    mu_label(ctx, ui.fpuText);
    if (mu_button(ctx, "model")) { mu_open_popup(ctx, "FpuT"); }
    if (mu_begin_popup(ctx, "FpuT")) {
        mu_Container *pop = mu_get_current_container(ctx);
        mu_layout_row(ctx, 1, (int[]) { 100 }, 24);
        for (int k = 0; k < 2; k++) {
            if (mu_button(ctx, k ? "MC68882" : "MC68881")) {
                ui.fpu882 = k;
                close_popup(pop);
            }
        }
        mu_end_popup(ctx);
    }
    mu_checkbox(ctx, "Power-up test (R)", &ui.puTest);

    mu_push_id(ctx, "ram", 3);
    mu_layout_row(ctx, 4, (int[]) { 85, 55, 110, -1 }, 0);
    mu_label(ctx, ui.ramINText);
    if (mu_button(ctx, "change")) { mu_open_popup(ctx, "Int RAM"); }
    if (mu_begin_popup(ctx, "Int RAM")) {
        mu_Container *pop = mu_get_current_container(ctx);
        mu_layout_row(ctx, 1, (int[]) { 120 }, 24);
        for (int k = 0; k < (int)(sizeof(ramIN_kb) / sizeof(ramIN_kb[0])); k++) {
            snprintf(buf, sizeof(buf), "%5d MB", ramIN_kb[k] / 1024);
            if (mu_button(ctx, buf)) { ui.ramIN = (uint32_t)ramIN_kb[k] * 1024u; close_popup(pop); }
        }
        mu_end_popup(ctx);
    }
    mu_pop_id(ctx);
    mu_push_id(ctx, "vme", 3);
    mu_label(ctx, ui.ramLText);
    if (mu_button(ctx, "change")) { mu_open_popup(ctx, "VME RAM"); }
    if (mu_begin_popup(ctx, "VME RAM")) {
        mu_Container *pop = mu_get_current_container(ctx);
        mu_layout_row(ctx, 1, (int[]) { 120 }, 24);
        for (int k = 0; k < (int)(sizeof(ramL_mb) / sizeof(ramL_mb[0])); k++) {
            if (ramL_mb[k] >= 1024) snprintf(buf, sizeof(buf), "%5d GB", ramL_mb[k] / 1024);
            else snprintf(buf, sizeof(buf), "%5d MB", ramL_mb[k]);
            if (mu_button(ctx, buf)) { ui.ramL = (uint32_t)ramL_mb[k] << 20; close_popup(pop); }
        }
        mu_end_popup(ctx);
    }
    mu_pop_id(ctx);

    mu_push_id(ctx, "fb", 2);
    mu_layout_row(ctx, 5, (int[]) { 140, 60, 30, 58, -1 }, 0);
    mu_label(ctx, ui.fbText);
    if (mu_button(ctx, "change")) { mu_open_popup(ctx, "Display"); }
    if (mu_begin_popup(ctx, "Display")) {
        mu_Container *pop = mu_get_current_container(ctx);
        mu_layout_row(ctx, 1, (int[]) { 120 }, 24);
        for (int k = 0; k < (int)(sizeof(fbModes) / sizeof(fbModes[0])); k++) {
            Fb_FormatConfig(buf, sizeof(buf), fbModes[k][0], fbModes[k][1], fbModes[k][2]);
            if (mu_button(ctx, buf)) {
                ui.fbW = fbModes[k][0];
                ui.fbH = fbModes[k][1];
                ui.fbD = fbModes[k][2];
                close_popup(pop);
            }
        }
        mu_end_popup(ctx);
    }
    bool memChanged = (ui.ramIN != System.size_ramIN) || (ui.ramL != System.size_ramVMEL) ||
                      (ui.fpu882 != (System.is68882 != 0)) || (ui.fbW != System.fbWidth) ||
                      (ui.fbH != System.fbHeight) || (ui.fbD != System.fbDepth) ||
                      (ui.ncpu != (System.ncpu > 1 ? System.ncpu : 1));
    mu_label(ctx, memChanged ? "(R)!" : "(R)");     // !: reset on exit
    mu_pop_id(ctx);
    mu_push_id(ctx, "ncpu", 4);                     // s96: number of CPUs (SMP controller above 1)
    static const int cpus[] = { 1, 2, 3, 4, 8, 16 };
    snprintf(buf, sizeof(buf), "CPUs %d", ui.ncpu);
    mu_label(ctx, buf);
    if (mu_button(ctx, "change")) { mu_open_popup(ctx, "CpuT"); }
    if (mu_begin_popup(ctx, "CpuT")) {
        mu_Container *pop = mu_get_current_container(ctx);
        mu_layout_row(ctx, 1, (int[]) { 60 }, 24);
        for (int k = 0; k < (int)(sizeof(cpus) / sizeof(cpus[0])); k++) {
            snprintf(buf, sizeof(buf), "%2d", cpus[k]);
            if (mu_button(ctx, buf)) { ui.ncpu = cpus[k]; close_popup(pop); }
        }
        mu_end_popup(ctx);
    }
    mu_checkbox(ctx, "threads", &ui.smpThreads);    // s98: one host thread per CPU (no effect with 1 CPU)
    mu_pop_id(ctx);
    win_end(ctx, W_BOARD);
}

static void firmware_window(mu_Context *ctx) {
    char buf[48];
    if (!win_begin(ctx, W_FIRMWARE)) return;
    for (int b = 0; b < 2; b++) {
        mu_push_id(ctx, &b, sizeof(b));
        mu_layout_row(ctx, 5, (int[]) { 50, 240, 45, 45, -1 }, 0);
        mu_label(ctx, b ? "Bank 2" : "Bank 1");
        mu_textbox(ctx, ui.romFile[b], sizeof(ui.romFile[b]));
        if (mu_button(ctx, "Load")) { OpenDialogLoad(8 + b); }
        if (mu_button(ctx, "Clear")) { ui.romFile[b][0] = 0; }
        DWORD size;
        const char *f = Bus_RomLoaded(b, &size);
        if (strcmp(ui.romFile[b], System.romFile[b]) != 0) snprintf(buf, sizeof(buf), "(R) on exit");
        else if (f) snprintf(buf, sizeof(buf), "%u KB", (unsigned)(size >> 10));
        else snprintf(buf, sizeof(buf), "empty (FF)");
        mu_label(ctx, buf);
        mu_pop_id(ctx);
    }
    mu_layout_row(ctx, 3, (int[]) { 100, 105, -1 }, 0);
    mu_label(ctx, "RTC year base");
    {   // presets cycled by the button; another year from the config is shown as is
        char rb[24];
        switch (ui.rtcBase) {
            case 0:    snprintf(rb, sizeof(rb), "1968 (NetBSD)"); break;
            case 1970: snprintf(rb, sizeof(rb), "1970 (Linux)"); break;
            case 1900: snprintf(rb, sizeof(rb), "1900 (OS-9)"); break;
            default:   snprintf(rb, sizeof(rb), "%d", ui.rtcBase); break;
        }
        if (mu_button(ctx, rb))
            ui.rtcBase = (ui.rtcBase == 0) ? 1970 : (ui.rtcBase == 1970) ? 1900 : 0;
    }
    mu_checkbox(ctx, "Sync with host clock", &ui.syncTime);
    win_end(ctx, W_FIRMWARE);
}

static void scsi_window(mu_Context *ctx) {
    if (!win_begin(ctx, W_SCSI)) return;
    char buf[64];
    for (int lun = 0; lun < 7; lun++) {
        mu_push_id(ctx, &lun, sizeof(lun));
        mu_layout_row(ctx, 6, (int[]) { 60, 95, 50, 50, 85, -1 }, 0);
        snprintf(buf, sizeof(buf), "Lun %d", lun);
        if (mu_button(ctx, buf)) { mu_open_popup(ctx, "type"); }
        if (mu_begin_popup(ctx, "type")) {
            mu_Container *pop = mu_get_current_container(ctx);
            mu_layout_row(ctx, 1, (int[]) { 120 }, 24);
            for (int k = 0; k < 4; k++) {
                if (mu_button(ctx, lun_type[k])) {
                    if (ui.lun[lun] != k)
                        System.scsiNextPath[lun][0] = 0;    // other type: image to choose
                    ui.lun[lun] = k;
                    close_popup(pop);
                }
            }
            mu_end_popup(ctx);
        }
        int live = Scsi_DeviceType(lun);
        bool pending = (ui.lun[lun] != live);
        const char *snap = Scsi_SnapshotFile(lun);  // s94b: private copy, neither the image nor the snapshot is written
        if (pending)
            snprintf(buf, sizeof(buf), "%s (S)", lun_type[ui.lun[lun] & 3]);
        else
            snprintf(buf, sizeof(buf), "%s", lun_type[live & 3]);
        mu_label(ctx, buf);
        if (mu_button(ctx, "Save")) {
            System_Pause();
            bool ok = !pending && (live == 1) && Scsi_SaveDevice(lun);
            System_Resume();
            snprintf(ui.status, sizeof(ui.status), "lun %d : %s", lun, ok ? "image saved" :
                     snap ? "snapshot disk, not saved (debugger: snap save name)" : "nothing saved (hard disk only)");
        }
        if (mu_button(ctx, "Load")) { OpenDialogLoad(lun); }
        int kind = ui.lun[lun] & 3;                 // disk / CD-ROM: RAM copy or mmap (SCSIMODE)
        if (snap && !pending) {
            mu_label(ctx, "private");
        } else if ((kind == 1) || (kind == 2)) {
            bool cur = Scsi_DeviceMmap(lun);
            bool loaded = !pending && Scsi_PathPtr(lun, true)[0];
            mu_checkbox(ctx, (loaded && ((ui.mmap[lun] != 0) != cur)) ? "mmap (S)" : "mmap", &ui.mmap[lun]);
        } else {
            mu_label(ctx, "");                      // tape: always the file
        }
        if (pending)
            snprintf(buf, sizeof(buf), "(S) %s now, %s at next start", lun_type[live & 3], lun_type[ui.lun[lun] & 3]);
        if (snap && !pending) {                     // .../name/diskN.img: name of the snapshot
            const char *end = strrchr(snap, '/'), *p = end;
            while (p && p > snap && p[-1] != '/') p--;
            snprintf(buf, sizeof(buf), "snapshot %.*s: changes lost at exit", end ? (int)((end - p) > 30 ? 30 : (end - p)) : 0, end ? p : "");
        }
        mu_label(ctx, (snap && !pending) ? buf : pending ? (System.scsiNextPath[lun][0] ? System.scsiNextPath[lun] : buf)
                              : Scsi_PathPtr(lun, true));
        mu_pop_id(ctx);
    }
    win_end(ctx, W_SCSI);
}

static void serial_window(mu_Context *ctx) {
    static const int bauds[] = { 0, 1200, 9600, 19200, 38400, 57600, 115200 };   // 1200: unpatched GENERIC 11.1 at 33 MHz (zsc race)
    char buf[32];
    if (!win_begin(ctx, W_SERIAL)) return;
    mu_layout_row(ctx, 3, (int[]) { 170, 60, -1 }, 0);
    mu_label(ctx, ui.baudText);
    if (mu_button(ctx, "change")) { mu_open_popup(ctx, "BaudT"); }
    if (mu_begin_popup(ctx, "BaudT")) {
        mu_Container *pop = mu_get_current_container(ctx);
        mu_layout_row(ctx, 1, (int[]) { 120 }, 24);
        for (int k = 0; k < (int)(sizeof(bauds) / sizeof(bauds[0])); k++) {
            if (bauds[k]) snprintf(buf, sizeof(buf), "%6d", bauds[k]);
            else snprintf(buf, sizeof(buf), "instantaneous");
            if (mu_button(ctx, buf)) { ui.baud = bauds[k]; close_popup(pop); }
        }
        mu_end_popup(ctx);
    }
    mu_checkbox(ctx, "SDL Backspace -> DEL", &ui.ctrlH);
    for (int i = 0; i < 4; i++) {
        mu_push_id(ctx, &i, sizeof(i));
        mu_layout_row(ctx, 5, (int[]) { 100, 50, 50, 35, -1 }, 0);
        mu_label(ctx, ui_term_name[i]);
        int sdl = ui.term[i].isSDL, pty = ui.term[i].isPseudo;
        mu_checkbox(ctx, "SDL", &sdl);
        mu_checkbox(ctx, "pty", &pty);
        ui.term[i].isSDL = (sdl != 0);
        ui.term[i].isPseudo = (pty != 0);
        mu_label(ctx, "link");
        mu_textbox(ctx, ui.term[i].ptty, sizeof(ui.term[i].ptty));
        mu_pop_id(ctx);
    }
    win_end(ctx, W_SERIAL);
}

static int mask_prefix(const char *mask) {
    struct in_addr m;
    if (inet_pton(AF_INET, mask, &m) != 1) return 0;
    return __builtin_popcount(m.s_addr);
}

static void network_window(mu_Context *ctx) {
    char buf[96];
    if (!win_begin(ctx, W_NETWORK)) return;
    mu_layout_row(ctx, 1, (int[]) { -1 }, 0);
    snprintf(buf, sizeof(buf), "%s/%d  gw %s  dns %s", NET_SLIRP_NETWORK, mask_prefix(NET_SLIRP_NETMASK),
             NET_SLIRP_HOST, NET_SLIRP_DNS);
    mu_label(ctx, buf);
    snprintf(buf, sizeof(buf), "guest %s (fixed), slirp %s%s", NET_SLIRP_DHCP,
             Net_Running() ? "running" : "off", Net_Pending() ? ", changes (S)" : "");
    mu_label(ctx, buf);
    mu_layout_row(ctx, 2, (int[]) { 75, -1 }, 0);
    mu_label(ctx, "Host name");
    mu_textbox(ctx, ui.netHost, sizeof(ui.netHost));
    mu_label(ctx, "TCP fwd (S)");
    mu_textbox(ctx, ui.netTcp, sizeof(ui.netTcp));
    mu_label(ctx, "UDP fwd (S)");
    mu_textbox(ctx, ui.netUdp, sizeof(ui.netUdp));
    win_end(ctx, W_NETWORK);
}

static void debugger_window(mu_Context *ctx) {
    char buf[64];
    if (!win_begin(ctx, W_DEBUGGER)) return;
    mu_layout_row(ctx, 4, (int[]) { 40, 175, 45, -1 }, 0);
    mu_label(ctx, "Map");
    mu_textbox(ctx, ui.symFile, sizeof(ui.symFile));
    if (mu_button(ctx, "Load")) { OpenDialogLoad(10); }
    if (mu_button(ctx, "Clear")) { ui.symFile[0] = 0; }
    mu_push_id(ctx, "dump", 4);
    mu_label(ctx, "Dump");
    mu_textbox(ctx, ui.dumpFile, sizeof(ui.dumpFile));
    if (mu_button(ctx, "File")) { OpenDialogSave(2); }
    if (mu_button(ctx, "Clear")) { ui.dumpFile[0] = 0; }
    mu_pop_id(ctx);
    mu_layout_row(ctx, 1, (int[]) { -1 }, 0);
    int n = Dbg_SymbolCount();
    char sym[32];
    if (strcmp(ui.symFile, System.symFile) != 0) snprintf(sym, sizeof(sym), "map loaded on exit");
    else if (n) snprintf(sym, sizeof(sym), "%d symbols", n);
    else snprintf(sym, sizeof(sym), "no symbols");
    snprintf(buf, sizeof(buf), "%s, console dump %s", sym,
             (strcmp(ui.dumpFile, System.dumpConsole) != 0) ? "on exit" : (System.TermA.fd ? "on" : "off"));
    mu_label(ctx, buf);
    win_end(ctx, W_DEBUGGER);
}

static void linux_window(mu_Context *ctx) {
    static const int memMB[] = { 0, 16, 32, 64, 128, 256, 512, 1024, 2048, 3072 };
    char buf[64];
    if (!win_begin(ctx, W_LINUX)) return;
    mu_push_id(ctx, "kernel", 6);
    mu_layout_row(ctx, 4, (int[]) { 60, 470, 45, -1 }, 0);
    mu_label(ctx, "Kernel");
    mu_textbox(ctx, ui.linuxKernel, sizeof(ui.linuxKernel));
    if (mu_button(ctx, "Load")) { OpenDialogLoad(12); }
    if (mu_button(ctx, "Clear")) { ui.linuxKernel[0] = 0; }
    mu_pop_id(ctx);
    mu_layout_row(ctx, 2, (int[]) { 60, -1 }, 0);
    mu_label(ctx, "");
    mu_label(ctx, Linux_KernelInfo(ui.linuxKernel));
    mu_push_id(ctx, "initrd", 6);
    mu_layout_row(ctx, 4, (int[]) { 60, 470, 45, -1 }, 0);
    mu_label(ctx, "Initrd");
    mu_textbox(ctx, ui.linuxInitrd, sizeof(ui.linuxInitrd));
    if (mu_button(ctx, "Load")) { OpenDialogLoad(13); }
    if (mu_button(ctx, "Clear")) { ui.linuxInitrd[0] = 0; }
    mu_pop_id(ctx);
    mu_layout_row(ctx, 2, (int[]) { 60, -1 }, 0);
    mu_label(ctx, "Cmdline");
    mu_textbox(ctx, ui.linuxCmdline, sizeof(ui.linuxCmdline));

    mu_layout_row(ctx, 4, (int[]) { 150, 60, 240, -1 }, 0);
    if (ui.linuxMemMax == 0) snprintf(buf, sizeof(buf), "Memory: all (3 GB max)");
    else if (ui.linuxMemMax >= 1024) snprintf(buf, sizeof(buf), "Memory: %d GB", ui.linuxMemMax / 1024);
    else snprintf(buf, sizeof(buf), "Memory: %d MB", ui.linuxMemMax);
    mu_label(ctx, buf);
    if (mu_button(ctx, "change")) { mu_open_popup(ctx, "LinuxMemT"); }
    if (mu_begin_popup(ctx, "LinuxMemT")) {
        mu_Container *pop = mu_get_current_container(ctx);
        mu_layout_row(ctx, 1, (int[]) { 140 }, 24);
        for (int k = 0; k < (int)(sizeof(memMB) / sizeof(memMB[0])); k++) {
            if (memMB[k] == 0) snprintf(buf, sizeof(buf), "all (3 GB max)");
            else if (memMB[k] >= 1024) snprintf(buf, sizeof(buf), "%5d GB", memMB[k] / 1024);
            else snprintf(buf, sizeof(buf), "%5d MB", memMB[k]);
            if (mu_button(ctx, buf)) { ui.linuxMemMax = memMB[k]; close_popup(pop); }
        }
        mu_end_popup(ctx);
    }
    mu_checkbox(ctx, "Boot Linux at reset (no 147Bug)", &ui.linuxBoot);
#ifdef TRACE_MODE
    mu_label(ctx, "(off: TRACE_MODE)");
#else
    mu_Color save;
    color_text_begin(ctx, ui.linuxBootNow, 255, 0, 0, &save);
    if (mu_button(ctx, "Boot now")) {
        ui.linuxBootNow = !ui.linuxBootNow;
        snprintf(ui.status, sizeof(ui.status), "%s", ui.linuxBootNow ?
                 "Linux boot armed: reset + Linux on exit (right click)" : "Linux boot cancelled");
    }
    ctx->style->colors[MU_COLOR_TEXT] = save;
#endif
    win_end(ctx, W_LINUX);
}

static void keyboard_window(mu_Context *ctx) {
    static const int rates[] = { 0, 25, 50, 100, 200, 400, 800 };
    char buf[96];
    if (!win_begin(ctx, W_KEYBOARD)) return;
    mu_layout_row(ctx, 2, (int[]) { 260, -1 }, 0);
    if (ui.pasteRate == 0) snprintf(buf, sizeof(buf), "Paste rate: unlimited");
    else snprintf(buf, sizeof(buf), "Paste rate: %d characters/s", ui.pasteRate);
    mu_label(ctx, buf);
    mu_push_id(ctx, "rate", 4);                     // two "change" buttons: distinct ids;
    int openRate = mu_button(ctx, "change");        // the popup is opened outside the pushed id
    mu_pop_id(ctx);                                 // (mu_open_popup hashes the id stack too)
    if (openRate) mu_open_popup(ctx, "PasteRateT");
    if (mu_begin_popup(ctx, "PasteRateT")) {
        mu_Container *pop = mu_get_current_container(ctx);
        mu_layout_row(ctx, 1, (int[]) { 120 }, 24);
        for (int k = 0; k < (int)(sizeof(rates) / sizeof(rates[0])); k++) {
            if (rates[k] == 0) snprintf(buf, sizeof(buf), "unlimited");
            else snprintf(buf, sizeof(buf), "%5d /s", rates[k]);
            if (mu_button(ctx, buf)) { ui.pasteRate = rates[k]; close_popup(pop); }
        }
        mu_end_popup(ctx);
    }
    snprintf(buf, sizeof(buf), "Guest keyboard layout: %s", Fb_KeymapName(ui.keymap));
    mu_label(ctx, buf);
    mu_push_id(ctx, "kmap", 4);
    int openMap = mu_button(ctx, "change");
    mu_pop_id(ctx);
    if (openMap) mu_open_popup(ctx, "KeymapT");
    if (mu_begin_popup(ctx, "KeymapT")) {
        static const char *help[FB_KEYMAP_COUNT] = {
            "host  (same as the host)", "us    (US, PC)", "us-mac (US, Mac)",
            "fr    (AZERTY, PC)", "fr-mac (AZERTY, Mac)"
        };
        mu_Container *pop = mu_get_current_container(ctx);
        mu_layout_row(ctx, 1, (int[]) { 170 }, 24);
        for (int k = 0; k < FB_KEYMAP_COUNT; k++) {
            mu_push_id(ctx, &k, sizeof(k));
            if (mu_button(ctx, help[k])) { ui.keymap = k; close_popup(pop); }
            mu_pop_id(ctx);
        }
        mu_end_popup(ctx);
    }
    mu_checkbox(ctx, "Symbolic typing (host characters)", &ui.keySymbolic);
    mu_label(ctx, (ui.keySymbolic && ui.keymap == 0) ? "(needs a guest layout)" : "");
    int done, total;
    if (Fb_PasteStatus(&done, &total)) {
        snprintf(buf, sizeof(buf), "Paste: %d / %d bytes (%d %%)", done, total,
                 total ? (int)((long long)done * 100 / total) : 100);
        mu_label(ctx, buf);
        if (mu_button(ctx, "Cancel")) {
            Fb_PasteCancel();
            snprintf(ui.status, sizeof(ui.status), "Paste cancelled");
        }
    } else {
        mu_label(ctx, "Paste: none (Ctrl+Shift+V in the framebuffer)");
        mu_label(ctx, "");
    }
    win_end(ctx, W_KEYBOARD);
}

static void session_window(mu_Context *ctx) {
    mu_Color save;
    if (!win_begin(ctx, W_SESSION)) return;
    mu_layout_row(ctx, 2, (int[]) { 50, -1 }, 0);
    mu_label(ctx, "Config");
    mu_label(ctx, System.configName);

    mu_layout_row(ctx, 4, (int[]) { 98, 98, 98, -1 }, 0);
    if (mu_button(ctx, "Save Config")) { ui_save_config(System.configName); }
    if (mu_button(ctx, "Save As")) { ui_apply(); OpenDialogSave(1); }
    if (mu_button(ctx, "Load Config")) { OpenDialogLoad(7); }
    if (mu_button(ctx, "Windows...")) { mu_open_popup(ctx, "WindowsT"); }
    if (mu_begin_popup(ctx, "WindowsT")) {
        mu_layout_row(ctx, 1, (int[]) { 110 }, 0);
        for (int w = 0; w < W_COUNT; w++)
            if (w != W_SESSION) {
                int was = ui_cnt[w]->open;
                mu_checkbox(ctx, ui_win[w].shortName, &ui_cnt[w]->open);
                if (!was && ui_cnt[w]->open)
                    mu_bring_to_front(ctx, ui_cnt[w]);  // opened: over the other windows
            }
        mu_end_popup(ctx);
    }

    mu_layout_row(ctx, 4, (int[]) { 98, 98, 98, -1 }, 0);
    color_text_begin(ctx, ui.reset, 255, 0, 0, &save);
    if (mu_button(ctx, "RESET")) { ui.reset = !ui.reset; }
    ctx->style->colors[MU_COLOR_TEXT] = save;
    color_text_begin(ctx, ui.abort, 255, 0, 0, &save);
    if (mu_button(ctx, "ABORT")) { ui.abort = !ui.abort; ui_abort(); }
    ctx->style->colors[MU_COLOR_TEXT] = save;
    mu_checkbox(ctx, "Lock layout", &ui.locked);
    if (mu_button(ctx, "Default layout")) { ui_layoutReset = true; }

    mu_layout_row(ctx, 1, (int[]) { -1 }, 0);
    mu_label(ctx, ui.status[0] ? ui.status : (ui.reset ? "RESET armed: done on exit (right click)" : ""));
    win_end(ctx, W_SESSION);
}

static void process_frame(mu_Context *ctx) {
    mu_begin(ctx);
    ui_layoutNow = ui_layoutReset;                  // the button (Session, drawn last) sets the request
    ui_layoutReset = false;                         // for the next frame: take it before drawing
    for (int w = 0; w < W_COUNT; w++)               // root level: same ids as mu_begin_window_ex
        ui_cnt[w] = mu_get_container(ctx, ui_win[w].title);
    board_window(ctx);
    firmware_window(ctx);
    scsi_window(ctx);
    serial_window(ctx);
    network_window(ctx);
    debugger_window(ctx);
    linux_window(ctx);
    keyboard_window(ctx);
    session_window(ctx);
    mu_end(ctx);
}

/*
 * END OF UI DEFINITION
 */

/*
 * START OF RENDERING
 */

#define ZOOM_ICON 2

static const char button_map[256] = {
    [ SDL_BUTTON_LEFT   & 0xff ] =  MU_MOUSE_LEFT,
    [ SDL_BUTTON_RIGHT  & 0xff ] =  MU_MOUSE_RIGHT,
    [ SDL_BUTTON_MIDDLE & 0xff ] =  MU_MOUSE_MIDDLE,
};

static const char key_map[256] = {
    [ SDLK_LSHIFT       & 0xff ] = MU_KEY_SHIFT,
    [ SDLK_RSHIFT       & 0xff ] = MU_KEY_SHIFT,
    [ SDLK_LCTRL        & 0xff ] = MU_KEY_CTRL,
    [ SDLK_RCTRL        & 0xff ] = MU_KEY_CTRL,
    [ SDLK_LALT         & 0xff ] = MU_KEY_ALT,
    [ SDLK_RALT         & 0xff ] = MU_KEY_ALT,
    [ SDLK_RETURN       & 0xff ] = MU_KEY_RETURN,
    [ SDLK_BACKSPACE    & 0xff ] = MU_KEY_BACKSPACE,
};

static int text_width(mu_Font font, const char *text, int len) {
    if (len == -1) { len = (int)strlen(text); }
    int res = 0;
    for (const char *p = text; *p && len--; p++) {
        if ((*p & 0xc0) == 0x80) { continue; }
        int chr = mu_min((unsigned char) *p, 127);
        res += atlas[ATLAS_FONT + chr].w >> ZOOM_ICON;
    }
    return res ;
}

static int text_height(mu_Font font) {
  return 12;
}

static mu_Context *ctx;
static SDL_Surface *ui_surface;
static SDL_Texture *ui_texture;

void ui_enter(bool turbo) {
    ui_fill(turbo);
    ui.reset = false;
    ui.status[0] = 0;
    if (ui_window)
        SDL_StartTextInput(ui_window);              // text boxes (pty links)
}

bool ui_leave(void) {
    if (ui.abort) {                                 // ABORT button released on leaving the UI
        ui.abort = false;
        System_Pause();
        Pcc_Abort(false);
        System_Resume();
    }
    ui_apply();
    if (ui_window)
        SDL_StopTextInput(ui_window);
    return true;
}

void ui_init(SDL_Window *window, SDL_Renderer *renderer) {
    ui_window = window;
    /* init microui */
    ctx = malloc(sizeof(mu_Context));
    mu_init(ctx);
    ctx->text_width = text_width;
    ctx->text_height = text_height;
    
    unsigned char pixels[ATLAS_WIDTH*ATLAS_HEIGHT*4];
        
    int c = 0;
    for(int i = 0; i < ATLAS_WIDTH * ATLAS_HEIGHT; i++) {
        pixels[c++] = 255;
        pixels[c++] = 255;
        pixels[c++] = 255;
        pixels[c++] = atlas_texture[i];
    }
    ui_surface = SDL_CreateSurfaceFrom(ATLAS_WIDTH, ATLAS_HEIGHT, SDL_PIXELFORMAT_ARGB8888, pixels, 4 * ATLAS_WIDTH);
    ui_texture = SDL_CreateTextureFromSurface(renderer, ui_surface);
    SDL_DestroySurface(ui_surface);
    ui_surface = NULL;
}

void ui_do(SDL_Renderer *renderer) {
    /* process frame */
    
    if (ui.reload) {                                // Load Config: reread System
        ui.reload = false;
        ui_fill(ui_loaded_turbo);
    }
    ui_take_path();                                 // file chosen in a ROM / symbols dialog
    process_frame(ctx);

    /* render */
    SDL_SetRenderDrawColor(renderer, bg[0], bg[1], bg[2], 0);
    SDL_RenderClear(renderer);

    mu_Command *cmd = NULL;
    while (mu_next_command(ctx, &cmd)) {
      switch (cmd->type) {
        case MU_COMMAND_TEXT: {
            SDL_FRect dest;
            dest.x = cmd->text.pos.x;
            dest.y = cmd->text.pos.y;
            
            SDL_SetTextureColorMod(ui_texture, cmd->text.color.r, cmd->text.color.g, cmd->text.color.b);
            for(const char *p = cmd->text.str; *p; p++) {
                if((*p & 0xc0) == 0x80) { continue; }
                int chr = *p < 127 ? *p : 127;
                mu_Rect src = atlas[ATLAS_FONT + chr];
                dest.w = src.w >> ZOOM_ICON;
                dest.h = src.h >> ZOOM_ICON;

                SDL_FRect srcSDL;
                srcSDL.h = src.h;
                srcSDL.w = src.w;
                srcSDL.x = src.x;
                srcSDL.y = src.y;
                
                SDL_RenderTexture(renderer, ui_texture, &srcSDL, &dest);
                dest.x += dest.w;
            }
        }; break;
        case MU_COMMAND_RECT: {
            SDL_FRect rect;
            rect.h = cmd->rect.rect.h;
            rect.w = cmd->rect.rect.w;
            rect.x = cmd->rect.rect.x;
            rect.y = cmd->rect.rect.y;
            SDL_SetRenderDrawColor(renderer, cmd->rect.color.r, cmd->rect.color.g, cmd->rect.color.b, cmd->rect.color.a);
            SDL_RenderFillRect(renderer, &rect);
            
        }; break;
        case MU_COMMAND_ICON: {
            mu_Rect r = atlas[cmd->icon.id];
            SDL_FRect src;
            src.x = r.x;
            src.y = r.y;
            src.w = r.w;
            src.h = r.h;
            SDL_FRect dest;
            dest.w = r.w >> ZOOM_ICON; // cmd->icon.rect.w;
            dest.h = r.h >> ZOOM_ICON; // cmd->icon.rect.h;
            dest.x = cmd->icon.rect.x + (cmd->icon.rect.w - (r.w >> ZOOM_ICON))/2;
            dest.y = cmd->icon.rect.y + (cmd->icon.rect.h - (r.h >> ZOOM_ICON))/2;
            SDL_SetTextureColorMod(ui_texture, cmd->icon.color.r, cmd->icon.color.g, cmd->icon.color.b);
            SDL_RenderTexture(renderer, ui_texture, &src, &dest);
            
        }; break;
        case MU_COMMAND_CLIP: {
            SDL_Rect clip = {
                cmd->clip.rect.x,
                cmd->clip.rect.y,
                cmd->clip.rect.w,
                cmd->clip.rect.h
            };
            if (cmd->clip.rect.w > 0) {
                SDL_SetRenderClipRect(renderer, &clip);
            } else {
                SDL_SetRenderClipRect(renderer, NULL);
            }
        }; break;
      }
    }
}

void ui_event(SDL_Event *event) {
    switch (event->type) {
        case SDL_EVENT_MOUSE_MOTION: mu_input_mousemove(ctx, event->motion.x, event->motion.y); break;
        case SDL_EVENT_MOUSE_WHEEL: mu_input_scroll(ctx, 0, event->wheel.y * -30); break;
        case SDL_EVENT_TEXT_INPUT: mu_input_text(ctx, event->text.text); break;

        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP: {
            int b = button_map[event->button.button & 0xff];
            if (b && event->type == SDL_EVENT_MOUSE_BUTTON_DOWN) { mu_input_mousedown(ctx, event->button.x, event->button.y, b); }
            if (b && event->type ==   SDL_EVENT_MOUSE_BUTTON_UP) { mu_input_mouseup(ctx, event->button.x, event->button.y, b);   }
            break;
        }
        case SDL_EVENT_KEY_DOWN:
        case SDL_EVENT_KEY_UP: {
            int c = key_map[event->key.key & 0xff];   // table indexed by key code (SDLK_*)
            if (c && event->type == SDL_EVENT_KEY_DOWN) { mu_input_keydown(ctx, c); }
            if (c && event->type == SDL_EVENT_KEY_UP) { mu_input_keyup(ctx, c); }
            break;
        }
    }
}
