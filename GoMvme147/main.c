//
//  main.c
//  Mvme147
//
//  Created by Olivier De Smet on 19/10/2026. & Claude
//

#define SDL_MAIN_USE_CALLBACKS 1  /* use the callbacks instead of main() */
#define SDL_RENDERER_VSYNC_ADAPTIVE (-1)

#include <fcntl.h>
#include <libgen.h>
#include <string.h>
#include <signal.h>

#include "system.h"
#include "snapshot.h"
#include "net.h"

static SDL_Window *window = NULL;                   // terminal window
static SDL_Renderer *renderer = NULL;               // terminal renderer
static SDL_Texture *textureGfx = NULL;              // terminal gfx texture
static SDL_Texture *textureGraph = NULL;            // terminal graph texture

static SDL_Texture *textureSerial1 = NULL;          // serial1 gfx texture
static SDL_Texture *textureSerial2 = NULL;          // serial2 gfx texture
static SDL_Texture *textureSerial3 = NULL;          // serial3 gfx texture
static SDL_Texture *textureSerial4 = NULL;          // serial4 gfx texture


static uint64_t lastTicks;
static uint64_t vblTicks;
static uint64_t titleTicks;
static bool     uiSavedTurbo = false;       // turbo on entering the UI, restored on exit

static int display = 0;                    // serial view shown (0 = channel A = console)
static int uiSavedDisplay = 0;              // serial view on entering the UI, restored on exit

#define WIDTH1320 1320
#define WIDTH800 800
#define HEIGHT 600

/* This function runs once at startup. */
SDL_AppResult SDL_AppInit(void **appstate, int argc, char *argv[]) {
    // s81: a write to a socket closed by the peer (libslirp: a host connection reset while
    // the guest still sends, e.g. HTTP during apt) raises SIGPIPE, whose default action
    // kills the process ("terminated due to signal 13"). Ignored, as QEMU does: the write
    // then fails with EPIPE and slirp closes its side.
#ifndef _WIN32
    signal(SIGPIPE, SIG_IGN);
#endif
    SDL_SetAppMetadata("Mvme147", "1.0", "org.o2s.goMvme147");
    SDL_SetHint(SDL_HINT_MAIN_CALLBACK_RATE, "60");     // SDL_AppIterate: 60 times per second (display only)

    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) {
        SDL_Log("Couldn't initialize SDL: %s", SDL_GetError());
        return SDL_APP_FAILURE;
    }

    if (!SDL_CreateWindowAndRenderer("Mvme147", 1*WIDTH800+4, 1*HEIGHT+4, SDL_WINDOW_RESIZABLE, &window, &renderer)) {
        SDL_Log("Couldn't create window/renderer: %s", SDL_GetError());
        return SDL_APP_FAILURE;
    }
    if (!SDL_SetRenderVSync(renderer, 1)) {
        SDL_Log("Couldn't set vsync : %s", SDL_GetError());
    }
    
    SDL_SetRenderLogicalPresentation(renderer, 1*WIDTH800+4, 1*HEIGHT+4, SDL_LOGICAL_PRESENTATION_LETTERBOX);

    textureGfx = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, 1320, 600); // WIDTH, HEIGHT);
    if (!textureGfx) {
        SDL_Log("Couldn't create texture Gfx: %s", SDL_GetError());
        return SDL_APP_FAILURE;
    }
    SDL_SetTextureScaleMode(textureGfx, SDL_SCALEMODE_LINEAR);


    textureGraph = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, WIDTH1320, HEIGHT);
    if (!textureGraph) {
        SDL_Log("Couldn't create texture Graph: %s", SDL_GetError());
        return SDL_APP_FAILURE;
    }
    SDL_SetTextureScaleMode(textureGraph, SDL_SCALEMODE_LINEAR);

    SDL_SetDefaultTextureScaleMode(renderer, SDL_SCALEMODE_LINEAR);

    SDL_SetDefaultTextureScaleMode(renderer, SDL_SCALEMODE_LINEAR);

    ui_init(window, renderer);
    
    initSystemConfig();
        
    Io_Init(&System.Io);

    if (!loadSystemConfig(System.configName)) {
        System.Io.ScsiLun[0] = 1;
        System.Io.ScsiLun[1] = 1;
        System.Io.ScsiLun[5] = 3;
        System.Io.ScsiLun[6] = 2;
        Scsi_Connect();
//        Scsi_LoadDevice(0, "/Users/olivier/Emuls/Vme/Images/NetBSD2GO.hpi");
//        Scsi_LoadDevice(1, "/Users/olivier/Emuls/Vme/Images/SD1.hpi");
//        Scsi_LoadDevice(5, "/Users/olivier/Emuls/Vme/Images/install/netbsdboot.tap");
//        Scsi_LoadDevice(6, "/Users/olivier/Emuls/Vme/Images/NetBSD-11.1-mvme68k.iso");
        System_TraceConfig();                       // TRACE_MODE only (also done by loadSystemConfig)
    }
    Bus_LoadRoms();                                     // ROM_BANK1 / ROM_BANK2 files
    Net_Init();                                         // NET_SLIRP_DHCP, NET_HOSTFWD_xxx lines read
    Io_Patch();

    // all four ports are VT100 / ANSI terminals (the guests use TERM=vt100 on every
    // line); ports B-D were ADM terminals (kind 2, from the CP/M emulator) : they did not
    // parse CSI sequences ("13CK" on backspace) and their cursor keys sent ADM codes
    Terminal_Init(&System.TermA, TERM_VT100, textureSerial1, renderer, 1, 0);   // serial 1, channel A (console)
    Terminal_Init(&System.TermB, TERM_VT100, textureSerial2, renderer, 1, 1);   // serial 1, channel B
    Terminal_Init(&System.TermC, TERM_VT100, textureSerial3, renderer, 2, 0);   // serial 2, channel A
    Terminal_Init(&System.TermD, TERM_VT100, textureSerial4, renderer, 2, 1);   // serial 2, channel B

    initSystem(System.size_ramIN, System.size_ramVMEL);  // as base
    Pcc_PowerUp(System.puTest);                         // PURESET: 147Bug confidence test
   
    lastTicks = SDL_GetTicks();
    vblTicks = lastTicks + 20;    // 50 Hz
    titleTicks = lastTicks;

    Io_Patch();
    System_Reset();

    const char *snap = getenv("MVME_SNAPSHOT");         // s94: start from a snapshot (debugger: snap load)
    if (snap && *snap) {
        char m[1400];
        if (!Snapshot_Load(snap, m, sizeof(m)))
            return SDL_APP_FAILURE;                     // message on stderr
    }

    if (System.symFile[0])
        Dbg_LoadSymbols(System.symFile);            // debugger: SYMBOLS line of the configuration
    System_StartEmu();            // Cpu30_RunFor() now runs in its own thread
    return SDL_APP_CONTINUE;  /* carry on with the program! */
}

float dxFloat = 0.0f;
float dyFloat = 0.0f;
BYTE flags = 0;
char title[80];

/* This function runs when a new event (mouse input, keypresses, etc) occurs. */
SDL_AppResult SDL_AppEvent(void *appstate, SDL_Event *event) {
    if (event->type == SDL_EVENT_QUIT) {
        return SDL_APP_SUCCESS;  /* end the program, reporting success to the OS. */
    }
    if (Dbg_Event(event))                           // event of the debugger window: handled there
        return SDL_APP_CONTINUE;
    if (Fb_Event(event))                            // event of the framebuffer window: to the guest
        return SDL_APP_CONTINUE;
    if (event->type == SDL_EVENT_WINDOW_CLOSE_REQUESTED)
        return SDL_APP_SUCCESS;                     // main window closed (the debugger window may be open)
    SDL_ConvertEventToRenderCoordinates(renderer, event);
    if (System.ui) {
        if (event->type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
            if (event->button.button == 3) {
                ui_leave();                         // settings applied (emulation paused)
                display = uiSavedDisplay;           // back to the serial view used before the UI
                lastTicks = vblTicks = SDL_GetTicks();
                System.ui = false;
                System.turbo = ui.turbo;            // turbo chosen in the UI (restored if it was active)
                titleTicks = 0;                     // title updated immediately
            }
        }
        if (System.ui)
            ui_event(event);
    } else {
        if (event->type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
            if (event->button.button == 3) {
                uiSavedTurbo = System.turbo;        // emulation keeps running, at normal speed
                uiSavedDisplay = display;
                System.turbo = false;
                System.ui = true;
                ui_enter(uiSavedTurbo);
                titleTicks = 0;                     // title updated immediately
            } else if ((event->button.button == 1) && true) {
                display++;
                if (display == 4) display = 0;
                titleTicks = 0;                     // title (with frequency) updated immediately
            }
        } else if ((event->type == SDL_EVENT_KEY_DOWN) && (event->key.key == SDLK_F10)) {
            if (!event->key.repeat)
                Dbg_Toggle();                       // F10: debugger window
        } else if ((event->type == SDL_EVENT_KEY_DOWN) && (event->key.key == SDLK_F11)) {
            if (!event->key.repeat)
                Fb_Toggle();                        // F11: framebuffer window
        } else if ((event->type == SDL_EVENT_KEY_DOWN) && (event->key.key == SDLK_F12)) {
            if (!event->key.repeat) {
#ifndef TRACE_MODE
                System.turbo = !System.turbo;       // F12: turbo / normal speed (ignored in TRACE_MODE)
#endif
                titleTicks = 0;                     // title updated immediately
            }
        } else if (event->type == SDL_EVENT_KEY_DOWN) {
            switch (display) {
                default:
                    Serial_Event(display, event);
                    break;
            }
        } else if (event->type == SDL_EVENT_KEY_UP) {
            if (!event->key.repeat) {
                switch (display) {
                    case 0:
//                        Keybord_Event(event, false);
                        break;
                    default:
                        break;
                }
            }
        }
    }
    return SDL_APP_CONTINUE;  /* carry on with the program! */
}

static char _buff[128];

/* This function runs once per frame, and is the heart of the program. */
// title: frequency, MIPS and load, once per second (measurement rate), real state:
// while in the UI the emulation runs at normal speed (the chosen turbo is restored on exit)
static void update_title(Uint64 ticks) {
    if (ticks - titleTicks < 1000)
        return;
    titleTicks = ticks;
    DWORD f = System.mhz_x10;                   // aligned words written by the emulation thread
    DWORD m = System.mips_x100;                 // MHz: non-STOP cycles per real second
    DWORD l = System.load_pct;                  // load: share of time outside STOP
    if (System.ui)
        snprintf(_buff, sizeof(_buff), "Mvme147 Configuration - %u.%u MHz - %u.%02u MIPS - charge %u %%%s",
                 f / 10, f % 10, m / 100, m % 100, l,
                 ui.turbo ? " (turbo on exit)" : "");
    else
        snprintf(_buff, sizeof(_buff), "Mvme147 Serial %d%s - %u.%u MHz - %u.%02u MIPS - charge %u %%%s",
                 display, (display == 0) ? " (console)" : "", f / 10, f % 10, m / 100, m % 100, l,
#ifdef TRACE_MODE
                 " (trace)");
#else
                 System.turbo ? " (turbo)" : "");
#endif
    SDL_SetWindowTitle(window, _buff);
}

SDL_AppResult SDL_AppIterate(void *appstate) {
    Uint64 ticks = SDL_GetTicks();

    int tr = System_TraceResult();                  // s84: MVME_TRACE_EXIT, run decided
    if (tr >= 0)
        return tr == 0 ? SDL_APP_SUCCESS : SDL_APP_FAILURE;

    static Uint64 dbgTicks = 0;
    if (ticks >= dbgTicks) {                        // debugger window: 25 Hz
        dbgTicks = ticks + 40;
        Dbg_Draw();
    }
    Fb_Draw();                                      // framebuffer window: about 30 Hz, when changed

    if (System.ui) {
        if ((ticks - lastTicks) > 40) {
            ui_do(renderer);
            SDL_RenderPresent(renderer);
            lastTicks = ticks;
        }
        update_title(ticks);
        return SDL_APP_CONTINUE;
    }

    // emulation runs in its own thread: only display here
    if (ticks >= vblTicks) {
        vblTicks = ticks + 20;                      // 50 Hz
        TERMINAL *term = NULL;
        switch (display) {
            case 0: term = &System.TermA; break;
            case 1: term = &System.TermB; break;
            case 2: term = &System.TermC; break;
            case 3: term = &System.TermD; break;
        }
        if (term && term->isSDL) {
            SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
            SDL_RenderClear(renderer);
            Terminal_Draw(term);                    // locks the terminal while drawing
            SDL_RenderPresent(renderer);
        }
    }

    update_title(ticks);
    return SDL_APP_CONTINUE;  /* carry on with the program! */
}

const SDL_DialogFileFilter filters[] = {
};

/* This function runs once at shutdown. */
void SDL_AppQuit(void *appstate, SDL_AppResult result) {
    System_StopEmu();                   // first: nobody writes to the terminals and disks any more
    Scsi_Close();                       // mapped disks written back (msync) and unmapped, tapes closed
    Terminal_Close(&System.TermA);
    Terminal_Close(&System.TermB);
    Terminal_Close(&System.TermC);
    Terminal_Close(&System.TermD);
/*    if (System.chipset.dc) {
        DiscCtr_Save(0, "");
        DiscCtr_Save(1, "");
        DiscCtr_Save(2, "");
        DiscCtr_Save(3, "");
    } */
    /* SDL will clean up the window/renderer for us. */
}

typedef struct {
    int lun;
    char basepath[1024];
} DIALOGDATA;

static DIALOGDATA DialogData;

// directory of a path (dirname may modify its argument: copy)
static void dir_of(const char *path, char *out, size_t n) {
    char tmp[1024];
    if (path == NULL || path[0] == 0) {
        snprintf(out, n, "%s/", System.homePath ? System.homePath : ".");
        return;
    }
    strncpy(tmp, path, sizeof(tmp) - 1);
    tmp[sizeof(tmp) - 1] = 0;
    snprintf(out, n, "%s/", dirname(tmp));
}

static bool dialog_file(const char* const* filelist) {
    if (!filelist) {
        SDL_Log("An error occured: %s", SDL_GetError());
        return false;
    } else if (!*filelist) {
        SDL_Log("The user did not select any file (dialog canceled).");
        return false;
    }
    SDL_Log("Selected file: %s", *filelist);
    return true;
}

static void SDLCALL callbackLoadDisk(void* userdata, const char* const* filelist, int filter) {
    DIALOGDATA *dialogData = (DIALOGDATA *)(userdata);
    if (dialog_file(filelist))
        ui_load_disk(dialogData->lun, *filelist);
}

static void SDLCALL callbackLoadConfig(void* userdata, const char* const* filelist, int filter) {
    if (dialog_file(filelist))
        ui_load_config(*filelist);
}

static void SDLCALL callbackSaveAsConfig(void* userdata, const char* const* filelist, int filter) {
    if (dialog_file(filelist))
        ui_save_config(*filelist);
}

static void SDLCALL callbackSavePath(void* userdata, const char* const* filelist, int filter);

// what : 1 config file, 2 console dump file
void OpenDialogSave(int what) {
    switch(what) {
        case 1: // for config
            dir_of(System.configName, DialogData.basepath, sizeof(DialogData.basepath));
            SDL_ShowSaveFileDialog(callbackSaveAsConfig, (void *)(&DialogData), window, NULL, 0, DialogData.basepath);
            break;
        case 2: { // console dump (file to create)
            char exp[1024];
            if (!expandPath(ui.dumpFile[0] ? ui.dumpFile : System.configName, exp))
                snprintf(exp, sizeof(exp), "%s", System.configName);
            DialogData.lun = 11;
            dir_of(exp, DialogData.basepath, sizeof(DialogData.basepath));
            SDL_ShowSaveFileDialog(callbackSavePath, (void *)(&DialogData), window, NULL, 0, DialogData.basepath);
            break;
        }
        default:
            break;
    }
}

static void SDLCALL callbackLoadPath(void* userdata, const char* const* filelist, int filter) {
    DIALOGDATA *dialogData = (DIALOGDATA *)(userdata);
    if (dialog_file(filelist))
        ui_set_path(dialogData->lun, *filelist);   // taken by ui_do (main thread)
}

static void SDLCALL callbackSavePath(void* userdata, const char* const* filelist, int filter) {
    DIALOGDATA *dialogData = (DIALOGDATA *)(userdata);
    if (dialog_file(filelist))
        ui_set_path(dialogData->lun, *filelist);   // taken by ui_do (main thread)
}

// what : 0..6 image of a scsi lun, 7 : config file, 8 / 9 : ROM bank 1 / 2, 10 : debugger symbols,
//        12 / 13 : Linux kernel / initrd (s82)
void OpenDialogLoad(int what) {
    if ((what >= 0) && (what < 7)) {
        DialogData.lun = what;
        const char *cur = System.scsiNextPath[what][0] ? System.scsiNextPath[what] : Scsi_PathPtr(what, true);
        dir_of(cur, DialogData.basepath, sizeof(DialogData.basepath));
        SDL_ShowOpenFileDialog(callbackLoadDisk, (void *)(&DialogData), window, NULL, 0, DialogData.basepath, false);
    } else if (what == 7) {
        dir_of(System.configName, DialogData.basepath, sizeof(DialogData.basepath));
        SDL_ShowOpenFileDialog(callbackLoadConfig, (void *)(&DialogData), window, NULL, 0, DialogData.basepath, false);
    } else if (((what >= 8) && (what <= 10)) || (what == 12) || (what == 13)) {
        const char *cur = (what == 10) ? ui.symFile : (what == 12) ? ui.linuxKernel :
                          (what == 13) ? ui.linuxInitrd : ui.romFile[what - 8];
        char exp[1024];
        if (!expandPath(cur, exp)) snprintf(exp, sizeof(exp), "%s", cur);
        DialogData.lun = what;
        dir_of(exp, DialogData.basepath, sizeof(DialogData.basepath));
        SDL_ShowOpenFileDialog(callbackLoadPath, (void *)(&DialogData), window, NULL, 0, DialogData.basepath, false);
    }
}
