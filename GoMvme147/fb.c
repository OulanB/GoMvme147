//
//  fb.c
//  Mvme147
//
//  Virtual framebuffer and keyboard / mouse, same registers as the Em68030 emulator
//  (FramebufferDevice / InputDevice), for the guest drivers em68030fb, em68030kbd and
//  em68030mouse of Em68030-Guest-NetBSD.
//
//  EMFB, FFFE8000 (64 bytes):
//    00-03 R  MAGIC      "EMFB" (454D4642)
//    04-05 R  WIDTH      06-07 R HEIGHT
//    08    R  BPP        (8 / 16 / 32)        0A-0B R STRIDE (bytes per row)
//    0C-0F R  VRAM_BASE  physical address     10-13 R VRAM_SIZE (bytes)
//    14    RW ENABLE     1 = display on
//    20    W  PAL_INDEX  21 W PAL_R  22 W PAL_G  23 W PAL_B (index incremented after B)
//
//  EMKM, FFFE9000 (32 bytes):
//    00-03 R  MAGIC      "EMKM" (454D4B4D)
//    04    R  EVENT_COUNT pending events (clamped to 255)
//    05    R  EVENT_TYPE  1 key, 2 mouse move, 3 mouse button, 4 wheel (0: FIFO empty)
//    06-07 R  EVENT_CODE  Linux KEY_* / BTN_* code
//    08-09 R  EVENT_VALUE key / button: 0 release, 1 press; move: signed dx;
//                         wheel: signed vertical steps (wscons dz: < 0 up, > 0 down)
//    0A-0B R  EVENT_VALUE2 move: signed dy; wheel: signed horizontal steps (dw: > 0 right)
//    0C    W  EVENT_ACK   any value: front event removed
//    10    RW IRQ_ENABLE  bit 0 (stored only: no interrupt, the drivers poll)
//    11    R  IRQ_STATUS  bit 0: event available
//    14-15 R  MOUSE_ABS_X 16-17 R MOUSE_ABS_Y
//    18    RW MOUSE_MODE  0 relative, 1 absolute (stored only)
//    1C-1D R  SCREEN_WIDTH 1E-1F R SCREEN_HEIGHT
//
//  Host cursor hidden while over the window (the guest draws its own).
//  Mouse: each move updates MOUSE_ABS_X/Y (polled by em68030mouse for X) and pushes a
//  move event with the delta (relative device, gpm). Keys: SDL scancodes (physical
//  position, US layout) -> Linux KEY_* codes; em68030kbd converts them to AT set 1.
//  Paste (Ctrl+Shift+V): each character becomes the key + Shift / right Alt that types it
//  in the host layout, so the guest must use the same layout (fr / mac on a French Mac).
//
//  Threads: the registers are read / written by the emulation thread, the events are
//  pushed by the main thread (SDL). FIFO single producer / single consumer.
//
//  Created by Olivier De Smet & Claude
//

#include <string.h>
#include <stdio.h>

#include "system.h"
#include "fb.h"

#define EMFB_MAGIC      0x454D4642u             // "EMFB"
#define EMKM_MAGIC      0x454D4B4Du             // "EMKM"

#define EV_KEY          1
#define EV_MOVE         2
#define EV_BTN          3
#define EV_WHEEL        4                       // s68: VALUE = dz, VALUE2 = dw (wscons signs)

// Wheel direction: by default the guest scrolls like the host (macOS "natural"
// scrolling included). Define it to send the physical direction of the wheel instead.
//#define FB_WHEEL_PHYSICAL

#define BTN_LEFT        0x110                   // Linux button codes
#define BTN_RIGHT       0x111
#define BTN_MIDDLE      0x112

#define FIFO_SIZE       4096                    // power of 2 (a paste: 2 to 6 events per character)
#define FIFO_KEEP       64                      // free entries kept for keys and buttons (moves dropped)

#define FB_DRAW_MS      33                      // about 30 Hz at most

typedef struct {
    BYTE  type;
    WORD  code;
    SWORD value;
    SWORD value2;
} FB_EVENT;

volatile int Fb_Dirty = 1;

// EMFB state (emulation thread; read by Fb_Draw)
static BYTE pal[256][3];                        // [index][R, G, B]
static BYTE palIndex;
static volatile BYTE enable = 1;

// EMKM state
static FB_EVENT fifo[FIFO_SIZE];
static SDL_AtomicInt fifoHead;                  // written by the main thread (producer)
static SDL_AtomicInt fifoTail;                  // written by the emulation thread (consumer)
static SDL_AtomicInt mouseAbs;                  // (x << 16) | y
static BYTE irqEnable;
static BYTE mouseMode = 1;

// window (main thread)
static SDL_Window   *win = NULL;
static SDL_Renderer *ren = NULL;
static SDL_Texture  *tex = NULL;
static int  texW, texH;                         // size of the texture (framebuffer size when created)
static bool shown = false;
static bool force = true;                       // redraw even without a VRAM change (expose, resize...)
static bool grab = false;                       // relative mouse mode (Ctrl+Alt+G)
static bool cursorHidden = false;               // host cursor hidden while over the window
static float accX, accY;                        // fractional parts of the relative moves
static float wheelX, wheelY;                    // fractional wheel steps (trackpads)
static bool pressed[256];                       // Linux key codes sent as pressed
static char title[192];

//
// configuration
//
void Fb_Layout(void) {
    System.fbEnabled = false;
    System.fbStride = 0;
    System.fbSize = 0;
    System.fbBase = System.ramMax;
    System.fbEnd = System.ramMax;
    if (System.fbWidth == 0)
        return;
    DWORD stride = (DWORD)System.fbWidth * System.fbDepth / 8;
    DWORD size = stride * System.fbHeight;
    DWORD base = (System.ramMax + 0x000FFFFFu) & ~0x000FFFFFu;      // 1 MB boundary
    if ((base < System.ramMax) || (base + size < base) || (base + size > ROM_BANK1_BASE)) {
        fprintf(stderr, "Framebuffer %ux%ux%u: no room after the RAM (%08X), disabled\n",
                System.fbWidth, System.fbHeight, System.fbDepth, System.ramMax);
        return;
    }
    System.fbEnabled = true;
    System.fbStride = stride;
    System.fbSize = size;
    System.fbBase = base;
    System.fbEnd = base + size;
    fprintf(stderr, "Framebuffer %ux%ux%u at %08X-%08X\n",
            System.fbWidth, System.fbHeight, System.fbDepth, System.fbBase, System.fbEnd - 1);
}

bool Fb_ParseConfig(const char *param) {
    unsigned w = 0, h = 0, d = 0;
    if (strcmp(param, "none") == 0) {
        System.fbWidth = System.fbHeight = 0;
        System.fbDepth = 0;
        return true;
    }
    if ((sscanf(param, "%ux%ux%u", &w, &h, &d) != 3) || (w < 64) || (w > 4096) || (w % 8) ||
        (h < 64) || (h > 4096) || ((d != 8) && (d != 16) && (d != 32))) {
        fprintf(stderr, "FRAMEBUFFER %s : none or WxHxD expected (W multiple of 8, D = 8, 16 or 32)\n", param);
        System.fbWidth = System.fbHeight = 0;
        System.fbDepth = 0;
        return false;
    }
    System.fbWidth = (WORD)w;
    System.fbHeight = (WORD)h;
    System.fbDepth = (BYTE)d;
    return true;
}

void Fb_FormatConfig(char *buf, size_t n, int w, int h, int d) {
    if (w == 0) snprintf(buf, n, "none");
    else snprintf(buf, n, "%dx%dx%d", w, h, d);
}

void Fb_Reset(void) {
    for (int i = 0; i < 256; i++)               // grey ramp, as Em68030
        pal[i][0] = pal[i][1] = pal[i][2] = (BYTE)i;
    palIndex = 0;
    enable = 1;
    irqEnable = 0;
    mouseMode = 1;
    SDL_SetAtomicInt(&fifoTail, SDL_GetAtomicInt(&fifoHead));      // FIFO emptied
    Fb_Dirty = 1;
}

//
// registers (emulation thread)
//
static int fifo_count(void) {
    return (SDL_GetAtomicInt(&fifoHead) - SDL_GetAtomicInt(&fifoTail)) & (2 * FIFO_SIZE - 1);
}

static BYTE emfb_read(DWORD o) {
    DWORD v;
    switch (o & ~3u) {
        case 0x00: v = EMFB_MAGIC; break;
        case 0x04: v = ((DWORD)System.fbWidth << 16) | System.fbHeight; break;
        case 0x08: v = ((DWORD)System.fbDepth << 24) | (System.fbStride & 0xFFFF); break;
        case 0x0C: v = System.fbBase; break;
        case 0x10: v = System.fbSize; break;
        case 0x14: v = (DWORD)enable << 24; break;
        default:   v = 0; break;
    }
    return (BYTE)(v >> (8 * (3 - (o & 3))));
}

static void emfb_write(DWORD o, BYTE v) {
    switch (o) {
        case 0x14: enable = v & 1; Fb_Dirty = 1; break;
        case 0x20: palIndex = v; break;
        case 0x21: pal[palIndex][0] = v; Fb_Dirty = 1; break;
        case 0x22: pal[palIndex][1] = v; Fb_Dirty = 1; break;
        case 0x23: pal[palIndex][2] = v; palIndex++; Fb_Dirty = 1; break;
        default: break;
    }
}

static BYTE emkm_read(DWORD o) {
    int n = fifo_count();
    const FB_EVENT *e = n ? &fifo[SDL_GetAtomicInt(&fifoTail) & (FIFO_SIZE - 1)] : NULL;
    DWORD abs = (DWORD)SDL_GetAtomicInt(&mouseAbs);
    switch (o) {
        case 0x00: case 0x01: case 0x02: case 0x03:
            return (BYTE)(EMKM_MAGIC >> (8 * (3 - o)));
        case 0x04: return (BYTE)((n > 255) ? 255 : n);
        case 0x05: return e ? e->type : 0;
        case 0x06: return e ? (BYTE)(e->code >> 8) : 0;
        case 0x07: return e ? (BYTE)e->code : 0;
        case 0x08: return e ? (BYTE)((WORD)e->value >> 8) : 0;
        case 0x09: return e ? (BYTE)e->value : 0;
        case 0x0A: return e ? (BYTE)((WORD)e->value2 >> 8) : 0;
        case 0x0B: return e ? (BYTE)e->value2 : 0;
        case 0x10: return irqEnable;
        case 0x11: return n ? 1 : 0;
        case 0x14: return (BYTE)(abs >> 24);
        case 0x15: return (BYTE)(abs >> 16);
        case 0x16: return (BYTE)(abs >> 8);
        case 0x17: return (BYTE)abs;
        case 0x18: return mouseMode;
        case 0x1C: return (BYTE)(System.fbWidth >> 8);
        case 0x1D: return (BYTE)System.fbWidth;
        case 0x1E: return (BYTE)(System.fbHeight >> 8);
        case 0x1F: return (BYTE)System.fbHeight;
        default:   return 0;
    }
}

static void emkm_write(DWORD o, BYTE v) {
    switch (o) {
        case 0x0C:                              // EVENT_ACK
            if (fifo_count())
                SDL_SetAtomicInt(&fifoTail, (SDL_GetAtomicInt(&fifoTail) + 1) & (2 * FIFO_SIZE - 1));
            break;
        case 0x10: irqEnable = v & 1; break;
        case 0x18: mouseMode = v & 1; break;
        default: break;
    }
}

static BYTE io_read(DWORD a) {
    if ((a >= FB_EMFB_BASE) && (a < FB_EMFB_BASE + 64)) return emfb_read(a - FB_EMFB_BASE);
    if ((a >= FB_EMKM_BASE) && (a < FB_EMKM_BASE + 32)) return emkm_read(a - FB_EMKM_BASE);
    return 0;
}

static void io_write(DWORD a, BYTE v) {
    if ((a >= FB_EMFB_BASE) && (a < FB_EMFB_BASE + 64)) emfb_write(a - FB_EMFB_BASE, v);
    else if ((a >= FB_EMKM_BASE) && (a < FB_EMKM_BASE + 32)) emkm_write(a - FB_EMKM_BASE, v);
}

void Fb_IoRead(BYTE *dataPtr, DWORD addr, BYTE s) {
    for (int i = 0; i < s; i++)                 // dataPtr[0] = byte at addr + s - 1
        dataPtr[i] = io_read(addr + s - 1 - i);
}

void Fb_IoWrite(BYTE *dataPtr, DWORD addr, BYTE s) {
    for (int k = 0; k < s; k++)                 // increasing addresses (palette: index, R, G, B)
        io_write(addr + k, dataPtr[s - 1 - k]);
}

//
// events (main thread)
//
static bool fifo_push(BYTE type, WORD code, SWORD value, SWORD value2) {
    int room = FIFO_SIZE - fifo_count();
    if ((room <= 0) || (((type == EV_MOVE) || (type == EV_WHEEL)) && (room <= FIFO_KEEP)))
        return false;
    int h = SDL_GetAtomicInt(&fifoHead);
    FB_EVENT *e = &fifo[h & (FIFO_SIZE - 1)];
    e->type = type;
    e->code = code;
    e->value = value;
    e->value2 = value2;
    SDL_SetAtomicInt(&fifoHead, (h + 1) & (2 * FIFO_SIZE - 1));     // published after the entry
    return true;
}

static void key_send(WORD code, bool down) {
    if ((code == 0) || (code > 255)) return;
    if (down == pressed[code]) return;          // press without release (and the reverse) filtered
    if (fifo_push(EV_KEY, code, down ? 1 : 0, 0))
        pressed[code] = down;
}

static void keys_release_all(void) {
    for (int c = 1; c < 256; c++)
        if (pressed[c])
            key_send((WORD)c, false);
}

// SDL scancode (USB HID usage, physical position) -> Linux KEY_* (0: not sent)
static WORD sdl_to_linux(SDL_Scancode sc) {
    static const BYTE letters[26] = {           // A .. Z
        30, 48, 46, 32, 18, 33, 34, 35, 23, 36, 37, 38, 50,
        49, 24, 25, 16, 19, 31, 20, 22, 47, 17, 45, 21, 44
    };
    static const BYTE k40[] = {                 // HID 40 (Return) .. 101 (Application)
        28,  1, 14, 15, 57, 12, 13, 26, 27, 43,         // Return Esc Back Tab Space - = [ ] '\'
        43, 39, 40, 41, 51, 52, 53, 58,                 // NonUS# ; ' ` , . / CapsLock
        59, 60, 61, 62, 63, 64, 65, 66, 67, 68, 87, 88, // F1 .. F12
        99, 70, 119, 110, 102, 104, 111, 107, 109,      // PrtSc ScrLk Pause Ins Home PgUp Del End PgDn
        106, 105, 108, 103,                             // Right Left Down Up
        69, 98, 55, 74, 78, 96,                         // NumLock KP/ KP* KP- KP+ KPEnter
        79, 80, 81, 75, 76, 77, 71, 72, 73, 82, 83,     // KP1 .. KP9 KP0 KP.
        86, 127                                         // NonUS\ (102ND) Application (COMPOSE)
    };
    static const BYTE k224[8] = { 29, 42, 56, 125, 97, 54, 100, 126 };     // LCtrl LShift LAlt LGui RCtrl RShift RAlt RGui
    int u = (int)sc;
    if ((u >= 4) && (u <= 29)) return letters[u - 4];
    if ((u >= 30) && (u <= 38)) return (WORD)(u - 28);         // 1 .. 9 -> 2 .. 10
    if (u == 39) return 11;                                     // 0
    if ((u >= 40) && (u < 40 + (int)sizeof(k40))) return k40[u - 40];
    if ((u >= 224) && (u <= 231)) return k224[u - 224];
    return 0;
}

// ASCII -> Linux KEY_* with shift (US layout), fallback of the paste; 0: not sent
static WORD ascii_to_linux(char c, bool *shift) {
    static const char *nshift = "-=[]\\;'`,./";
    static const BYTE  kshift[] = { 12, 13, 26, 27, 43, 39, 40, 41, 51, 52, 53 };
    static const char *wshift = "_+{}|:\"~<>?";
    static const char *digs = "!@#$%^&*()";
    const char *p;
    *shift = false;
    if ((c >= 'a') && (c <= 'z')) return sdl_to_linux((SDL_Scancode)(4 + c - 'a'));
    if ((c >= 'A') && (c <= 'Z')) { *shift = true; return sdl_to_linux((SDL_Scancode)(4 + c - 'A')); }
    if ((c >= '1') && (c <= '9')) return (WORD)(c - '1' + 2);
    if (c == '0') return 11;
    if (c == ' ') return 57;
    if (c == '\n') return 28;
    if (c == '\t') return 15;
    if (c == 0) return 0;
    if ((p = strchr(nshift, c)) != NULL) return kshift[p - nshift];
    if ((p = strchr(wshift, c)) != NULL) { *shift = true; return kshift[p - wshift]; }
    if ((p = strchr(digs, c)) != NULL) { *shift = true; return (WORD)(p - digs + 2); }
    return 0;
}

// next code point of a UTF-8 string (invalid byte: returned as is)
static Uint32 utf8_next(const char **ps) {
    const unsigned char *p = (const unsigned char *)*ps;
    Uint32 c = *p++;
    int n = (c >= 0xF0) ? 3 : (c >= 0xE0) ? 2 : (c >= 0xC0) ? 1 : 0;
    if (n) {
        c &= 0x3F >> n;
        for (int i = 0; i < n && (*p & 0xC0) == 0x80; i++)
            c = (c << 6) | (*p++ & 0x3F);
    }
    *ps = (const char *)p;
    return c;
}

// character of the clipboard -> physical key + modifiers, through the keyboard layout of the
// host (SDL_GetScancodeFromKey): the guest is expected to use the same layout as the host
// (e.g. fr / mac on a French Mac); US table when the host layout has no key for it.
// Characters that need a dead key on the host (e.g. a circumflex) are skipped.
static WORD char_to_linux(Uint32 cp, bool *shift, bool *altgr) {
    *shift = *altgr = false;
    if (cp == '\n') return 28;                  // Return
    if (cp == '\t') return 15;                  // Tab
    if (cp < 0x20 || cp == 0x7F) return 0;      // CR of CRLF and other controls skipped
    SDL_Keymod mod = 0;
    SDL_Scancode sc = SDL_GetScancodeFromKey((SDL_Keycode)cp, &mod);
    if ((sc == SDL_SCANCODE_UNKNOWN) && (cp >= 'A') && (cp <= 'Z')) {
        mod = 0;                                // upper case: the key of the lower case + Shift
        sc = SDL_GetScancodeFromKey((SDL_Keycode)(cp + 0x20), &mod);
        mod |= SDL_KMOD_SHIFT;
    }
    if (sc != SDL_SCANCODE_UNKNOWN) {
        WORD k = sdl_to_linux(sc);
        if (k) {
            *shift = (mod & SDL_KMOD_SHIFT) != 0;
            *altgr = (mod & SDL_KMOD_ALT) != 0; // Option (Mac) / AltGr: right Alt in the guest
            return k;
        }
    }
    if (cp < 0x80) return ascii_to_linux((char)cp, shift);
    return 0;
}

// Paste (Ctrl+Shift+V), s79: fed progressively. Each main loop pass (Fb_Draw) pushes as
// many characters as the event FIFO takes (2 to 6 events each, FIFO_KEEP kept free), the
// guest drains it at its polling rate (em68030input: up to 255 events per 10 ms). Before
// s79 the whole text was pushed at once and cut at about 1600 characters (FIFO full).
// Ctrl+Shift+V again during a paste cancels it.
// s83: at most System.pasteRate characters per second of GUEST time (PASTE_RATE, 0 = unlimited),
// measured in CPU cycles (System.cycles / System_FreqEff()), so that the guest sees the same
// rate whatever the host speed, turbo or not. Under X11
// the X server queues the key events for a slow client (xterm: about 400 characters/s) with
// no limit: an unlimited 60000 characters paste filled the memory and the swap (X killed).
static void set_title(void);                     // s83: shows the paste progress
static int         pastePct = -1;               // percentage in the title (-1: none)
static char       *pasteText = NULL;            // SDL clipboard copy, freed at the end
static const char *pastePos;                    // next character
static int         pasteN, pasteSkipped, pasteLen;
static double      pasteCredit;                 // characters allowed now (token bucket)
static uint64_t    pasteCyc;                    // System.cycles at the last credit update

static void paste_end(bool cancelled) {
    if (pasteText == NULL) return;
    if (cancelled)
        fprintf(stderr, "Framebuffer: paste cancelled after %d characters\n", pasteN);
    if (pasteSkipped)
        fprintf(stderr, "Framebuffer: paste, %d character(s) without a key in the host layout skipped\n", pasteSkipped);
    SDL_free(pasteText);
    pasteText = NULL;
    pastePct = -1;
    set_title();                                // progress removed from the title
}

// main thread: push the next characters while the FIFO has room
static void paste_pump(void) {
    if (pasteText == NULL) return;
    DWORD rate = System.pasteRate;
    if (rate) {
        uint64_t now = System.cycles;           // emulation thread counter (aligned 64-bit read)
        if (now > pasteCyc)
            pasteCredit += (double)(now - pasteCyc) * rate / (double)System_FreqEff();
        pasteCyc = now;
        double burst = rate / 10.0 + 1.0;       // at most 100 ms of guest time at once
        if (pasteCredit > burst) pasteCredit = burst;
    }
    int pct = pasteLen ? (int)((long long)(pastePos - pasteText) * 100 / pasteLen) : 100;
    if (pct != pastePct) {                      // title updated only when the percentage changes
        pastePct = pct;
        set_title();
    }
    while (*pastePos) {
        if (FIFO_SIZE - fifo_count() < 6 + FIFO_KEEP)
            return;                             // full: next pass
        if (rate && pasteCredit < 1.0)
            return;                             // rate reached: next pass
        Uint32 cp = utf8_next(&pastePos);
        bool shift, altgr;
        WORD k = char_to_linux(cp, &shift, &altgr);
        if (k == 0) {
            if (cp >= 0x20) pasteSkipped++;
            continue;
        }
        if (altgr) key_send(100, true);         // right Alt
        if (shift) key_send(42, true);          // left Shift
        key_send(k, true);
        key_send(k, false);
        if (shift) key_send(42, false);
        if (altgr) key_send(100, false);
        pasteN++;
        pasteCredit -= 1.0;
    }
    paste_end(false);
}

static void paste_clipboard(void) {
    if (pasteText != NULL) {                    // second Ctrl+Shift+V: cancel
        paste_end(true);
        return;
    }
    char *text = SDL_GetClipboardText();
    if (text == NULL) return;
    keys_release_all();                         // Ctrl and Shift of Ctrl+Shift+V released in the guest
    pasteText = text;
    pastePos = text;
    pasteN = pasteSkipped = 0;
    pasteLen = (int)strlen(text);
    pasteCredit = 1.0;
    pasteCyc = System.cycles;
    paste_pump();
}

bool Fb_PasteStatus(int *done, int *total) {
    if (pasteText == NULL) return false;
    *done = (int)(pastePos - pasteText);
    *total = pasteLen;
    return true;
}

void Fb_PasteCancel(void) {
    paste_end(true);
}

// host cursor hidden while it is over the framebuffer window (the guest draws its own)
static void host_cursor(bool show) {
    if (show == !cursorHidden) return;
    if (show) SDL_ShowCursor();
    else SDL_HideCursor();
    cursorHidden = !show;
}

static void set_title(void) {
    char paste[80] = "";
    if (pasteText != NULL && pastePct >= 0) {
        if (System.pasteRate)
            snprintf(paste, sizeof(paste), " - paste %d %% at %u/s (Ctrl+Shift+V cancels)",
                     pastePct, (unsigned)System.pasteRate);
        else
            snprintf(paste, sizeof(paste), " - paste %d %% (Ctrl+Shift+V cancels)", pastePct);
    }
    snprintf(title, sizeof(title), "Mvme147 Framebuffer %ux%ux%u%s%s", System.fbWidth, System.fbHeight,
             System.fbDepth, grab ? " - mouse grabbed (Ctrl+Alt+G to release)" : "", paste);
    if (win) SDL_SetWindowTitle(win, title);
}

static void set_grab(bool on) {
    grab = on;
    accX = accY = 0.0f;
    SDL_SetWindowRelativeMouseMode(win, on);
    set_title();
}

// new absolute position (framebuffer pixels): registers + relative move event
static void mouse_to(int x, int y) {
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x >= System.fbWidth) x = System.fbWidth - 1;
    if (y >= System.fbHeight) y = System.fbHeight - 1;
    DWORD old = (DWORD)SDL_GetAtomicInt(&mouseAbs);
    int dx = x - (int)(old >> 16);
    int dy = y - (int)(old & 0xFFFF);
    if ((dx == 0) && (dy == 0)) return;
    SDL_SetAtomicInt(&mouseAbs, (int)(((DWORD)x << 16) | (DWORD)y));
    fifo_push(EV_MOVE, 0, (SWORD)dx, (SWORD)dy);
}

static void mouse_window(float wx, float wy) {
    float fx, fy;
    if (SDL_RenderCoordinatesFromWindow(ren, wx, wy, &fx, &fy))
        mouse_to((int)fx, (int)fy);
}

static void mouse_relative(float rx, float ry) {
    accX += rx;
    accY += ry;
    int dx = (int)accX, dy = (int)accY;
    accX -= (float)dx;
    accY -= (float)dy;
    DWORD old = (DWORD)SDL_GetAtomicInt(&mouseAbs);
    mouse_to((int)(old >> 16) + dx, (int)(old & 0xFFFF) + dy);
}

// wheel: SDL y > 0 = away from the user (up), x > 0 = right; trackpads give fractions,
// accumulated until a whole step. wscons (xf86-input-mouse ZAxisMapping "4 5 6 7"):
// dz < 0 = up (button 4), dz > 0 = down (5), dw < 0 = left (6), dw > 0 = right (7)
static void mouse_wheel(const SDL_MouseWheelEvent *w) {
    float x = w->x, y = w->y;
#ifdef FB_WHEEL_PHYSICAL
    if (w->direction == SDL_MOUSEWHEEL_FLIPPED) { x = -x; y = -y; }
#endif
    if (!grab) mouse_window(w->mouse_x, w->mouse_y);
    wheelX += x;
    wheelY += y;
    int sx = (int)wheelX, sy = (int)wheelY;
    wheelX -= (float)sx;
    wheelY -= (float)sy;
    if (sx > 127) sx = 127; else if (sx < -127) sx = -127;
    if (sy > 127) sy = 127; else if (sy < -127) sy = -127;
    if (sx || sy)
        fifo_push(EV_WHEEL, 0, (SWORD)-sy, (SWORD)sx);
}

bool Fb_Event(void *ev) {
    SDL_Event *e = (SDL_Event *)ev;
    if ((win == NULL) || (SDL_GetWindowFromEvent(e) != win))
        return false;
    switch (e->type) {
        case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
            if (shown) Fb_Toggle();
            break;
        case SDL_EVENT_WINDOW_EXPOSED:
        case SDL_EVENT_WINDOW_RESIZED:
        case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
        case SDL_EVENT_WINDOW_SHOWN:
            force = true;
            break;
        case SDL_EVENT_WINDOW_FOCUS_LOST:
            keys_release_all();                 // no key left pressed in the guest
            if (grab) set_grab(false);
            break;
        case SDL_EVENT_WINDOW_MOUSE_ENTER:
            host_cursor(false);
            break;
        case SDL_EVENT_WINDOW_MOUSE_LEAVE:
            host_cursor(true);
            break;
        case SDL_EVENT_KEY_DOWN: {
            SDL_Keymod m = e->key.mod;
            if ((e->key.key == SDLK_F10) || (e->key.key == SDLK_F11) || (e->key.key == SDLK_F12)) {
                if (e->key.repeat) break;
                if (e->key.key == SDLK_F10) Dbg_Toggle();
                else if (e->key.key == SDLK_F11) Fb_Toggle();
#ifndef TRACE_MODE
                else if (!System.ui) System.turbo = !System.turbo;
#endif
                break;
            }
            if ((m & SDL_KMOD_CTRL) && (m & SDL_KMOD_ALT) && (e->key.scancode == SDL_SCANCODE_G)) {
                if (!e->key.repeat) set_grab(!grab);
                break;
            }
            if ((m & SDL_KMOD_CTRL) && (m & SDL_KMOD_SHIFT) && (e->key.scancode == SDL_SCANCODE_V)) {
                if (!e->key.repeat) paste_clipboard();
                break;
            }
            if (!e->key.repeat)                 // the guest repeats the keys itself
                key_send(sdl_to_linux(e->key.scancode), true);
            break;
        }
        case SDL_EVENT_KEY_UP:
            key_send(sdl_to_linux(e->key.scancode), false);     // only if sent as pressed
            break;
        case SDL_EVENT_MOUSE_MOTION:
            if (grab) mouse_relative(e->motion.xrel, e->motion.yrel);
            else mouse_window(e->motion.x, e->motion.y);
            break;
        case SDL_EVENT_MOUSE_WHEEL:
            mouse_wheel(&e->wheel);
            break;
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP: {
            WORD b = (e->button.button == SDL_BUTTON_LEFT) ? BTN_LEFT :
                     (e->button.button == SDL_BUTTON_RIGHT) ? BTN_RIGHT :
                     (e->button.button == SDL_BUTTON_MIDDLE) ? BTN_MIDDLE : 0;
            if (!grab) mouse_window(e->button.x, e->button.y);
            if (b) fifo_push(EV_BTN, b, e->button.down ? 1 : 0, 0);
            break;
        }
        default:
            break;
    }
    return true;
}

//
// window and drawing (main thread)
//
static bool make_texture(void) {
    if (tex) SDL_DestroyTexture(tex);
    tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING,
                            System.fbWidth, System.fbHeight);
    if (tex == NULL) {
        fprintf(stderr, "Framebuffer: texture: %s\n", SDL_GetError());
        return false;
    }
    SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_LINEAR);
    SDL_SetRenderLogicalPresentation(ren, System.fbWidth, System.fbHeight, SDL_LOGICAL_PRESENTATION_LETTERBOX);
    texW = System.fbWidth;
    texH = System.fbHeight;
    force = true;
    set_title();
    return true;
}

void Fb_Toggle(void) {
    if (!System.fbEnabled) {
        fprintf(stderr, "Framebuffer: disabled (FRAMEBUFFER none)\n");
        return;
    }
    if (win == NULL) {
        if (!SDL_CreateWindowAndRenderer("Mvme147 Framebuffer", System.fbWidth, System.fbHeight,
                                         SDL_WINDOW_RESIZABLE, &win, &ren)) {
            fprintf(stderr, "Framebuffer: window: %s\n", SDL_GetError());
            win = NULL;
            return;
        }
        if (!make_texture()) {
            SDL_DestroyRenderer(ren);
            SDL_DestroyWindow(win);
            win = NULL;
            ren = NULL;
            return;
        }
        shown = true;
        return;
    }
    if (shown) {
        keys_release_all();
        if (grab) set_grab(false);
        host_cursor(true);                      // no LEAVE event when the window disappears
        SDL_HideWindow(win);
        shown = false;
    } else {
        SDL_ShowWindow(win);
        SDL_RaiseWindow(win);
        shown = true;
        force = true;
    }
}

// VRAM (68k byte order) -> ARGB8888
static void convert(BYTE *dst, int pitch) {
    const BYTE *src = System.ram + System.fbBase;
    const int w = System.fbWidth, h = System.fbHeight;
    if (!enable) {
        for (int y = 0; y < h; y++)
            memset(dst + (size_t)y * pitch, 0, (size_t)w * 4);
        return;
    }
    if (System.fbDepth == 8) {
        uint32_t lut[256];
        for (int i = 0; i < 256; i++)
            lut[i] = 0xFF000000u | ((uint32_t)pal[i][0] << 16) | ((uint32_t)pal[i][1] << 8) | pal[i][2];
        for (int y = 0; y < h; y++) {
            const BYTE *s = src + (size_t)y * System.fbStride;
            uint32_t *d = (uint32_t *)(dst + (size_t)y * pitch);
            for (int x = 0; x < w; x++)
                d[x] = lut[s[x]];
        }
    } else if (System.fbDepth == 16) {          // RGB565, big-endian
        for (int y = 0; y < h; y++) {
            const BYTE *s = src + (size_t)y * System.fbStride;
            uint32_t *d = (uint32_t *)(dst + (size_t)y * pitch);
            for (int x = 0; x < w; x++, s += 2) {
                uint32_t v = ((uint32_t)s[0] << 8) | s[1];
                uint32_t r = (v >> 11) & 0x1F, g = (v >> 5) & 0x3F, b = v & 0x1F;
                d[x] = 0xFF000000u | (((r << 3) | (r >> 2)) << 16) | (((g << 2) | (g >> 4)) << 8) | ((b << 3) | (b >> 2));
            }
        }
    } else {                                    // 32: xRGB, big-endian
        for (int y = 0; y < h; y++) {
            const BYTE *s = src + (size_t)y * System.fbStride;
            uint32_t *d = (uint32_t *)(dst + (size_t)y * pitch);
            for (int x = 0; x < w; x++, s += 4)
                d[x] = 0xFF000000u | ((uint32_t)s[1] << 16) | ((uint32_t)s[2] << 8) | s[3];
        }
    }
}

void Fb_Draw(void) {
    static Uint64 next = 0;
    if (!System.fbEnabled || win == NULL)
        paste_end(pasteText != NULL);           // no window any more: drop the rest
    else
        paste_pump();                           // s79: paste in progress
    if (win == NULL)
        return;
    if (!System.fbEnabled) {                    // disabled by a restart (UI, Load Config)
        if (shown) Fb_Toggle();
        return;
    }
    if ((texW != System.fbWidth) || (texH != System.fbHeight)) {    // new size (restart)
        if (!make_texture()) return;
        SDL_SetWindowSize(win, System.fbWidth, System.fbHeight);
    }
    if (!shown)
        return;
    Uint64 t = SDL_GetTicks();
    if (t < next)
        return;
    next = t + FB_DRAW_MS;
    // the texture is converted only when the VRAM or the palette changed, but it is presented
    // at every pass: a window left without presentation for a few seconds is dimmed (macOS)
    if (Fb_Dirty || force) {
        Fb_Dirty = 0;                           // before the copy: a later write is seen next time
        force = false;
        void *pixels;
        int pitch;
        if (System.ram && SDL_LockTexture(tex, NULL, &pixels, &pitch)) {
            convert((BYTE *)pixels, pitch);
            SDL_UnlockTexture(tex);
        }
    }
    SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
    SDL_RenderClear(ren);
    SDL_RenderTexture(ren, tex, NULL, NULL);
    SDL_RenderPresent(ren);
}
