//
//  term_core.h
//  Mvme147
//
//  Created by Olivier De Smet on 13/11/2026. & Claude
//
//  terminal emulation core : screen model and escape sequence parsing (no SDL, testable on the host)
//
//  kinds :
//    TERM_VT100  ANSI / VT100 (can switch to VT52 mode with ESC [ ? 2 l, back with ESC <)
//    TERM_ADM    the original CP/M terminal (ESC = row col, ^Z clear, ESC G 4 reverse, ESC T ...)
//    TERM_VT52   VT52
//

#ifndef TERM_CORE_H
#define TERM_CORE_H

#include <stdint.h>
#include <stdbool.h>

#define TERM_VT100      1
#define TERM_ADM        2
#define TERM_VT52       3

#define TERM_MAXW       132
#define TERM_MAXH       25
#define TERM_MAXPAR     16

// a cell : character (low 8 bits) + attributes
#define TA_INVERSE      0x0100
#define TA_BOLD         0x0200
#define TA_UNDERLINE    0x0400
#define TA_BLINK        0x0800
#define TA_GRAPHIC      0x1000          // character of a graphics set (DEC special graphics, or VT52 if TA_VT52)
#define TA_VT52         0x2000          // with TA_GRAPHIC : VT52 graphics set
#define TA_CHAR         0x00FF

// line attributes (ESC # 3/4/5/6)
#define LA_SINGLE       0
#define LA_DWIDTH       1               // double width
#define LA_DHTOP        2               // double height, top half (double width too)
#define LA_DHBOTTOM     3               // double height, bottom half

typedef void (*term_reply_f)(void *ctx, const char *s);   // bytes sent back to the host (DA, DSR, ESC Z)

typedef struct {
    int         x, y;
    uint16_t    attr;
    int         g[2], gl;
    bool        decom, wrapnext;
} TERM_SAVED;

typedef struct {
    int         kind;
    int         w, h;                   // 80 or 132 columns, 24 (VT) or 25 (ADM) rows
    uint16_t    screen[TERM_MAXH][TERM_MAXW];
    uint8_t     lattr[TERM_MAXH];       // line attributes LA_xxx
    int         x, y;
    bool        wrapnext;               // VT100 : cursor in the last column, wrap at the next character
    int         top, bottom;            // scrolling region (rows, inclusive)
    bool        tabs[TERM_MAXW];
    uint16_t    attr;                   // current attributes (TA_xxx)
    int         g[2];                   // G0 G1 : 0 ASCII, 1 DEC special graphics
    int         gl;                     // active set (SO -> 1, SI -> 0)
    TERM_SAVED  saved;

    // modes
    bool        ansi;                   // VT100 : ANSI mode, false : VT52 mode
    bool        decckm;                 // cursor keys application mode
    bool        deckpam;                // keypad application mode
    bool        decom;                  // origin mode
    bool        decawm;                 // auto wrap
    bool        dectcem;                // cursor visible
    bool        decscnm;                // reverse screen
    bool        irm;                    // insert mode
    bool        lnm;                    // LF also does CR
    bool        vt52graph;              // VT52 graphics mode (ESC F / ESC G)

    // parser
    int         state;
    int         par[TERM_MAXPAR];
    int         npar;
    char        priv;                   // '?' '>' ... after CSI
    char        inter;                  // intermediate character
    int         posrow;                 // VT52 ESC Y / ADM ESC =

    bool        dirty;                  // something changed : redraw
    term_reply_f reply;
    void        *reply_ctx;
} TERM_CORE;

void TermCore_Init(TERM_CORE *t, int kind, term_reply_f reply, void *ctx);
void TermCore_Reset(TERM_CORE *t);
void TermCore_Put(TERM_CORE *t, uint8_t c);         // a byte from the host
uint8_t TermCore_Glyph(uint16_t cell);              // ASCII approximation of a cell (graphics : fallback)
int TermCore_LineWidth(TERM_CORE *t, int y);        // number of columns of a line (w, w / 2 if double width)

#endif
