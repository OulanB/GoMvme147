//
//  term_core.c
//  Mvme147
//
//  Created by Olivier De Smet on 13/11/2026. & Claude
//
//  terminal emulation core : VT100 (ANSI), VT52, ADM (original CP/M terminal)
//
//  No SDL here : the screen is an array of cells (character + attributes), terminal.c draws it.
//
//  VT100 parser : DEC/ANSI state machine (P. Williams) simplified :
//    GROUND -> ESC -> ESC_INT (intermediate) / CSI (parameters, private marker, intermediate) / STRING (DCS, OSC, ...)
//    C0 controls are executed in every state (except in strings), CAN/SUB abort a sequence.
//

#include <string.h>
#include <stdio.h>
#include "term_core.h"

enum {
    S_GROUND = 0,
    S_ESC,              // after ESC
    S_ESC_INT,          // ESC + intermediate ( ) # ...
    S_CSI,              // ESC [ parameters
    S_CSI_IGNORE,       // malformed CSI : ignore up to the final character
    S_STRING,           // DCS / OSC / PM / APC : ignored up to ST (ESC \) or BEL
    S_STRING_ESC,       // ESC inside a string
    S_V52_ESC,          // VT52 : after ESC
    S_V52_Y1,           // VT52 : ESC Y row
    S_V52_Y2,           // VT52 : ESC Y row col
    S_ADM_ESC,          // ADM : after ESC
    S_ADM_POS1,         // ADM : ESC = row
    S_ADM_POS2,         // ADM : ESC = row col
    S_ADM_REV,          // ADM : ESC G x
};

#define BLANK   0x0020

static void reply(TERM_CORE *t, const char *s) {
    if (t->reply)
        t->reply(t->reply_ctx, s);
}

//
// screen primitives
//
static void clear_cells(TERM_CORE *t, int y, int x0, int x1, uint16_t blank) {      // [x0, x1[
    for (int i = x0; i < x1; i++)
        t->screen[y][i] = blank;
}

static void clear_rows(TERM_CORE *t, int y0, int y1, uint16_t blank) {                // [y0, y1[ : single width again
    for (int j = y0; j < y1; j++) {
        clear_cells(t, j, 0, TERM_MAXW, blank);
        t->lattr[j] = LA_SINGLE;
    }
}

int TermCore_LineWidth(TERM_CORE *t, int y) {
    return (t->lattr[y] != LA_SINGLE) ? t->w / 2 : t->w;
}

static int rmargin(TERM_CORE *t) {                  // last column of the cursor line
    return TermCore_LineWidth(t, t->y) - 1;
}

static void scroll_up(TERM_CORE *t, int top, int bottom, int n) {    // region [top, bottom] up by n lines
    if (n > bottom - top + 1) n = bottom - top + 1;
    for (int j = top; j <= bottom - n; j++) {
        memcpy(t->screen[j], t->screen[j + n], sizeof(t->screen[0]));
        t->lattr[j] = t->lattr[j + n];
    }
    clear_rows(t, bottom - n + 1, bottom + 1, BLANK);
}

static void scroll_down(TERM_CORE *t, int top, int bottom, int n) {  // region [top, bottom] down by n lines
    if (n > bottom - top + 1) n = bottom - top + 1;
    for (int j = bottom; j >= top + n; j--) {
        memcpy(t->screen[j], t->screen[j - n], sizeof(t->screen[0]));
        t->lattr[j] = t->lattr[j - n];
    }
    clear_rows(t, top, top + n, BLANK);
}

static void set_default_tabs(TERM_CORE *t) {
    for (int i = 0; i < TERM_MAXW; i++)
        t->tabs[i] = (i % 8) == 0 && i != 0;
}

static int rmargin(TERM_CORE *t);
static void index_down(TERM_CORE *t) {      // LF / IND : down one line, scroll the region at its bottom
    t->wrapnext = false;
    if (t->y == t->bottom)
        scroll_up(t, t->top, t->bottom, 1);
    else if (t->y < t->h - 1)
        t->y++;
    if (t->x > rmargin(t)) t->x = rmargin(t);
}

static void reverse_index(TERM_CORE *t) {   // RI : up one line, scroll the region at its top
    t->wrapnext = false;
    if (t->y == t->top)
        scroll_down(t, t->top, t->bottom, 1);
    else if (t->y > 0)
        t->y--;
    if (t->x > rmargin(t)) t->x = rmargin(t);
}

static void carriage_return(TERM_CORE *t) {
    t->x = 0;
    t->wrapnext = false;
}

static void tab(TERM_CORE *t) {
    t->wrapnext = false;
    while (t->x < rmargin(t)) {
        t->x++;
        if (t->tabs[t->x]) break;
    }
}

static void backspace(TERM_CORE *t) {
    t->wrapnext = false;
    if (t->x > 0) t->x--;
}

static void cursor_to(TERM_CORE *t, int row, int col) {    // absolute, origin mode aware (0 based)
    int lo = 0, hi = t->h - 1;
    if (t->decom) {
        row += t->top;
        lo = t->top;
        hi = t->bottom;
    }
    if (row < lo) row = lo;
    if (row > hi) row = hi;
    t->y = row;
    if (col < 0) col = 0;
    if (col > rmargin(t)) col = rmargin(t);
    t->x = col;
    t->wrapnext = false;
}

static void clamp_x(TERM_CORE *t) {                 // after a vertical move : double width line
    if (t->x > rmargin(t)) t->x = rmargin(t);
}

static uint8_t map_char(TERM_CORE *t, uint8_t c, uint16_t *flag) {
    *flag = 0;
    if (c >= 0x80)                          // 8 bit characters : not yet displayed
        return '?';
    if (t->kind == TERM_ADM)
        return c;
    if (t->ansi) {
        if (t->g[t->gl] == 1 && c >= 0x5F && c <= 0x7E)
            *flag = TA_GRAPHIC;             // DEC special graphics
    } else if (t->vt52graph && c >= 0x5E && c <= 0x7E) {
        *flag = TA_GRAPHIC | TA_VT52;       // VT52 graphics
    }
    return c;
}

static void put_char(TERM_CORE *t, uint8_t c) {
    uint16_t flag;
    c = map_char(t, c, &flag);
    if (t->kind == TERM_ADM) {                          // original behaviour : immediate wrap, scroll at the bottom
        t->screen[t->y][t->x] = c | t->attr;
        if (++t->x == t->w) {
            t->x = 0;
            if (++t->y == t->h) {
                t->y--;
                scroll_up(t, 0, t->h - 1, 1);
            }
        }
        return;
    }
    if (!t->ansi) {                                     // VT52 : no auto wrap, stays in the last column
        t->screen[t->y][t->x] = c | flag | t->attr;
        if (t->x < rmargin(t)) t->x++;
        return;
    }
    if (t->wrapnext && t->decawm) {                     // VT100 delayed wrap
        carriage_return(t);
        index_down(t);
    }
    int rm = rmargin(t);
    if (t->x > rm) t->x = rm;
    if (t->irm)                                         // insert mode : shift the rest of the line
        memmove(&t->screen[t->y][t->x + 1], &t->screen[t->y][t->x], (rm - t->x) * sizeof(uint16_t));
    t->screen[t->y][t->x] = c | flag | t->attr;
    if (t->x == rm)
        t->wrapnext = true;                             // even without DECAWM (ignored then)
    else
        t->x++;
}

static void set_columns(TERM_CORE *t, int w) {      // DECCOLM : the screen is cleared, cursor home
    t->w = w;
    clear_rows(t, 0, TERM_MAXH, BLANK);
    t->top = 0;
    t->bottom = t->h - 1;
    cursor_to(t, 0, 0);
    t->x = 0; t->y = 0;
}

static void save_cursor(TERM_CORE *t) {
    t->saved.x = t->x;
    t->saved.y = t->y;
    t->saved.attr = t->attr;
    t->saved.g[0] = t->g[0];
    t->saved.g[1] = t->g[1];
    t->saved.gl = t->gl;
    t->saved.decom = t->decom;
    t->saved.wrapnext = t->wrapnext;
}

static void restore_cursor(TERM_CORE *t) {
    t->x = t->saved.x;
    t->y = t->saved.y;
    if (t->x > t->w - 1) t->x = t->w - 1;
    if (t->y > t->h - 1) t->y = t->h - 1;
    t->attr = t->saved.attr;
    t->g[0] = t->saved.g[0];
    t->g[1] = t->saved.g[1];
    t->gl = t->saved.gl;
    t->decom = t->saved.decom;
    t->wrapnext = t->saved.wrapnext;
}

//
// init / reset
//
void TermCore_Reset(TERM_CORE *t) {
    int kind = t->kind;
    term_reply_f r = t->reply;
    void *ctx = t->reply_ctx;
    memset(t, 0, sizeof(*t));
    t->kind = kind;
    t->reply = r;
    t->reply_ctx = ctx;
    t->w = 80;
    t->h = (kind == TERM_ADM) ? 25 : 24;
    t->top = 0;
    t->bottom = t->h - 1;
    t->ansi = (kind == TERM_VT100);
    t->decawm = true;
    t->dectcem = true;
    set_default_tabs(t);
    clear_rows(t, 0, TERM_MAXH, BLANK);
    save_cursor(t);
    t->state = S_GROUND;
    t->dirty = true;
}

void TermCore_Init(TERM_CORE *t, int kind, term_reply_f r, void *ctx) {
    memset(t, 0, sizeof(*t));
    t->kind = kind;
    t->reply = r;
    t->reply_ctx = ctx;
    TermCore_Reset(t);
}

//
// VT100 : CSI sequences
//
static int par(TERM_CORE *t, int i, int def) {      // parameter i, default if absent or 0
    if (i >= t->npar || t->par[i] == 0) return def;
    return t->par[i];
}

static void csi_mode(TERM_CORE *t, bool set) {      // SM / RM, DECSET / DECRST
    for (int i = 0; i < t->npar || i == 0; i++) {
        int m = (i < t->npar) ? t->par[i] : 0;
        if (t->priv == '?') {
            switch (m) {
                case 1:  t->decckm = set; break;
                case 2:  if (!set) { fprintf(stderr, "TERM: VT52 mode requested (ESC [ ? 2 l)\n"); t->ansi = false; t->vt52graph = false; } break;  // DECANM : VT52 mode
//                case 2:  if (!set) { t->ansi = false; t->vt52graph = false; } break;  // DECANM : VT52 mode
                case 3:  set_columns(t, set ? 132 : 80); break;
                case 5:  t->decscnm = set; break;
                case 6:  t->decom = set; cursor_to(t, 0, 0); break;
                case 7:  t->decawm = set; if (!set) t->wrapnext = false; break;
                case 25: t->dectcem = set; break;
                default: break;                     // 4 (smooth scroll), 8 (autorepeat), ... : nothing to do
            }
        } else if (t->priv == 0) {
            switch (m) {
                case 4:  t->irm = set; break;
                case 20: t->lnm = set; break;
                default: break;
            }
        }
    }
}

static void csi_sgr(TERM_CORE *t) {
    if (t->npar == 0) { t->attr = 0; return; }
    for (int i = 0; i < t->npar; i++) {
        switch (t->par[i]) {
            case 0:  t->attr = 0; break;
            case 1:  t->attr |= TA_BOLD; break;
            case 4:  t->attr |= TA_UNDERLINE; break;
            case 5:  t->attr |= TA_BLINK; break;
            case 7:  t->attr |= TA_INVERSE; break;
            case 22: t->attr &= ~TA_BOLD; break;
            case 24: t->attr &= ~TA_UNDERLINE; break;
            case 25: t->attr &= ~TA_BLINK; break;
            case 27: t->attr &= ~TA_INVERSE; break;
            default: break;                         // colours, ... : ignored
        }
    }
}

static void csi_dispatch(TERM_CORE *t, uint8_t f) {
    int n = par(t, 0, 1);
    char buf[32];

    if (t->inter != 0) return;                      // no CSI with intermediate is supported (DECSCUSR, ...)
    if (t->priv != 0 && t->priv != '?' && f != 'c') return;

    switch (f) {
        case 'A': {                                 // CUU : stops at the top margin when inside the region
            int lim = (t->y >= t->top) ? t->top : 0;
            t->y = (t->y - n < lim) ? lim : t->y - n;
            t->wrapnext = false;
            clamp_x(t);
        } break;
        case 'B': case 'e': {                       // CUD / VPR
            int lim = (t->y <= t->bottom) ? t->bottom : t->h - 1;
            t->y = (t->y + n > lim) ? lim : t->y + n;
            t->wrapnext = false;
            clamp_x(t);
        } break;
        case 'C': case 'a':                         // CUF / HPR
            t->x = (t->x + n > rmargin(t)) ? rmargin(t) : t->x + n;
            t->wrapnext = false;
            break;
        case 'D':                                   // CUB
            t->x = (t->x - n < 0) ? 0 : t->x - n;
            t->wrapnext = false;
            break;
        case 'E':                                   // CNL
            carriage_return(t);
            for (int i = 0; i < n; i++) if (t->y < t->h - 1) t->y++;
            break;
        case 'F':                                   // CPL
            carriage_return(t);
            for (int i = 0; i < n; i++) if (t->y > 0) t->y--;
            break;
        case 'G': case '`':                         // CHA / HPA
            t->x = (n - 1 > rmargin(t)) ? rmargin(t) : n - 1;
            t->wrapnext = false;
            break;
        case 'H': case 'f':                         // CUP / HVP
            cursor_to(t, par(t, 0, 1) - 1, par(t, 1, 1) - 1);
            break;
        case 'd':                                   // VPA
            cursor_to(t, n - 1, t->x);
            break;
        case 'J':                                   // ED
            switch (par(t, 0, 0)) {
                case 0:
                    clear_cells(t, t->y, t->x, TERM_MAXW, BLANK);
                    clear_rows(t, t->y + 1, TERM_MAXH, BLANK);
                    break;
                case 1:
                    clear_rows(t, 0, t->y, BLANK);
                    clear_cells(t, t->y, 0, t->x + 1, BLANK);
                    break;
                case 2:
                    clear_rows(t, 0, TERM_MAXH, BLANK);
                    break;
            }
            break;
        case 'K':                                   // EL
            switch (par(t, 0, 0)) {
                case 0: clear_cells(t, t->y, t->x, TERM_MAXW, BLANK); break;
                case 1: clear_cells(t, t->y, 0, t->x + 1, BLANK); break;
                case 2: clear_cells(t, t->y, 0, TERM_MAXW, BLANK); break;
            }
            break;
        case 'L':                                   // IL : inside the region only
            if (t->y >= t->top && t->y <= t->bottom) {
                scroll_down(t, t->y, t->bottom, n);
                carriage_return(t);
            }
            break;
        case 'M':                                   // DL
            if (t->y >= t->top && t->y <= t->bottom) {
                scroll_up(t, t->y, t->bottom, n);
                carriage_return(t);
            }
            break;
        case '@': {                                 // ICH
            int lw = rmargin(t) + 1;
            if (n > lw - t->x) n = lw - t->x;
            memmove(&t->screen[t->y][t->x + n], &t->screen[t->y][t->x], (lw - t->x - n) * sizeof(uint16_t));
            clear_cells(t, t->y, t->x, t->x + n, BLANK);
            t->wrapnext = false;
        } break;
        case 'P': {                                 // DCH
            int lw = rmargin(t) + 1;
            if (n > lw - t->x) n = lw - t->x;
            memmove(&t->screen[t->y][t->x], &t->screen[t->y][t->x + n], (lw - t->x - n) * sizeof(uint16_t));
            clear_cells(t, t->y, lw - n, lw, BLANK);
            t->wrapnext = false;
        } break;
        case 'X': {                                 // ECH
            int e = t->x + n;
            if (e > t->w) e = t->w;
            clear_cells(t, t->y, t->x, e, BLANK);
            t->wrapnext = false;
        } break;
        case 'S':                                   // SU
            scroll_up(t, t->top, t->bottom, n);
            break;
        case 'T':                                   // SD
            scroll_down(t, t->top, t->bottom, n);
            break;
        case 'r': {                                 // DECSTBM
            int top = par(t, 0, 1) - 1, bot = par(t, 1, t->h) - 1;
            if (bot > t->h - 1) bot = t->h - 1;
            if (top < bot) {
                t->top = top;
                t->bottom = bot;
                cursor_to(t, 0, 0);
            }
        } break;
        case 'm':                                   // SGR
            csi_sgr(t);
            break;
        case 'g':                                   // TBC
            if (par(t, 0, 0) == 0) t->tabs[t->x] = false;
            else if (par(t, 0, 0) == 3) memset(t->tabs, 0, sizeof(t->tabs));
            break;
        case 'h':
            csi_mode(t, true);
            break;
        case 'l':
            csi_mode(t, false);
            break;
        case 'n':                                   // DSR
            if (t->priv) break;
            if (par(t, 0, 0) == 5) {
                reply(t, "\x1B[0n");
            } else if (par(t, 0, 0) == 6) {
                int row = t->y + 1 - (t->decom ? t->top : 0);
                snprintf(buf, sizeof(buf), "\x1B[%d;%dR", row, t->x + 1);
                reply(t, buf);
            }
            break;
        case 'c':                                   // DA : VT100 with advanced video option
            if (t->priv == 0 && par(t, 0, 0) == 0)
                reply(t, "\x1B[?1;2c");
            break;
        case 's':                                   // save cursor (SCO)
            if (!t->priv) save_cursor(t);
            break;
        case 'u':                                   // restore cursor (SCO)
            if (!t->priv) restore_cursor(t);
            break;
        default:                                    // q (LEDs), x (DECREQTPARM), y (tests), ... : ignored
            break;
    }
}

//
// VT100 : ESC sequences
//
static void esc_dispatch(TERM_CORE *t, uint8_t f) {
    if (t->inter == '(' || t->inter == ')') {           // SCS : G0 / G1
        int set = (f == '0') ? 1 : 0;                   // '0' DEC special graphics, 'B' 'A' '1' '2' : ASCII
        t->g[t->inter == ')'] = set;
        return;
    }
    if (t->inter == '#') {
        if (f == '8') {                                 // DECALN : screen full of E
            clear_rows(t, 0, TERM_MAXH, BLANK);
            for (int j = 0; j < t->h; j++)
                for (int i = 0; i < t->w; i++)
                    t->screen[j][i] = 'E';
            t->top = 0;
            t->bottom = t->h - 1;
            t->decom = false;
            cursor_to(t, 0, 0);
        }
        switch (f) {                                    // DECDHL / DECSWL / DECDWL
            case '3': t->lattr[t->y] = LA_DHTOP; break;
            case '4': t->lattr[t->y] = LA_DHBOTTOM; break;
            case '5': t->lattr[t->y] = LA_SINGLE; break;
            case '6': t->lattr[t->y] = LA_DWIDTH; break;
        }
        clamp_x(t);
        t->wrapnext = false;
        return;
    }
    if (t->inter != 0) return;
    switch (f) {
        case '7': save_cursor(t); break;                // DECSC
        case '8': restore_cursor(t); break;             // DECRC
        case 'D': index_down(t); break;                 // IND
        case 'E': carriage_return(t); index_down(t); break;     // NEL
        case 'M': reverse_index(t); break;              // RI
        case 'H': t->tabs[t->x] = true; break;          // HTS
        case 'c': TermCore_Reset(t); break;             // RIS
        case '=': t->deckpam = true; break;             // DECKPAM
        case '>': t->deckpam = false; break;            // DECKPNM
        case 'Z': reply(t, "\x1B[?1;2c"); break;        // DECID
        default: break;
    }
}

//
// C0 controls (VT100 and VT52)
//
static bool control(TERM_CORE *t, uint8_t c) {      // true : handled
    switch (c) {
        case 0x00: case 0x07: case 0x7F:            // NUL, BEL (no sound), DEL
            return true;
        case 0x08: backspace(t); return true;
        case 0x09: tab(t); return true;
        case 0x0A: case 0x0B: case 0x0C:            // LF VT FF
            if (t->lnm && t->ansi) carriage_return(t);
            index_down(t);
            return true;
        case 0x0D: carriage_return(t); return true;
        case 0x0E: if (t->ansi) t->gl = 1; return true;     // SO
        case 0x0F: if (t->ansi) t->gl = 0; return true;     // SI
        case 0x18: case 0x1A:                       // CAN SUB : abort the sequence
            t->state = S_GROUND;
            return true;
        case 0x1B:
            t->state = t->ansi ? S_ESC : S_V52_ESC;
            t->inter = 0;
            return true;
    }
    return c < 0x20;                                // other C0 : ignored
}

static void put_vt100(TERM_CORE *t, uint8_t c) {
    if (t->state == S_STRING || t->state == S_STRING_ESC) {    // DCS OSC ... : skipped up to ST or BEL
        if (c == 0x07 || (t->state == S_STRING_ESC && c == '\\')) t->state = S_GROUND;
        else if (c == 0x1B) t->state = S_STRING_ESC;
        else if (c == 0x18 || c == 0x1A) t->state = S_GROUND;
        else t->state = S_STRING;
        return;
    }
    if (c < 0x20 || c == 0x7F) {
        control(t, c);
        return;
    }
    switch (t->state) {
        case S_GROUND:
            put_char(t, c);
            break;
        case S_ESC:
            if (c == '[') {
                t->state = S_CSI;
                t->npar = 0;
                t->par[0] = 0;
                t->priv = 0;
                t->inter = 0;
            } else if (c == 'P' || c == ']' || c == '^' || c == '_' || c == 'X') {
                t->state = S_STRING;
            } else if (c >= 0x20 && c <= 0x2F) {
                t->inter = c;
                t->state = S_ESC_INT;
            } else {
                t->state = S_GROUND;
                esc_dispatch(t, c);
            }
            break;
        case S_ESC_INT:
            if (c >= 0x20 && c <= 0x2F) {
                t->inter = c;                       // keep the last one
            } else {
                t->state = S_GROUND;
                esc_dispatch(t, c);
            }
            break;
        case S_CSI:
            if (c >= '0' && c <= '9') {
                if (t->npar == 0) t->npar = 1;
                if (t->par[t->npar - 1] < 10000)
                    t->par[t->npar - 1] = t->par[t->npar - 1] * 10 + (c - '0');
            } else if (c == ';') {
                if (t->npar == 0) t->npar = 1;      // empty first parameter
                if (t->npar < TERM_MAXPAR) {
                    t->par[t->npar++] = 0;
                } else {
                    t->state = S_CSI_IGNORE;
                }
            } else if (c >= 0x3C && c <= 0x3F) {    // < = > ? : private marker, only before the parameters
                if (t->npar == 0 && t->priv == 0) t->priv = c;
                else t->state = S_CSI_IGNORE;
            } else if (c >= 0x20 && c <= 0x2F) {
                t->inter = c;
            } else if (c >= 0x40 && c <= 0x7E) {
                t->state = S_GROUND;
                csi_dispatch(t, c);
            } else {
                t->state = S_CSI_IGNORE;            // ':' ...
            }
            break;
        case S_CSI_IGNORE:
            if (c >= 0x40 && c <= 0x7E) t->state = S_GROUND;
            break;
        default:
            t->state = S_GROUND;
            break;
    }
}

//
// VT52
//
static void put_vt52(TERM_CORE *t, uint8_t c) {
    if (t->state == S_V52_Y1) {
        if (c == 0x1B) { t->state = S_V52_ESC; return; }
        t->posrow = c - 32;
        t->state = S_V52_Y2;
        return;
    }
    if (t->state == S_V52_Y2) {
        int row = t->posrow, col = c - 32;
        t->state = S_GROUND;
        if (row >= 0 && row < t->h) t->y = row;     // out of range : the coordinate is not changed
        if (col >= 0 && col < t->w) t->x = col;
        return;
    }
    if (c < 0x20 || c == 0x7F) {
        control(t, c);
        return;
    }
    if (t->state == S_V52_ESC) {
        t->state = S_GROUND;
        switch (c) {
            case 'A': if (t->y > 0) t->y--; break;
            case 'B': if (t->y < t->h - 1) t->y++; break;
            case 'C': if (t->x < t->w - 1) t->x++; break;
            case 'D': if (t->x > 0) t->x--; break;
            case 'F': t->vt52graph = true; break;
            case 'G': t->vt52graph = false; break;
            case 'H': t->x = 0; t->y = 0; break;
            case 'I':                               // reverse line feed
                if (t->y == 0) scroll_down(t, 0, t->h - 1, 1);
                else t->y--;
                break;
            case 'J':                               // erase to end of screen
                clear_cells(t, t->y, t->x, TERM_MAXW, BLANK);
                clear_rows(t, t->y + 1, TERM_MAXH, BLANK);
                break;
            case 'K':                               // erase to end of line
                clear_cells(t, t->y, t->x, TERM_MAXW, BLANK);
                break;
            case 'Y': t->state = S_V52_Y1; break;
            case 'Z': reply(t, "\x1B/Z"); break;    // identify : VT52 without copier
            case '=': t->deckpam = true; break;
            case '>': t->deckpam = false; break;
            case '<':                               // ANSI mode (only a VT100 knows it)
                if (t->kind == TERM_VT100) {
                    t->ansi = true;
                    t->vt52graph = false;
                }
                break;
            default: break;
        }
        return;
    }
    t->state = S_GROUND;
    put_char(t, c);
}

//
// ADM : the original CP/M terminal (behaviour kept, CR / LF corrected)
//
static void put_adm(TERM_CORE *t, uint8_t c) {
    uint16_t blank = (t->attr & TA_INVERSE) ? (BLANK | TA_INVERSE) : BLANK;
    switch (t->state) {
        case S_GROUND:
            switch (c) {
                case 8:  if (t->x > 0) t->x--; break;
                case 9:  break;
                case 10:                                    // LF
                    if (++t->y >= t->h) {
                        scroll_up(t, 0, t->h - 1, 1);
                        t->y--;
                    }
                    break;
                case 13: t->x = 0; break;                   // CR
                case 26: clear_rows(t, 0, t->h, blank); break;  // clear all screen
                case 27: t->state = S_ADM_ESC; break;
                case 'A' - 0x40: if (t->y > 0) t->y--; break;           // cursor up
                case 'X' - 0x40: if (t->y < t->h - 1) t->y++; break;    // cursor down
                case 'D' - 0x40: if (t->x < t->w - 1) t->x++; break;    // cursor right
                case 'S' - 0x40: if (t->x > 0) t->x--; break;           // cursor left
                default:
                    if (c > 31 && c != 0x7F) put_char(t, c);
                    break;
            }
            break;
        case S_ADM_ESC:
            switch (c) {
                case '=': t->state = S_ADM_POS1; break;     // position
                case 'G': t->state = S_ADM_REV; break;      // reverse
                case 'T':                                   // clear to end of line
                    clear_cells(t, t->y, t->x, t->w, blank);
                    t->state = S_GROUND;
                    break;
                default: t->state = S_GROUND; break;
            }
            break;
        case S_ADM_POS1:
            t->posrow = c - 32;
            t->state = S_ADM_POS2;
            break;
        case S_ADM_POS2: {
            int col = c - 32, row = t->posrow;
            if (col < 0) col = 0;
            if (row < 0) row = 0;
            if (col >= t->w) col = t->w - 1;
            if (row >= t->h) row = t->h - 1;
            t->x = col;
            t->y = row;
            t->state = S_GROUND;
        } break;
        case S_ADM_REV:
            if (c == '4') t->attr |= TA_INVERSE;
            else t->attr &= ~TA_INVERSE;
            t->state = S_GROUND;
            break;
        default:
            t->state = S_GROUND;
            break;
    }
}

void TermCore_Put(TERM_CORE *t, uint8_t c) {
    t->dirty = true;
    if (t->kind == TERM_ADM)
        put_adm(t, c);
    else if (t->ansi)
        put_vt100(t, c);
    else
        put_vt52(t, c);
}

//
// glyph of a cell : DEC special graphics are drawn with ASCII approximations until the atlas has them
//
uint8_t TermCore_Glyph(uint16_t cell) {
    uint8_t c = cell & TA_CHAR;
    if ((cell & (TA_GRAPHIC | TA_VT52)) == (TA_GRAPHIC | TA_VT52)) {
        static const char fallback52[] =    // 0x5E .. 0x7E
            "  ?#////o+>.:v--------0123456789P";
        //   ^_`abcdefghijklmnopqrstuvwxyz{|}~
        if (c >= 0x5E && c <= 0x7E)
            c = (uint8_t)fallback52[c - 0x5E];
    } else if (cell & TA_GRAPHIC) {
        static const char fallback[] =      // 0x5F .. 0x7E
            " *#????o+??+++++----_++++|<>p#L.";
        //   _`abcdefghijklmnopqrstuvwxyz{|}~
        if (c >= 0x5F && c <= 0x7E)
            c = (uint8_t)fallback[c - 0x5F];
    }
    if (c < 0x20 || c > 0x7E) c = ' ';
    return c;
}
