//
//  pty.c
//  Mvme147
//
//  Created by Olivier De Smet on 23/11/2026. & Claude
//
//  Pseudo-terminal of the host (macOS / Linux), see pty.h
//
//  Client detection without poll() (poll() does not work on character devices on macOS) :
//    read  -> EAGAIN : client present, nothing to read
//          -> data   : client present
//          -> 0 / EIO: no client (slave never opened or closed)
//    write -> EIO    : no client
//          -> EAGAIN : output buffer full (client not reading) : bytes dropped
//
//  Linux: screen sets TIOCEXCL (exclusive use) on the line it opens and does not always
//  clear it when it quits ("C-a k"). The flag belongs to the slave and survives its last
//  close while the master is open, so the next open by a non-root user fails with EBUSY
//  (the link and /dev/pts/N alike), and the master cannot clear it. When a client leaves,
//  the pty is therefore replaced by a new one and the link re-pointed (pty_renew): connect
//  through the link, the /dev/pts number changes. macOS clears the flag on the last close.
//

#ifdef __NetBSD__
#include <termios.h>
#endif

#if !defined(_WIN32)
#define _XOPEN_SOURCE 600       // posix_openpt, grantpt, unlockpt, ptsname
#define _DEFAULT_SOURCE         // glibc  : cfmakeraw
#define _DARWIN_C_SOURCE        // macOS  : cfmakeraw despite _XOPEN_SOURCE
#endif

#include "pty.h"

#include <stdio.h>
#include <string.h>

#ifdef _WIN32

bool Pty_Open(PTY *p, const char *link) {
    (void)link;
    p->fd = -1;
    p->connected = false;
    fprintf(stderr, "PTY: pseudo terminals are not available on Windows\n");
    return false;
}
void Pty_Close(PTY *p) { p->fd = -1; }
int  Pty_Write(PTY *p, const uint8_t *buf, int n) { (void)p; (void)buf; (void)n; return 0; }
int  Pty_Read(PTY *p, uint8_t *buf, int n) { (void)p; (void)buf; (void)n; return 0; }

#else

#include <stdlib.h>
#include <fcntl.h>
#include <unistd.h>
#include <termios.h>
#include <errno.h>

bool Pty_Open(PTY *p, const char *link) {
    memset(p, 0, sizeof(*p));
    p->fd = -1;
    if (link) {
        strncpy(p->link, link, sizeof(p->link) - 1);
    }

    int m = posix_openpt(O_RDWR | O_NOCTTY);
    if (m < 0) {
        perror("PTY: posix_openpt");
        return false;
    }
    if (grantpt(m) != 0 || unlockpt(m) != 0) {
        perror("PTY: grantpt/unlockpt");
        close(m);
        return false;
    }
    const char *name = ptsname(m);
    if (name == NULL) {
        perror("PTY: ptsname");
        close(m);
        return false;
    }
    strncpy(p->slave, name, sizeof(p->slave) - 1);

    // raw mode on the slave side : no CR/LF translation, no echo, no signals.
    // (the clients - screen, cu - also set their own mode when they open the line)
    int s = open(p->slave, O_RDWR | O_NOCTTY);
    if (s >= 0) {
        struct termios tio;
        if (tcgetattr(s, &tio) == 0) {
            cfmakeraw(&tio);
            tcsetattr(s, TCSANOW, &tio);
        }
        close(s);
    }

    int fl = fcntl(m, F_GETFL);
    fcntl(m, F_SETFL, fl | O_NONBLOCK);
    p->fd = m;
    p->connected = false;

    if (p->link[0]) {
        unlink(p->link);                        // old link from a previous run
        if (symlink(p->slave, p->link) != 0) {
            fprintf(stderr, "PTY: cannot create link %s -> %s : %s\n", p->link, p->slave, strerror(errno));
            p->link[0] = 0;
        }
    }
    fprintf(stderr, "PTY: %s%s%s\n", p->link[0] ? p->link : "", p->link[0] ? " -> " : "", p->slave);
    return true;
}

void Pty_Close(PTY *p) {
    if (p->fd >= 0) {
        close(p->fd);
        p->fd = -1;
    }
    if (p->link[0]) {
        unlink(p->link);
        p->link[0] = 0;
    }
    p->connected = false;
}

// Bytes written on the master side go through the INPUT processing of the slave line
// discipline. Clients such as screen leave IEXTEN (and sometimes IXON) set when they open
// the line, so the host swallows:
//   ^O (VDISCARD, macOS) : SI for curses with TERM=vt100 or screen -> stuck in line drawing
//                          (sysinst garbled), and FLUSHO then discards the keyboard input
//   ^V (VLNEXT)          : the next byte is taken literally
//   ^S / ^Q (IXON)       : output of the slave (keyboard -> guest) stopped / restarted
// Before such a byte is written, these flags are cleared through the master side
// (the termios is shared by both sides).
static void pty_raw_input(int fd) {
    struct termios t;
    if (tcgetattr(fd, &t) != 0)
        return;
    tcflag_t lflag = t.c_lflag & ~(tcflag_t)(IEXTEN | FLUSHO);
    tcflag_t iflag = t.c_iflag & ~(tcflag_t)(IXON);
    if ((lflag != t.c_lflag) || (iflag != t.c_iflag)) {
        t.c_lflag = lflag;
        t.c_iflag = iflag;
        tcsetattr(fd, TCSANOW, &t);
    }
}

static void pty_renew(PTY *p);

int Pty_Write(PTY *p, const uint8_t *buf, int n) {
    // nobody connected : the bytes are dropped (as with an unplugged terminal), otherwise
    // they would wait in the pty and be displayed when a client connects.
    // The state is updated by Pty_Read, which the caller must call regularly.
    if (p->fd < 0 || n <= 0 || !p->connected) return 0;
    for (int i = 0; i < n; i++) {
        uint8_t c = buf[i];
        if ((c == 0x0F) || (c == 0x16) || (c == 0x11) || (c == 0x13)) {   // ^O ^V ^Q ^S
            pty_raw_input(p->fd);
            break;
        }
    }
    ssize_t r = write(p->fd, buf, (size_t)n);
    if (r > 0) {
        return (int)r;
    }
    if (r < 0 && errno == EIO) {
        bool was = p->connected;
        p->connected = false;                   // nobody on the slave side
        if (was)
            pty_renew(p);                       // client gone (Linux: exclusive flag left behind)
    }
    return 0;                                   // EAGAIN : client not reading, dropped
}

// the client has left: new pty, same link (Linux only, see the top of the file)
static void pty_renew(PTY *p) {
#ifdef __linux__
    char link[sizeof(p->link)];
    memcpy(link, p->link, sizeof(link));
    close(p->fd);                               // Pty_Open removes and recreates the link
    p->fd = -1;
    if (!Pty_Open(p, link[0] ? link : NULL))
        fprintf(stderr, "PTY: cannot recreate the pseudo terminal after the client left\n");
#else
    (void)p;
#endif
}

int Pty_Read(PTY *p, uint8_t *buf, int n) {
    if (p->fd < 0 || n <= 0) return 0;
    ssize_t r = read(p->fd, buf, (size_t)n);
    if (r > 0) {
        p->connected = true;
        return (int)r;
    }
    if (r == 0 || errno == EIO) {
        bool was = p->connected;
        p->connected = false;
        if (was)
            pty_renew(p);                       // client gone (Linux: exclusive flag left behind)
    } else if (errno == EAGAIN || errno == EWOULDBLOCK) {
        p->connected = true;
    }
    return 0;
}

#endif
