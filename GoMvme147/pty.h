//
//  pty.h
//  Mvme147
//
//  Created by Olivier De Smet on 23/11/2026. & Claude
//
//  Pseudo-terminal of the host (macOS / Linux) for a TERMINAL.
//  A stable symbolic link (for example /Users/olivier/Mvme/tty147_A) points to the
//  slave side : connect with  screen <link> , cu -l <link> , minicom -p <link> ...
//
//  Everything is non blocking and called from the emulation thread.
//

#ifndef PTY_H
#define PTY_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    int     fd;             // master side, -1 = closed
    bool    connected;      // a client has the slave open (deduced from read / write results)
    char    slave[64];      // /dev/ttysNNN or /dev/pts/N
    char    link[256];      // stable symbolic link (empty : none)
} PTY;

bool Pty_Open(PTY *p, const char *link);        // create the pty and the link
void Pty_Close(PTY *p);                         // close it and remove the link

int  Pty_Write(PTY *p, const uint8_t *buf, int n);  // bytes written (0 : nobody connected or full, dropped)
int  Pty_Read(PTY *p, uint8_t *buf, int n);         // bytes read (0 : nothing) ; updates connected, call it regularly

#endif
