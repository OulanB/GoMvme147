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
//  Paste (Ctrl+Shift+V): each character becomes the key + Shift / right Alt that types it.
//  s85 (A9): with KEYMAP host, through the host layout (the guest must use the same layout);
//  with KEYMAP us, us-mac, fr or fr-mac, through a table of the guest layout, whatever the
//  host layout, accented letters through the dead keys ^ and ¨ (fr). KEY_INPUT symbolic: the
//  characters typed on the host (SDL text input, host dead keys included) are typed again
//  through the guest table; Ctrl / Cmd and the keys without text stay physical.
//
//  Threads: the registers are read / written by the emulation thread, the events are
//  pushed by the main thread (SDL). FIFO single producer / single consumer.
//
//  Created by Olivier De Smet & Claude
//

#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#include "system.h"
#include "snapshot.h"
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

#define FIFO_SIZE       4096                    // power of 2 (a paste: 2 to 12 events per character)
#define FIFO_KEEP       64                      // free entries kept for keys and buttons (moves dropped)

#define FB_DRAW_MS      33                      // about 30 Hz at most

// #define FB_STATS

typedef struct {
    BYTE  type;
    WORD  code;
    SWORD value;
    SWORD value2;
} FB_EVENT;

volatile int Fb_Dirty = 1;
volatile int Fb_FullDirty = 1;                  // s86: whole screen to convert
BYTE *Fb_DirtyMap = NULL;                       // s86: (fbSize >> FB_GRAN_SHIFT) + 1 bytes
static DWORD dirtyMapSize = 0;

// EMFB state (emulation thread; read by Fb_Draw)
static BYTE pal[256][3];                        // [index][R, G, B]
static uint32_t lut8[256];                      // s86: pal as ARGB8888, kept up to date by the palette writes

static inline void lut8_set(int i) {
    lut8[i] = 0xFF000000u | ((uint32_t)pal[i][0] << 16) | ((uint32_t)pal[i][1] << 8) | pal[i][2];
}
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
    DWORD need = (size >> FB_GRAN_SHIFT) + 2;   // s86: dirty map (main thread, emulation paused)
    if (need > dirtyMapSize) {
        BYTE *m = realloc(Fb_DirtyMap, need);
        if (m == NULL) {
            fprintf(stderr, "Framebuffer: no memory for the dirty map, disabled\n");
            System.fbEnabled = false;
            System.fbStride = System.fbSize = 0;
            System.fbEnd = System.fbBase = System.ramMax;
            return;
        }
        Fb_DirtyMap = m;
        dirtyMapSize = need;
    }
    memset(Fb_DirtyMap, 0, dirtyMapSize);
    Fb_FullDirty = 1;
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
    for (int i = 0; i < 256; i++) {             // grey ramp, as Em68030
        pal[i][0] = pal[i][1] = pal[i][2] = (BYTE)i;
        lut8_set(i);
    }
    palIndex = 0;
    enable = 1;
    irqEnable = 0;
    mouseMode = 1;
    SDL_SetAtomicInt(&fifoTail, SDL_GetAtomicInt(&fifoHead));      // FIFO emptied
    Fb_FullDirty = 1;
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
        case 0x14: enable = v & 1; Fb_FullDirty = 1; Fb_Dirty = 1; break;
        case 0x20: palIndex = v; break;
        case 0x21: pal[palIndex][0] = v; lut8_set(palIndex); Fb_FullDirty = 1; Fb_Dirty = 1; break;
        case 0x22: pal[palIndex][1] = v; lut8_set(palIndex); Fb_FullDirty = 1; Fb_Dirty = 1; break;
        case 0x23: pal[palIndex][2] = v; lut8_set(palIndex); palIndex++; Fb_FullDirty = 1; Fb_Dirty = 1; break;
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

//
// s85 (A9): guest keyboard layouts. A key stroke = Linux KEY_* code + Shift / AltGr (right Alt).
// Tables follow the XKB / console-setup layouts the guest is set to:
//   us, us-mac  US (ANSI); the Mac variant differs only by its Option characters, not in the table
//   fr          French AZERTY, PC (ISO, XKB "fr")
//   fr-mac      French AZERTY, Apple (ISO), as set up in the docs: NetBSD wscons fr + the
//               /etc/wscons.mac-fr mapfile, Linux fr(mac) with altgr N = ~ (framebuffer.md 2.3,
//               linux-on-mvme147.md); same characters as the macOS French layout, non-dead
// Levels of a row: base, Shift, AltGr, AltGr + Shift (UTF-8 strings, NULL or "" = none).
// KD_CIRC / KD_DIAER mark the dead keys circumflex / diaeresis.
//
#define KS_SHIFT    1
#define KS_ALTGR    2
#define KD_CIRC     "\x01"
#define KD_DIAER    "\x02"

typedef struct { BYTE key; BYTE mods; } KSTROKE;
typedef struct { BYTE key; const char *lv[4]; } KROW;

static const KROW km_us[] = {
    { 41, { "`", "~" } }, {  2, { "1", "!" } }, {  3, { "2", "@" } }, {  4, { "3", "#" } },
    {  5, { "4", "$" } }, {  6, { "5", "%" } }, {  7, { "6", "^" } }, {  8, { "7", "&" } },
    {  9, { "8", "*" } }, { 10, { "9", "(" } }, { 11, { "0", ")" } }, { 12, { "-", "_" } },
    { 13, { "=", "+" } }, { 26, { "[", "{" } }, { 27, { "]", "}" } }, { 43, { "\\", "|" } },
    { 39, { ";", ":" } }, { 40, { "'", "\"" } }, { 51, { ",", "<" } }, { 52, { ".", ">" } },
    { 53, { "/", "?" } },
    { 16, { "q", "Q" } }, { 17, { "w", "W" } }, { 18, { "e", "E" } }, { 19, { "r", "R" } },
    { 20, { "t", "T" } }, { 21, { "y", "Y" } }, { 22, { "u", "U" } }, { 23, { "i", "I" } },
    { 24, { "o", "O" } }, { 25, { "p", "P" } }, { 30, { "a", "A" } }, { 31, { "s", "S" } },
    { 32, { "d", "D" } }, { 33, { "f", "F" } }, { 34, { "g", "G" } }, { 35, { "h", "H" } },
    { 36, { "j", "J" } }, { 37, { "k", "K" } }, { 38, { "l", "L" } }, { 44, { "z", "Z" } },
    { 45, { "x", "X" } }, { 46, { "c", "C" } }, { 47, { "v", "V" } }, { 48, { "b", "B" } },
    { 49, { "n", "N" } }, { 50, { "m", "M" } }, { 57, { " ", " " } },
    { 0 }
};

#define KM_FR_LETTERS \
    { 16, { "a", "A" } }, { 17, { "z", "Z" } }, { 19, { "r", "R" } }, \
    { 20, { "t", "T" } }, { 21, { "y", "Y" } }, { 22, { "u", "U" } }, { 23, { "i", "I" } }, \
    { 24, { "o", "O" } }, { 25, { "p", "P" } }, { 30, { "q", "Q" } }, { 31, { "s", "S" } }, \
    { 32, { "d", "D" } }, { 33, { "f", "F" } }, { 34, { "g", "G" } }, { 35, { "h", "H" } }, \
    { 36, { "j", "J" } }, { 37, { "k", "K" } }, { 39, { "m", "M" } }, { 44, { "w", "W" } }, \
    { 45, { "x", "X" } }, { 46, { "c", "C" } }, { 47, { "v", "V" } }, { 48, { "b", "B" } }, \
    { 57, { " ", " " } }

static const KROW km_fr[] = {
    { 41, { "²" } },                  {  2, { "&", "1" } },
    {  3, { "é", "2", "~" } },        {  4, { "\"", "3", "#" } },
    {  5, { "'", "4", "{" } },        {  6, { "(", "5", "[" } },
    {  7, { "-", "6", "|" } },        {  8, { "è", "7", "`" } },
    {  9, { "_", "8", "\\" } },       { 10, { "ç", "9", "^" } },
    { 11, { "à", "0", "@" } },        { 12, { ")", "°", "]" } },
    { 13, { "=", "+", "}" } },        { 26, { KD_CIRC, KD_DIAER } },
    { 27, { "$", "£", "¤" } },        { 40, { "ù", "%" } },
    { 43, { "*", "µ" } },             { 86, { "<", ">" } },
    { 50, { ",", "?" } },             { 51, { ";", "." } },
    { 52, { ":", "/" } },             { 53, { "!", "§" } },
    { 18, { "e", "E", "€" } },        { 38, { "l", "L" } },  { 49, { "n", "N" } },
    KM_FR_LETTERS,
    { 0 }
};

static const KROW km_frmac[] = {
    { 41, { "@", "#" } },             {  2, { "&", "1" } },
    {  3, { "é", "2" } },             {  4, { "\"", "3" } },
    {  5, { "'", "4" } },             {  6, { "(", "5", "{", "[" } },
    {  7, { "§", "6" } },             {  8, { "è", "7" } },
    {  9, { "!", "8" } },             { 10, { "ç", "9" } },
    { 11, { "à", "0" } },             { 12, { ")", "°", "}", "]" } },
    { 13, { "-", "_" } },             { 26, { KD_CIRC, KD_DIAER } },
    { 27, { "$", "*" } },             { 40, { "ù", "%" } },
    { 43, { "`", "£" } },             { 86, { "<", ">" } },
    { 50, { ",", "?" } },             { 51, { ";", "." } },
    { 52, { ":", "/", "÷", "\\" } },  { 53, { "=", "+" } },
    { 18, { "e", "E" } },             { 38, { "l", "L", "¬", "|" } },
    { 49, { "n", "N", "~" } },
    KM_FR_LETTERS,
    { 0 }
};

static const struct { const char *name; const KROW *rows; } keymaps[FB_KEYMAP_COUNT] = {
    { "host",   NULL },
    { "us",     km_us },
    { "us-mac", km_us },
    { "fr",     km_fr },
    { "fr-mac", km_frmac },
};

const char *Fb_KeymapName(int k) {
    return ((k >= 0) && (k < FB_KEYMAP_COUNT)) ? keymaps[k].name : "host";
}

int Fb_KeymapParse(const char *name) {
    for (int k = 0; k < FB_KEYMAP_COUNT; k++)
        if (strcmp(name, keymaps[k].name) == 0)
            return k;
    return -1;
}

// character -> stroke through a table (exact level match); false if none
static bool km_find(const KROW *rows, Uint32 cp, KSTROKE *st) {
    for (const KROW *r = rows; r->key; r++)
        for (int l = 0; l < 4; l++) {
            const char *t = r->lv[l];
            if ((t == NULL) || (t[0] == 0)) continue;
            const char *q = t;
            if ((utf8_next(&q) == cp) && (*q == 0)) {
                st->key = r->key;
                st->mods = (BYTE)(((l & 1) ? KS_SHIFT : 0) | ((l & 2) ? KS_ALTGR : 0));
                return true;
            }
        }
    return false;
}

// accented letter -> dead key + base letter (circumflex and diaeresis, as the fr layouts have)
static bool km_compose(Uint32 cp, Uint32 *dead, Uint32 *base) {
    static const char circ_from[] = "aeiouAEIOU";
    static const Uint32 circ_to[] = { 0xE2, 0xEA, 0xEE, 0xF4, 0xFB, 0xC2, 0xCA, 0xCE, 0xD4, 0xDB };
    static const char diae_from[] = "aeiouyAEIOUY";
    static const Uint32 diae_to[] = { 0xE4, 0xEB, 0xEF, 0xF6, 0xFC, 0xFF, 0xC4, 0xCB, 0xCF, 0xD6, 0xDC, 0x178 };
    for (int i = 0; i < 10; i++)
        if (circ_to[i] == cp) { *dead = 1; *base = (Uint32)circ_from[i]; return true; }
    for (int i = 0; i < 12; i++)
        if (diae_to[i] == cp) { *dead = 2; *base = (Uint32)diae_from[i]; return true; }
    if (cp == '^')  { *dead = 1; *base = ' '; return true; }     // dead key + space
    if (cp == 0xA8) { *dead = 2; *base = ' '; return true; }
    return false;
}

// character -> 1 or 2 strokes in the guest layout (0: no way to type it)
static int km_strokes(int map, Uint32 cp, KSTROKE st[2]) {
    if (cp == '\n') { st[0].key = 28; st[0].mods = 0; return 1; }   // Return
    if (cp == '\t') { st[0].key = 15; st[0].mods = 0; return 1; }   // Tab
    if (cp < 0x20 || cp == 0x7F) return 0;                          // CR of CRLF and other controls
    if ((map <= 0) || (map >= FB_KEYMAP_COUNT)) {                   // host layout
        bool shift, altgr;
        WORD k = char_to_linux(cp, &shift, &altgr);
        if (k == 0) return 0;
        st[0].key = (BYTE)k;
        st[0].mods = (BYTE)((shift ? KS_SHIFT : 0) | (altgr ? KS_ALTGR : 0));
        return 1;
    }
    const KROW *rows = keymaps[map].rows;
    if (km_find(rows, cp, &st[0])) return 1;
    Uint32 dead, base;
    if (km_compose(cp, &dead, &base) &&
        km_find(rows, dead, &st[0]) && km_find(rows, base, &st[1]))
        return 2;
    return 0;
}

// press / release the strokes of one character (main thread); false if the FIFO is too full
static bool km_type(const KSTROKE *st, int n) {
    if (FIFO_SIZE - fifo_count() < 6 * n + FIFO_KEEP)
        return false;
    for (int i = 0; i < n; i++) {
        bool altgr = (st[i].mods & KS_ALTGR) != 0, shift = (st[i].mods & KS_SHIFT) != 0;
        if (altgr) key_send(100, true);         // right Alt
        if (shift) key_send(42, true);          // left Shift
        key_send(st[i].key, true);
        key_send(st[i].key, false);
        if (shift) key_send(42, false);
        if (altgr) key_send(100, false);
    }
    return true;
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
        fprintf(stderr, "Framebuffer: paste, %d character(s) without a key in the %s layout skipped\n",
                pasteSkipped, System.keymap ? Fb_KeymapName(System.keymap) : "host");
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
        if (FIFO_SIZE - fifo_count() < 12 + FIFO_KEEP)
            return;                             // full: next pass
        if (rate && pasteCredit < 1.0)
            return;                             // rate reached: next pass
        Uint32 cp = utf8_next(&pastePos);
        KSTROKE st[2];
        int n = km_strokes(System.keymap, cp, st);
        if (n == 0) {
            if (cp >= 0x20) pasteSkipped++;
            continue;
        }
        km_type(st, n);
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

// s85 (A9): symbolic typing (KEY_INPUT symbolic with a guest KEYMAP). Printable characters
// come from SDL_EVENT_TEXT_INPUT (host layout and host dead keys applied by the host) and are
// typed through the guest table; Shift and Alt are not forwarded (the table sets the guest
// modifiers), Ctrl and Cmd are; Ctrl / Cmd + a character key types the key of that character in
// the guest layout (Ctrl+C stays Ctrl+C on an AZERTY guest with a QWERTY host); keys without
// text (arrows, F1-F12, Return, Backspace, Tab, Esc, keypad) stay physical, with Shift added
// when it is held (Shift+Tab, Shift+arrows).
static BYTE symDown[SDL_SCANCODE_COUNT];        // guest key pressed for a host scancode (0: none)
static BYTE symShift[SDL_SCANCODE_COUNT];       // Shift added with it
static bool textOn;                             // SDL text input started on the window

bool Fb_Symbolic(void) {
    return System.keySymbolic && (System.keymap > 0) && (System.keymap < FB_KEYMAP_COUNT);
}

static void text_input_update(void) {
    bool want = (win != NULL) && shown && Fb_Symbolic();
    if (want == textOn) return;
    if (want) SDL_StartTextInput(win);
    else if (win) SDL_StopTextInput(win);
    textOn = want;
}

static bool key_is_text(SDL_Keycode k) {
    if (k & SDLK_SCANCODE_MASK) return false;  // function keys, arrows, keypad, modifiers
    return ((k >= 0x20) && (k < 0x7F)) || (k >= 0xA0);
}

static void sym_key_down(const SDL_KeyboardEvent *k) {
    WORD code = sdl_to_linux(k->scancode);
    if ((code == 42) || (code == 54) || (code == 56) || (code == 100))
        return;                                 // Shift / Alt: set by the table
    if ((code == 29) || (code == 97) || (code == 125) || (code == 126)) {
        if (!k->repeat) key_send(code, true);   // Ctrl / Cmd: physical
        return;
    }
    bool cmd = (k->mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI)) != 0;
    if (key_is_text(k->key) && !cmd)
        return;                                 // the character comes with SDL_EVENT_TEXT_INPUT
    if (k->repeat || (k->scancode >= SDL_SCANCODE_COUNT))
        return;                                 // the guest repeats the keys itself
    BYTE key = (BYTE)code, shift = 0;
    if (cmd && key_is_text(k->key)) {           // Ctrl / Cmd + character: key of that character
        KSTROKE st;
        Uint32 c = (Uint32)k->key;
        if (km_find(keymaps[System.keymap].rows, c, &st))
            key = st.key;
    } else if (k->mod & SDL_KMOD_SHIFT) {
        shift = 1;                              // Shift+Tab, Shift+arrows
    }
    if (key == 0) return;
    if (shift) key_send(42, true);
    key_send(key, true);
    symDown[k->scancode] = key;
    symShift[k->scancode] = shift;
}

static void sym_key_up(const SDL_KeyboardEvent *k) {
    WORD code = sdl_to_linux(k->scancode);
    if ((code == 29) || (code == 97) || (code == 125) || (code == 126)) {
        key_send(code, false);
        return;
    }
    if (k->scancode >= SDL_SCANCODE_COUNT) return;
    if (symDown[k->scancode]) {
        key_send(symDown[k->scancode], false);
        if (symShift[k->scancode]) key_send(42, false);
        symDown[k->scancode] = 0;
        symShift[k->scancode] = 0;
    }
}

static void sym_text(const char *text) {
    const char *p = text;
    while (*p) {
        Uint32 cp = utf8_next(&p);
        KSTROKE st[2];
        int n = km_strokes(System.keymap, cp, st);
        if (n == 0)
            fprintf(stderr, "Framebuffer: U+%04X has no key in the %s layout\n", (unsigned)cp,
                    Fb_KeymapName(System.keymap));
        else if (!km_type(st, n))
            fprintf(stderr, "Framebuffer: event FIFO full, character dropped\n");
    }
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
            memset(symDown, 0, sizeof(symDown));
            memset(symShift, 0, sizeof(symShift));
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
            if (Fb_Symbolic())
                sym_key_down(&e->key);
            else if (!e->key.repeat)            // the guest repeats the keys itself
                key_send(sdl_to_linux(e->key.scancode), true);
            break;
        }
        case SDL_EVENT_KEY_UP:
            if (Fb_Symbolic())
                sym_key_up(&e->key);
            else
                key_send(sdl_to_linux(e->key.scancode), false); // only if sent as pressed
            break;
        case SDL_EVENT_TEXT_INPUT:
            if (Fb_Symbolic())
                sym_text(e->text.text);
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
        text_input_update();
    } else {
        SDL_ShowWindow(win);
        SDL_RaiseWindow(win);
        shown = true;
        force = true;
    }
}

// VRAM (68k byte order) -> ARGB8888, rows y0 .. y1 - 1; dst = first row of the range
static void convert(BYTE *dst, int pitch, int y0, int y1) {
    const BYTE *src = System.ram + System.fbBase + (size_t)y0 * System.fbStride;
    const int w = System.fbWidth, n = y1 - y0;
    if (!enable) {
        for (int y = 0; y < n; y++)
            memset(dst + (size_t)y * pitch, 0, (size_t)w * 4);
        return;
    }
    if (System.fbDepth == 8) {
        const uint32_t *lut = lut8;             // s86: updated by the palette writes, not at each draw
        for (int y = 0; y < n; y++) {
            const BYTE *s = src + (size_t)y * System.fbStride;
            uint32_t *d = (uint32_t *)(dst + (size_t)y * pitch);
            for (int x = 0; x < w; x++)
                d[x] = lut[s[x]];
        }
    } else if (System.fbDepth == 16) {          // RGB565, big-endian
        for (int y = 0; y < n; y++) {
            const BYTE *s = src + (size_t)y * System.fbStride;
            uint32_t *d = (uint32_t *)(dst + (size_t)y * pitch);
            for (int x = 0; x < w; x++, s += 2) {
                uint32_t v = ((uint32_t)s[0] << 8) | s[1];
                uint32_t r = (v >> 11) & 0x1F, g = (v >> 5) & 0x3F, b = v & 0x1F;
                d[x] = 0xFF000000u | (((r << 3) | (r >> 2)) << 16) | (((g << 2) | (g >> 4)) << 8) | ((b << 3) | (b >> 2));
            }
        }
    } else {                                    // 32: xRGB, big-endian
        for (int y = 0; y < n; y++) {
            const BYTE *s = src + (size_t)y * System.fbStride;
            uint32_t *d = (uint32_t *)(dst + (size_t)y * pitch);
            for (int x = 0; x < w; x++, s += 4)
                d[x] = 0xFF000000u | ((uint32_t)s[1] << 16) | ((uint32_t)s[2] << 8) | s[3];
        }
    }
}

// rows y0 .. y1 - 1 converted into the texture (main thread)
static void update_rows(int y0, int y1) {
    SDL_Rect r = { 0, y0, System.fbWidth, y1 - y0 };
    void *pixels;
    int pitch;
    if (SDL_LockTexture(tex, &r, &pixels, &pitch)) {
        convert((BYTE *)pixels, pitch, y0, y1);
        SDL_UnlockTexture(tex);
    }
}

// s86 (B5): converts only the rows of the dirty granules. Each granule is cleared before its
// rows are converted, so a write made meanwhile marks it again for the next pass. Rows closer
// than FB_ROW_GAP are merged into one band (fewer texture locks).
#define FB_ROW_GAP 16
static int    rowsConverted;                    // statistics (rows per second, FB_STATS)
static void update_dirty(void) {
    const int h = System.fbHeight;
    const DWORD stride = System.fbStride;
    const DWORD ng = ((System.fbSize - 1) >> FB_GRAN_SHIFT) + 1;
    int y0 = -1, y1 = -1;                       // current band
    for (DWORD g = 0; g < ng; g++) {
        if (!Fb_DirtyMap[g]) continue;
        Fb_DirtyMap[g] = 0;
        int a = (int)(((DWORD)g << FB_GRAN_SHIFT) / stride);
        int b = (int)((((DWORD)(g + 1) << FB_GRAN_SHIFT) - 1) / stride) + 1;
        if (b > h) b = h;
        if (a >= b) continue;
        if ((y0 >= 0) && (a <= y1 + FB_ROW_GAP)) {
            if (b > y1) y1 = b;                 // granules come in increasing order: extend
        } else {
            if (y0 >= 0) { update_rows(y0, y1); rowsConverted += y1 - y0; }
            y0 = a;
            y1 = b;
        }
    }
    if (y0 >= 0) { update_rows(y0, y1); rowsConverted += y1 - y0; }
}

void Fb_Draw(void) {
    static Uint64 next = 0;
    if (!System.fbEnabled || win == NULL)
        paste_end(pasteText != NULL);           // no window any more: drop the rest
    else
        paste_pump();                           // s79: paste in progress
    if (win == NULL)
        return;
    text_input_update();                        // s85: symbolic typing on / off (UI, Load Config)
    if (!System.fbEnabled) {                    // disabled by a restart (UI, Load Config)
        if (shown) Fb_Toggle();
        text_input_update();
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
    if ((Fb_Dirty || force) && System.ram) {
        Fb_Dirty = 0;                           // before the copy: a later write is seen next time
        if (Fb_FullDirty || force) {            // palette, ENABLE, reset, new texture, expose
            Fb_FullDirty = 0;
            force = false;
            memset(Fb_DirtyMap, 0, ((System.fbSize - 1) >> FB_GRAN_SHIFT) + 1);
            update_rows(0, System.fbHeight);
            rowsConverted += System.fbHeight;
        } else {
            update_dirty();                     // s86: only the rows written since the last pass
        }
    }
#ifdef FB_STATS
    static Uint64 st = 0;
    if (t >= st + 1000) {
        if (st) fprintf(stderr, "Framebuffer: %d rows/s converted (%d per screen)\n", rowsConverted, System.fbHeight);
        rowsConverted = 0;
        st = t;
    }
#endif
    SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
    SDL_RenderClear(ren);
    SDL_RenderTexture(ren, tex, NULL, NULL);
    SDL_RenderPresent(ren);
}

// s94: snapshot of the EMFB / EMKM state (the VRAM is saved with the RAM)
void Fb_Snapshot(SNAP *s) {
    struct { BYTE pal[256][3], palIndex, enable, irqEnable, mouseMode; int head, tail, abs; FB_EVENT fifo[FIFO_SIZE]; } v;
    memset(&v, 0, sizeof(v));
    memcpy(v.pal, pal, sizeof(pal));
    v.palIndex = palIndex; v.enable = enable; v.irqEnable = irqEnable; v.mouseMode = mouseMode;
    v.head = SDL_GetAtomicInt(&fifoHead); v.tail = SDL_GetAtomicInt(&fifoTail); v.abs = SDL_GetAtomicInt(&mouseAbs);
    memcpy(v.fifo, fifo, sizeof(fifo));
    Snapshot_Data(s, "FB", &v, sizeof(v));
    if (Snapshot_Mode(s) != SNAP_LOAD) return;
    memcpy(pal, v.pal, sizeof(pal));
    for (int i = 0; i < 256; i++) lut8_set(i);
    palIndex = v.palIndex; enable = v.enable; irqEnable = v.irqEnable; mouseMode = v.mouseMode;
    memcpy(fifo, v.fifo, sizeof(fifo));
    SDL_SetAtomicInt(&fifoHead, v.head); SDL_SetAtomicInt(&fifoTail, v.tail); SDL_SetAtomicInt(&mouseAbs, v.abs);
}
