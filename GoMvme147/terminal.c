//
//  terminal.c
//  Mvme147
//
//  Created by Olivier De Smet on 13/08/2026. & Claude
//
//  SDL front end of the terminal : glyph atlas, drawing, keyboard.
//  The emulation (VT100, VT52, ADM) is in term_core.c
//

#include "system.h"
#include <math.h>
#include <string.h>

typedef struct { int x, y, w, h; } te_Rect;

#include "Roms/Term_Monaco.inl"

//
// atlas : the font of Term_Monaco.inl (512 x 512, glyphs 30 x 60) extended to 512 x 640 at init with the
// 32 glyphs of the DEC special graphics set (0x5F .. 0x7E), drawn here so that the lines join between cells
//
#define ATLAS_H2        640                 // height of the extended atlas
#define GL_W            30                  // glyph size in the atlas
#define GL_H            60
#define GFX_Y0          514                 // first row of the graphics glyphs (2 rows of 16)

static unsigned char gray[ATLAS_WIDTH * ATLAS_H2];
static te_Rect gfx_rect[32];

static void _px(int x, int y, int v) {
    if (x < 0 || y < 0 || x >= ATLAS_WIDTH || y >= ATLAS_H2) return;
    if (v > gray[y * ATLAS_WIDTH + x]) gray[y * ATLAS_WIDTH + x] = (unsigned char)v;
}

static void _rect(te_Rect g, int x, int y, int w, int h) {         // filled rectangle, clipped to the glyph
    for (int j = y; j < y + h; j++)
        for (int i = x; i < x + w; i++)
            if (i >= 0 && j >= 0 && i < GL_W && j < GL_H)
                _px(g.x + i, g.y + j, 255);
}

static void _line(te_Rect g, float x0, float y0, float x1, float y1, int th) {   // thick line
    float dx = x1 - x0, dy = y1 - y0;
    float len = sqrtf(dx * dx + dy * dy);
    int n = (int)(len * 4) + 1;
    for (int k = 0; k <= n; k++) {
        float x = x0 + dx * k / n, y = y0 + dy * k / n;
        _rect(g, (int)(x - th / 2.0f + 0.5f), (int)(y - th / 2.0f + 0.5f), th, th);
    }
}

static void _disc(te_Rect g, float cx, float cy, float r) {
    for (int j = 0; j < GL_H; j++)
        for (int i = 0; i < GL_W; i++)
            if ((i + 0.5f - cx) * (i + 0.5f - cx) + (j + 0.5f - cy) * (j + 0.5f - cy) <= r * r)
                _px(g.x + i, g.y + j, 255);
}

static void _ring(te_Rect g, float cx, float cy, float r, float th) {
    for (int j = 0; j < GL_H; j++)
        for (int i = 0; i < GL_W; i++) {
            float d = sqrtf((i + 0.5f - cx) * (i + 0.5f - cx) + (j + 0.5f - cy) * (j + 0.5f - cy));
            if (d <= r && d >= r - th)
                _px(g.x + i, g.y + j, 255);
        }
}

static void _letter(te_Rect g, char c, int x, int y, int w, int h) {  // font glyph scaled into (x, y, w, h)
    te_Rect s = atlas[ATLAS_FONT + c];
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++) {
            int sx = s.x + i * s.w / w, sy = s.y + j * s.h / h;
            _px(g.x + x + i, g.y + y + j, atlas_texture[sy * ATLAS_WIDTH + sx]);
        }
}

#define LT  4                               // thickness of the box lines
#define CX  (GL_W / 2)
#define CY  (GL_H / 2)

static void _box(te_Rect g, bool left, bool right, bool up, bool down) {
    if (left)  _rect(g, 0, CY - LT / 2, CX + LT / 2, LT);
    if (right) _rect(g, CX - LT / 2, CY - LT / 2, GL_W, LT);
    if (up)    _rect(g, CX - LT / 2, 0, LT, CY + LT / 2);
    if (down)  _rect(g, CX - LT / 2, CY - LT / 2, LT, GL_H);
}

static void _scan(te_Rect g, int k) {       // horizontal scan line k (1 .. 9)
    int y = 2 + (k - 1) * (GL_H - 4) / 8;
    _rect(g, 0, y - LT / 2, GL_W, LT);
}

static void _Make_Graphics(void) {
    for (int i = 0; i < 32; i++) {
        te_Rect g = { 1 + (i % 16) * (GL_W + 1), GFX_Y0 + (i / 16) * (GL_H + 2), GL_W, GL_H };
        gfx_rect[i] = g;
        switch (0x5F + i) {
            case '_': break;                                                // blank
            case '`':                                                       // diamond
                for (int j = 0; j < GL_H; j++)
                    for (int x = 0; x < GL_W; x++)
                        if (fabsf(x + 0.5f - CX) / 11.0f + fabsf(j + 0.5f - CY) / 16.0f <= 1.0f)
                            _px(g.x + x, g.y + j, 255);
                break;
            case 'a':                                                       // checker board
                for (int j = 0; j < GL_H; j++)
                    for (int x = 0; x < GL_W; x++)
                        if (((x / 3) + (j / 5)) & 1)
                            _px(g.x + x, g.y + j, 255);
                break;
            case 'b': _letter(g, 'H', 1, 2, 14, 28); _letter(g, 'T', 15, 28, 14, 28); break;   // HT
            case 'c': _letter(g, 'F', 1, 2, 14, 28); _letter(g, 'F', 15, 28, 14, 28); break;   // FF
            case 'd': _letter(g, 'C', 1, 2, 14, 28); _letter(g, 'R', 15, 28, 14, 28); break;   // CR
            case 'e': _letter(g, 'L', 1, 2, 14, 28); _letter(g, 'F', 15, 28, 14, 28); break;   // LF
            case 'h': _letter(g, 'N', 1, 2, 14, 28); _letter(g, 'L', 15, 28, 14, 28); break;   // NL
            case 'i': _letter(g, 'V', 1, 2, 14, 28); _letter(g, 'T', 15, 28, 14, 28); break;   // VT
            case 'f': _ring(g, CX, 15, 7, 3); break;                                         // degree
            case 'g':                                                                         // plus / minus
                _rect(g, CX - 2, 12, 4, 20); _rect(g, 5, 20, 20, 4); _rect(g, 5, 38, 20, 4);
                break;
            case 'j': _box(g, true,  false, true,  false); break;          // lower right corner
            case 'k': _box(g, true,  false, false, true);  break;          // upper right corner
            case 'l': _box(g, false, true,  false, true);  break;          // upper left corner
            case 'm': _box(g, false, true,  true,  false); break;          // lower left corner
            case 'n': _box(g, true,  true,  true,  true);  break;          // crossing
            case 'o': _scan(g, 1); break;
            case 'p': _scan(g, 3); break;
            case 'q': _box(g, true,  true,  false, false); break;          // horizontal line (scan 5)
            case 'r': _scan(g, 7); break;
            case 's': _scan(g, 9); break;
            case 't': _box(g, false, true,  true,  true);  break;          // left T
            case 'u': _box(g, true,  false, true,  true);  break;          // right T
            case 'v': _box(g, true,  true,  true,  false); break;          // bottom T
            case 'w': _box(g, true,  true,  false, true);  break;          // top T
            case 'x': _box(g, false, false, true,  true);  break;          // vertical line
            case 'y': _line(g, 23, 12, 7, 23, 3); _line(g, 7, 23, 23, 34, 3); _rect(g, 6, 41, 18, 3); break;  // <=
            case 'z': _line(g, 7, 12, 23, 23, 3); _line(g, 23, 23, 7, 34, 3); _rect(g, 6, 41, 18, 3); break;  // >=
            case '{': _rect(g, 4, 20, 22, 3); _line(g, 10, 21, 9, 43, 3); _line(g, 20, 21, 22, 43, 3); break;  // pi
            case '|': _rect(g, 5, 23, 20, 3); _rect(g, 5, 35, 20, 3); _line(g, 21, 15, 9, 44, 3); break;       // not equal
            case '}':                                                                                          // pound
                _line(g, 22, 15, 18, 11, 3); _line(g, 18, 11, 13, 13, 3); _line(g, 13, 13, 11, 20, 3);
                _line(g, 11, 20, 11, 40, 3); _line(g, 11, 40, 7, 45, 3); _rect(g, 6, 44, 19, 3);
                _rect(g, 6, 28, 13, 3);
                break;
            case '~': _disc(g, CX, CY, 3.5f); break;                       // centered dot
        }
    }
}

// textures of the extended atlas for a renderer : normal (white on black) and inverse
static void _Atlas_Textures(SDL_Renderer *renderer, SDL_Texture **normal, SDL_Texture **inverse) {
    static unsigned char pixels[ATLAS_WIDTH * ATLAS_H2 * 4];
    static bool done = false;

    if (!done) {                                    // the extended atlas is shared by all the terminals
        memcpy(gray, atlas_texture, ATLAS_WIDTH * ATLAS_HEIGHT);
        _Make_Graphics();
        done = true;
    }

    int c = 0;
    for(int i = 0; i < ATLAS_WIDTH * ATLAS_H2; i++) {
        pixels[c++] = gray[i];
        pixels[c++] = gray[i];
        pixels[c++] = gray[i];
        pixels[c++] = 255;
    }
    SDL_Surface *char_surface = SDL_CreateSurfaceFrom(ATLAS_WIDTH, ATLAS_H2, SDL_PIXELFORMAT_ARGB8888, pixels, 4 * ATLAS_WIDTH);
    *normal = SDL_CreateTextureFromSurface(renderer, char_surface);
    SDL_DestroySurface(char_surface);

    c = 0;
    for(int i = 0; i < ATLAS_WIDTH * ATLAS_H2; i++) {
        pixels[c++] = 255 - gray[i];
        pixels[c++] = 255 - gray[i];
        pixels[c++] = 255 - gray[i];
        pixels[c++] = 255;
    }
    char_surface = SDL_CreateSurfaceFrom(ATLAS_WIDTH, ATLAS_H2, SDL_PIXELFORMAT_ARGB8888, pixels, 4 * ATLAS_WIDTH);
    *inverse = SDL_CreateTextureFromSurface(renderer, char_surface);
    SDL_DestroySurface(char_surface);
}

static void _Init_Atlas(TERMINAL *self) {
    _Atlas_Textures(self->renderer, &self->char_texture, &self->char_textureI);
}

// glyph atlas for another window (debugger) : textures for its renderer, and the
// source rectangle of an ASCII character (32 .. 126, others shown as a space)
void Terminal_FontTextures(SDL_Renderer *renderer, SDL_Texture **normal, SDL_Texture **inverse) {
    _Atlas_Textures(renderer, normal, inverse);
}

SDL_FRect Terminal_GlyphSrc(unsigned char c) {
    if (c < 32 || c > 126) c = 32;
    te_Rect r = atlas[ATLAS_FONT + c];
    SDL_FRect f = { (float)r.x, (float)r.y, (float)r.w, (float)r.h };
    return f;
}

//
// source rectangle of a cell in the atlas
//
static te_Rect _Glyph_Rect(uint16_t cell) {
    uint8_t c = cell & TA_CHAR;
    if ((cell & (TA_GRAPHIC | TA_VT52)) == TA_GRAPHIC && c >= 0x5F && c <= 0x7E)
        return gfx_rect[c - 0x5F];                  // DEC special graphics
    if ((cell & (TA_GRAPHIC | TA_VT52)) == (TA_GRAPHIC | TA_VT52)) {
        switch (c) {                                // VT52 graphics : the glyphs in common
            case 'a': return gfx_rect['a' - 0x5F];  // solid rectangle (checker board here)
            case 'f': return gfx_rect['f' - 0x5F];  // degree
            case 'g': return gfx_rect['g' - 0x5F];  // plus / minus
            case 'l': case 'm': return gfx_rect['o' - 0x5F];    // scan lines 0 .. 7
            case 'n': case 'o': return gfx_rect['p' - 0x5F];
            case 'p': case 'q': return gfx_rect['q' - 0x5F];
            case 'r': return gfx_rect['r' - 0x5F];
            case 's': return gfx_rect['s' - 0x5F];
        }
        c = TermCore_Glyph(cell);                   // others : ASCII approximation
    }
    if (c < 32 || c > 126) c = 32;
    return atlas[ATLAS_FONT + c];
}

//
// colours (amber) : normal and bold
//
#define COL_R       255
#define COL_G       191
#define COL_B       0
#define BOLD_R      255
#define BOLD_G      232
#define BOLD_B      128

static void _Draw_Cell(TERMINAL *self, float x, float y, float w, float h, uint16_t cell, bool inverse, int half, bool blank) {
    te_Rect src = _Glyph_Rect(blank ? ' ' : cell);
    SDL_FRect srcSDL = { src.x, src.y, src.w, src.h };
    if (half == 1) srcSDL.h = src.h / 2;                            // double height, top half
    if (half == 2) { srcSDL.h = src.h / 2; srcSDL.y = src.y + src.h / 2; }  // bottom half
    SDL_FRect dest = { x, y, w, h };
    SDL_Texture *tex = inverse ? self->char_textureI : self->char_texture;
    if (cell & TA_BOLD)
        SDL_SetTextureColorMod(tex, BOLD_R, BOLD_G, BOLD_B);
    SDL_RenderTexture(self->renderer, tex, &srcSDL, &dest);
    if (cell & TA_BOLD)
        SDL_SetTextureColorMod(tex, COL_R, COL_G, COL_B);
    if ((cell & TA_UNDERLINE) && half != 1) {                       // underline : last but one pixel row
        if (inverse) SDL_SetRenderDrawColor(self->renderer, 0, 0, 0, 255);
        else if (cell & TA_BOLD) SDL_SetRenderDrawColor(self->renderer, BOLD_R, BOLD_G, BOLD_B, 255);
        else SDL_SetRenderDrawColor(self->renderer, COL_R, COL_G, COL_B, 255);
        SDL_FRect u = { x, y + h - 2, w, 1 };
        SDL_RenderFillRect(self->renderer, &u);
    }
}

//
// bytes sent back to the host by the terminal (answers to DA, DSR, ESC Z)
//
static void _reply(void *ctx, const char *s) {
    TERMINAL *self = (TERMINAL *)ctx;
    if (self->isPseudo)                     // the terminal of the host answers itself
        return;
    while (*s)
        Terminal_Input(self, (uint8_t)*s++);
}

//
// input queue (towards the serial channel)
//
void Terminal_Input(TERMINAL *self, uint8_t code) {
    SDL_LockMutex(self->lock);
    if (self->in_count < TERM_INPUT_SIZE) { // full : dropped
        self->in_buf[(self->in_head + self->in_count) % TERM_INPUT_SIZE] = code;
        self->in_count++;
    }
    SDL_UnlockMutex(self->lock);
}

//
// pty : read what the client typed into the input queue, at most once per ms of emulated
// time (the read also tells if a client is connected). The bytes that do not fit stay in
// the pty, the host kernel keeps them.
//
static void _pty_poll(TERMINAL *self) {
    if (!self->isPseudo)
        return;
    uint64_t now = (uint64_t)System.cycles;
    if (now < self->pty_next_read)
        return;
    uint64_t f = System_FreqEff();
    self->pty_next_read = now + f / 1000;
    int room = TERM_INPUT_SIZE - self->in_count;
    if (room <= 0)
        return;
    uint8_t buf[TERM_INPUT_SIZE];
    int n = Pty_Read(&self->pty, buf, room);
    // No ^H / DEL swap here: the host terminal already sends DEL ($7F) for the
    // backspace key. CTRLH only applies to the SDL keyboard, which sends ^H.
    for (int i = 0; i < n; i++)
        Terminal_Input(self, buf[i]);
}

int Terminal_GetInput(TERMINAL *self) {
    int c = -1;
    SDL_LockMutex(self->lock);
    if (self->in_count == 0)
        _pty_poll(self);
    if (self->in_count != 0) {
        c = self->in_buf[self->in_head];
        self->in_head = (self->in_head + 1) % TERM_INPUT_SIZE;
        self->in_count--;
    }
    SDL_UnlockMutex(self->lock);
    return c;
}

void Terminal_Init(TERMINAL *self, int kind, SDL_Texture *textureTerm, SDL_Renderer *renderer, int serial, int channel) {
//                   bool isSDL, bool isPseudo, const char *ptty) {
//    fprintf(stderr, "Term init as %d %d %s\n", isSDL ? 1 : 0, isPseudo ? 1 : 0, ptty);
    if (self->lock == NULL)
        self->lock = SDL_CreateMutex();
    self->kind = kind;
    self->textureTerm = textureTerm;
    self->renderer = renderer;

    self->serial = (serial == 1) ? &System.Io.Serial1 : &System.Io.Serial2;
    self->channel = channel & 1;

    self->in_head = self->in_count = 0;
    self->pty.fd = -1;
    self->pty_next_read = 0;
/*
    self->ptty[0] = 0;
    if (ptty) {
        strncpy(self->ptty, ptty, sizeof(self->ptty) - 1);
        fprintf(stderr, " copy -> %s %s %ld\n", ptty, self->ptty, sizeof(self->ptty) - 1);
    }
    fprintf(stderr, " -> %s\n", self->ptty);

    self->isSDL = isSDL;
    self->isPseudo = false;
*/
    if (self->isPseudo) {
        if (self->ptty[0] == 0)
            fprintf(stderr, "TERM serial %d channel %c : pseudo terminal without name\n", serial, 'A' + self->channel);
        char xlink[1024];                       // "~/..." accepted for the link
        self->isPseudo = Pty_Open(&self->pty, self->ptty[0] ? expandPathOr(self->ptty, xlink) : NULL);
    }
    if (!self->isSDL && !self->isPseudo) {      // at least one of the two
        fprintf(stderr, "TERM serial %d channel %c : neither SDL nor pty, SDL used\n", serial, 'A' + self->channel);
        self->isSDL = true;
    }

    TermCore_Init(&self->core, kind, _reply, self);

    if (self->isSDL && self->renderer) {
        _Init_Atlas(self);

        SDL_SetRenderTarget(self->renderer, self->textureTerm);

        SDL_SetTextureColorMod(self->char_texture, COL_R, COL_G, COL_B);
        SDL_SetTextureColorMod(self->char_textureI, COL_R, COL_G, COL_B);
    }

    self->fd = NULL;
    self->dumpName[0] = 0;
    if ((serial == 1) && (channel == 0))        // console: DUMP_CONSOLE line
        Terminal_SetDump(self, System.dumpConsole);

    self->redraw = true;
}

void Terminal_Draw(TERMINAL *self) {
    // copy of the screen under the lock (a few kB, ~1 us), drawn afterwards without the lock :
    // the emulation thread (Terminal_Send / Terminal_GetInput) is no longer blocked during the
    // whole SDL rendering of the terminal (main thread only, one copy is enough)
    static TERM_CORE snap;
    SDL_LockMutex(self->lock);              // the emulation thread may be writing the screen
    memcpy(&snap, &self->core, sizeof(snap));
    self->core.dirty = false;
    self->redraw = false;
    SDL_UnlockMutex(self->lock);
    TERM_CORE *t = &snap;
    bool cursor = t->dectcem && (self->ticks & 0x20);
    bool blinkoff = (self->ticks & 0x40) != 0;          // blinking characters : hidden half of the time
    float y = TERM_BORDER;
    for (int i = 0; i < t->h; i++) {
        int la = t->lattr[i];
        int n = TermCore_LineWidth(t, i);
        float cw = (la == LA_SINGLE) ? TERM_CELL_W : 2 * TERM_CELL_W;
        int half = (la == LA_DHTOP) ? 1 : (la == LA_DHBOTTOM) ? 2 : 0;
        float x = TERM_BORDER;
        for (int j = 0; j < n; j++) {
            uint16_t cell = t->screen[i][j];
            bool inverse = ((cell & TA_INVERSE) != 0) ^ t->decscnm;
            if (cursor && i == t->y && j == t->x)
                inverse = !inverse;
            _Draw_Cell(self, x, y, cw, TERM_CELL_H, cell, inverse, half, (cell & TA_BLINK) && blinkoff);
            x += cw;
        }
        if (la != LA_SINGLE && (t->w & 1)) {                 // odd width : last half cell
            SDL_FRect r = { x, y, TERM_CELL_W, TERM_CELL_H };
            if (t->decscnm) SDL_SetRenderDrawColor(self->renderer, COL_R, COL_G, COL_B, 255);
            else SDL_SetRenderDrawColor(self->renderer, 0, 0, 0, 255);
            SDL_RenderFillRect(self->renderer, &r);
        }
        y += TERM_CELL_H;
    }
    self->ticks++;
}

void Terminal_Reconfigure(TERMINAL *self, bool isSDL, bool isPseudo, const char *ptty) {
    if (!isSDL && !isPseudo)
        isSDL = true;                               // at least one of the two
    if (ptty == NULL)
        ptty = "";
    SDL_LockMutex(self->lock);
    bool linkChanged = strcmp(self->ptty, ptty) != 0;
    if (self->isPseudo && (!isPseudo || linkChanged)) {
        Pty_Close(&self->pty);                      // also removes the old link
        self->isPseudo = false;
    }
    strncpy(self->ptty, ptty, sizeof(self->ptty) - 1);
    self->ptty[sizeof(self->ptty) - 1] = 0;
    if (isPseudo && !self->isPseudo) {
        char xlink[1024];                       // "~/..." accepted for the link
        self->isPseudo = Pty_Open(&self->pty, self->ptty[0] ? expandPathOr(self->ptty, xlink) : NULL);
        self->pty_next_read = 0;
        if (!self->isPseudo)
            isSDL = true;                           // pty failed : keep the SDL side
    }
    if (isSDL && !self->isSDL && self->renderer && (self->char_texture == NULL)) {
        _Init_Atlas(self);
        SDL_SetTextureColorMod(self->char_texture, COL_R, COL_G, COL_B);
        SDL_SetTextureColorMod(self->char_textureI, COL_R, COL_G, COL_B);
    }
    if (isSDL && !self->isSDL)
        self->redraw = true;
    self->isSDL = isSDL;
    SDL_UnlockMutex(self->lock);
}

void Terminal_Close(TERMINAL *self) {
    if (self->isPseudo)
        Pty_Close(&self->pty);
    self->isPseudo = false;
    if (self->fd) {
        fclose(self->fd);
        self->fd = NULL;
    }
    if (self->lock) {                       // the emulation thread is stopped (System_StopEmu)
        SDL_DestroyMutex(self->lock);
        self->lock = NULL;
    }
}

// copy of everything the guest writes on this terminal (the console: SCC1 A) into a file,
// rewritten when opened; "" closes it. Called at start-up and with the emulation paused.
void Terminal_SetDump(TERMINAL *self, const char *path) {
    if (strcmp(path, self->dumpName) == 0)
        return;
    if (self->fd) {
        fclose(self->fd);
        self->fd = NULL;
    }
    snprintf(self->dumpName, sizeof(self->dumpName), "%s", path);
    if (path[0] == 0)
        return;
    char exp[1024];
    if (!expandPath(path, exp))
        snprintf(exp, sizeof(exp), "%s", path);
    self->fd = fopen(exp, "wt");
    if (self->fd)
        fprintf(stderr, "Console dump: %s\n", exp);
    else
        fprintf(stderr, "Console dump: cannot create %s\n", exp);
}

void Terminal_Reset(TERMINAL *self) {
    SDL_LockMutex(self->lock);
    TermCore_Reset(&self->core);
    self->redraw = true;
    SDL_UnlockMutex(self->lock);
}

int Terminal_Columns(TERMINAL *self) {
    return self->core.w;
}

int Terminal_Rows(TERMINAL *self) {
    return self->core.h;
}

int Terminal_PixelWidth(TERMINAL *self) {
    return self->core.w * TERM_CELL_W + 2 * TERM_BORDER;
}

int Terminal_PixelHeight(TERMINAL *self) {
    return self->core.h * TERM_CELL_H + 2 * TERM_BORDER;
}

void Terminal_Send(TERMINAL *self, char code) {
#ifdef TRACE_HASH
    if (self == &System.TermA)                  // s84: console, MVME_TRACE_UNTIL
        System_TraceConsole(code);
#endif
    if (self->fd) {                             // DUMP_CONSOLE
        fputc(code, self->fd);
        if (code == '\n')
            fflush(self->fd);
    }
    if (self->isPseudo) {
        uint8_t c = (uint8_t)code;
        if (!self->pty.connected)
            _pty_poll(self);                    // a client may have connected
        Pty_Write(&self->pty, &c, 1);           // nobody connected : dropped
    }
    if (self->isSDL) {
        SDL_LockMutex(self->lock);          // _reply -> Terminal_Input : recursive lock
        TermCore_Put(&self->core, (uint8_t)code);
        self->redraw = true;
        SDL_UnlockMutex(self->lock);
    }
}

//
// keyboard
//
// SDL keyboard: the Backspace key gives ^H ($08). CTRLH 1 swaps ^H and DEL, so that
// Backspace gives DEL like a host terminal (OS-9 bsp=7F, RomBug rc, NetBSD erase ^?).
static void _sendToSer(TERMINAL *term, char code) {
    if (System.ctrlH_del && (code == 8 || code == 127)) {
        code = (code == 127) ? 8 : 127;
    }
    Terminal_Input(term, (uint8_t)code);
}

static void _strToSer(TERMINAL *term, const char *str) {
    while (*str)
        Terminal_Input(term, (uint8_t)*str++);
}

static void Terminal_Get_Adm(TERMINAL *term, SDL_Event *event) {     // original CP/M terminal
    SDL_Keycode keycode = SDL_GetKeyFromScancode(event->key.scancode, event->key.mod, false);
    if (keycode < 0x100) {
        if (event->key.mod & SDL_KMOD_CTRL) {
            if (keycode >= 'A' && keycode <= '_')
                _sendToSer(term, keycode - '@');
            if (keycode >= 'a' && keycode <= 127)
                _sendToSer(term, keycode - '`');
            return;
        }
        _sendToSer(term, keycode & 0xFF);
    } else if (keycode & 0x40000000) {
        keycode &= 0xFF;
        switch (keycode) {
            case 0x3A: case 0x3B: case 0x3C: case 0x3D: case 0x3E: case 0x3F:  // F1 .. F6
            case 0x40: case 0x41: case 0x42: case 0x43: case 0x44: case 0x45:  // F7 .. F12
                break;

            case 0x4A:  _sendToSer(term, 'V' - 0x40); break;          // Ctrl V // fn-left
            case 0x4D:  _sendToSer(term, 'A' - 0x40); break;          // Ctrl A // fn-right
            case 0x4E:  _sendToSer(term, 'C' - 0x40); break;          // Ctrl C // fn-down
            case 0x4B:  _sendToSer(term, 'R' - 0x40); break;          // Ctrl R // fn-up

            case 0x4F:  _sendToSer(term, 'D' - 0x40); break;          // right : Ctrl D
            case 0x50:  _sendToSer(term, 'S' - 0x40); break;          // left  : Ctrl S
            case 0x51:  _sendToSer(term, 'X' - 0x40); break;          // down  : Ctrl X
            case 0x52:  _sendToSer(term, 'E' - 0x40); break;          // up    : Ctrl E

            case 0x62:  _sendToSer(term, '0'); break;                 // keypad
            case 0x59:  _sendToSer(term, '1'); break;
            case 0x5A:  _sendToSer(term, '2'); break;
            case 0x5B:  _sendToSer(term, '3'); break;
            case 0x5C:  _sendToSer(term, '4'); break;
            case 0x5D:  _sendToSer(term, '5'); break;
            case 0x5E:  _sendToSer(term, '6'); break;
            case 0x5F:  _sendToSer(term, '7'); break;
            case 0x60:  _sendToSer(term, '8'); break;
            case 0x61:  _sendToSer(term, '9'); break;
            case 0x63:  _sendToSer(term, '.'); break;
            case 0x54:  _sendToSer(term, '/'); break;
            case 0x55:  _sendToSer(term, '*'); break;
            case 0x56:  _sendToSer(term, '-'); break;
            case 0x57:  _sendToSer(term, '+'); break;
            case 0x58:  _sendToSer(term, 0x0A); break;                // KP Enter (as before)

            case 0xE0: case 0xE1: case 0xE2: case 0xE3:               // modifiers
            case 0xE4: case 0xE5: case 0xE6: case 0xE7:
                break;
            default:
                printf("Terminal key %d(%X) -> code %d(%X)\n", event->key.key, event->key.key, keycode, keycode);
        }
    }
}

//
// VT100 / VT52 keys
//   cursor keys   : ESC [ A (normal), ESC O A (DECCKM), ESC A (VT52)
//   F1..F4        : PF1..PF4 = ESC O P..S (VT52 : ESC P..S)
//   keypad        : digits, or application mode (DECKPAM) ESC O p..y (VT52 : ESC ? p..y)
//   F5..F12, Insert, Home, End, Pg Up, Pg Down, forward Delete : VT220 codes ESC [ n ~
//   Return        : CR (CR LF in LNM mode)
//
static void _vtCursor(TERMINAL *term, char k) {
    char s[4] = { 0x1B, 0, 0, 0 };
    if (!term->core.ansi) {
        s[1] = k;
    } else {
        s[1] = term->core.decckm ? 'O' : '[';
        s[2] = k;
    }
    _strToSer(term, s);
}

static void _vtPF(TERMINAL *term, char k) {
    char s[4] = { 0x1B, 0, 0, 0 };
    if (!term->core.ansi) {
        s[1] = k;
    } else {
        s[1] = 'O';
        s[2] = k;
    }
    _strToSer(term, s);
}

static void _vtFunc(TERMINAL *term, int n) {           // VT220 editing / function keys : ESC [ n ~ (not in VT52 mode)
    char s[8];
    if (!term->core.ansi) return;
    snprintf(s, sizeof(s), "\x1B[%d~", n);
    _strToSer(term, s);
}

static void _vtKeypad(TERMINAL *term, char normal, char app) {
    if (!term->core.deckpam) {
        if (normal == 0x0D && term->core.ansi && term->core.lnm) _strToSer(term, "\r\n");
        else _sendToSer(term, normal);
        return;
    }
    char s[4] = { 0x1B, term->core.ansi ? 'O' : '?', app, 0 };
    _strToSer(term, s);
}

static void Terminal_Get_Ansi(TERMINAL *term, SDL_Event *event) {
    SDL_Keycode keycode = SDL_GetKeyFromScancode(event->key.scancode, event->key.mod, false);
    if (keycode < 0x100) {
        if (event->key.mod & SDL_KMOD_CTRL) {
            if (keycode == ' ' || keycode == '2' || keycode == '@')
                _sendToSer(term, 0);                                  // Ctrl Space : NUL
            else if (keycode >= 'A' && keycode <= '_')
                _sendToSer(term, keycode - '@');
            else if (keycode >= 'a' && keycode <= 127)
                _sendToSer(term, keycode - '`');
            return;
        }
        switch (keycode & 0xFF) {
            case 0x0D:                                                // Return : CR, CR LF in LNM mode
                if (term->core.ansi && term->core.lnm) _strToSer(term, "\r\n");
                else _sendToSer(term, 0x0D);
                break;
            case 0x7F:                                                // forward delete (fn + delete)
                if (term->core.ansi) _strToSer(term, "\x1B[3~");
                else _sendToSer(term, 0x7F);
                break;
            default:
                _sendToSer(term, keycode & 0xFF);
                break;
        }
    } else if (keycode & 0x40000000) {
        keycode &= 0xFF;
        switch (keycode) {
            case 0x3A:  _vtPF(term, 'P'); break;                      // F1 : PF1
            case 0x3B:  _vtPF(term, 'Q'); break;                      // F2 : PF2
            case 0x3C:  _vtPF(term, 'R'); break;                      // F3 : PF3
            case 0x3D:  _vtPF(term, 'S'); break;                      // F4 : PF4
            case 0x3E:  _vtFunc(term, 15); break;                     // F5 .. F12 : VT220 codes
            case 0x3F:  _vtFunc(term, 17); break;
            case 0x40:  _vtFunc(term, 18); break;
            case 0x41:  _vtFunc(term, 19); break;
            case 0x42:  _vtFunc(term, 20); break;
            case 0x43:  _vtFunc(term, 21); break;
            case 0x44:  _vtFunc(term, 23); break;
            case 0x45:  _vtFunc(term, 24); break;

            case 0x49:  _vtFunc(term, 2); break;                      // Insert
            case 0x4A:  _vtFunc(term, 1); break;                      // Home     (VT220 Find)   // fn-left
            case 0x4D:  _vtFunc(term, 4); break;                      // End      (VT220 Select) // fn-right
            case 0x4E:  _vtFunc(term, 6); break;                      // Pg Down  // fn-down
            case 0x4B:  _vtFunc(term, 5); break;                      // Pg Up    // fn-up

            case 0x4F:  _vtCursor(term, 'C'); break;                  // right
            case 0x50:  _vtCursor(term, 'D'); break;                  // left
            case 0x51:  _vtCursor(term, 'B'); break;                  // down
            case 0x52:  _vtCursor(term, 'A'); break;                  // up

            case 0x62:  _vtKeypad(term, '0', 'p'); break;             // keypad
            case 0x59:  _vtKeypad(term, '1', 'q'); break;
            case 0x5A:  _vtKeypad(term, '2', 'r'); break;
            case 0x5B:  _vtKeypad(term, '3', 's'); break;
            case 0x5C:  _vtKeypad(term, '4', 't'); break;
            case 0x5D:  _vtKeypad(term, '5', 'u'); break;
            case 0x5E:  _vtKeypad(term, '6', 'v'); break;
            case 0x5F:  _vtKeypad(term, '7', 'w'); break;
            case 0x60:  _vtKeypad(term, '8', 'x'); break;
            case 0x61:  _vtKeypad(term, '9', 'y'); break;
            case 0x63:  _vtKeypad(term, '.', 'n'); break;
            case 0x56:  _vtKeypad(term, '-', 'm'); break;
            case 0x57:  _vtKeypad(term, ',', 'l'); break;             // KP + : the VT100 ',' key
            case 0x58:  _vtKeypad(term, 0x0D, 'M'); break;            // KP Enter
            case 0x54:  _sendToSer(term, '/'); break;
            case 0x55:  _sendToSer(term, '*'); break;

            case 0xE0: case 0xE1: case 0xE2: case 0xE3:               // modifiers
            case 0xE4: case 0xE5: case 0xE6: case 0xE7:
                break;
            default:
                printf("Terminal key %d(%X) -> code %d(%X)\n", event->key.key, event->key.key, keycode, keycode);
        }
    }
}

static void _Terminal_Get(TERMINAL *term, SDL_Event *event) {
    if (!term->isSDL)
        return;
    if (term->kind == TERM_ADM)
        Terminal_Get_Adm(term, event);
    else
        Terminal_Get_Ansi(term, event);
}

void Serial_Event(int display, SDL_Event *event) {
    switch (display) {
        case 0: _Terminal_Get(&System.TermA, event); break;     // serial 1 terminal A
        case 1: _Terminal_Get(&System.TermB, event); break;     // serial 1 terminal B
        case 2: _Terminal_Get(&System.TermC, event); break;     // serial 2 terminal C
        case 3: _Terminal_Get(&System.TermD, event); break;     // serial 2 terminal D
    }
}
