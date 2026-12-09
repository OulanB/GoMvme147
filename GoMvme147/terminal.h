//
//  terminal.h
//  Mvme147
//
//  Created by Olivier De Smet on 13/08/2026. & Claude
//
//  SDL front end of the terminal : drawing and keyboard. The emulation itself is in term_core.c
//  kind : TERM_VT100 (1, ANSI), TERM_ADM (2, the original CP/M terminal), TERM_VT52 (3)
//

#ifndef TERMINAL_H
#define TERMINAL_H

#include "term_core.h"
#include "pty.h"

typedef struct SERIAL;

#define TERM_CELL_W     10              // size of a character on the texture
#define TERM_CELL_H     24
#define TERM_BORDER     2

#define TERM_INPUT_SIZE 1024            // input queue (bytes towards the serial channel)

typedef struct {
    int kind;                           // TERM_VT100, TERM_ADM, TERM_VT52
    int ticks;                          // cursor blink

    TERM_CORE core;                     // screen and parser

    FILE *fd;                           // dump of the received bytes (console only, DUMP_CONSOLE)
    char dumpName[1024];                // file of that dump ("" = none)

    SDL_Renderer *renderer;

    SDL_Texture *char_texture;          // texture for charmap
    SDL_Texture *char_textureI;         // texture for inverse charmap

    SDL_Texture *textureTerm;           // texture for graphics (1320 x 600 : up to 132 x 25 characters)

    bool redraw;
    
    struct SERIAL *serial;
    int channel;
    
    bool isSDL;                         // drawn in an SDL window, keyboard from SDL
    bool isPseudo;                      // connected to a pseudo terminal of the host
    char ptty[256];                     // stable link to the pty (ex. /Users/olivier/Mvme/tty147_A)
    PTY pty;
    uint64_t pty_next_read;             // System.cycles of the next read of the pty

    SDL_Mutex *lock;                    // screen + input queue : shared by the emulation thread
                                        // (Terminal_Send, Terminal_GetInput) and the main thread
                                        // (Terminal_Draw, keyboard). SDL mutexes are recursive.
    uint8_t in_buf[TERM_INPUT_SIZE];    // input queue : SDL keyboard + pty client
    int in_head;
    int in_count;
} TERMINAL;

void Terminal_Init(TERMINAL *ptr, int kind, SDL_Texture *texture, SDL_Renderer *renderer, int serial, int channel); // ,
//                   bool isSDL, bool isPseudo, const char *ptty);
void Terminal_Close(TERMINAL *self);
// change SDL / pty / pty link while running (main thread, emulation paused) : the pty is
// closed or opened only if needed, the SDL textures are created on first use
void Terminal_Reconfigure(TERMINAL *self, bool isSDL, bool isPseudo, const char *ptty);

void Terminal_Reset(TERMINAL *self);
void Terminal_SetDump(TERMINAL *self, const char *path);    // console dump file ("" = none), emulation paused

void Terminal_Draw(TERMINAL *self);

void Terminal_Send(TERMINAL *self, char code);

void Terminal_Input(TERMINAL *self, uint8_t code);  // typed byte -> input queue
int  Terminal_GetInput(TERMINAL *self);             // next byte for the serial channel, -1 if none

int Terminal_Columns(TERMINAL *self);   // 80 or 132 : part of textureTerm to display
int Terminal_Rows(TERMINAL *self);      // 24 or 25

int Terminal_PixelWidth(TERMINAL *self);    // part of textureTerm used, in pixels
int Terminal_PixelHeight(TERMINAL *self);

void Serial_Event(int display, SDL_Event *event) ;

// glyph atlas for another window (debugger)
void Terminal_FontTextures(SDL_Renderer *renderer, SDL_Texture **normal, SDL_Texture **inverse);
SDL_FRect Terminal_GlyphSrc(unsigned char c);

#endif
