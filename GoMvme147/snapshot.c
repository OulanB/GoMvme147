//
//  snapshot.c
//  Mvme147
//
//  s94 (C2): snapshot of the whole machine at an instruction boundary, and restart from it.
//
//  A snapshot is a directory:
//    state       CPU, FPU, MMU (ATC and page cache), devices, terminals: tagged sections, raw
//                copies of the structures of the emulator
//    ram         RAM and VRAM, 64 KB chunks, zlib level 1, chunks full of zeros left out
//    diskN.img   image of the disk of SCSI id N as the guest sees it (a clone of the image file
//                when the file system can do it: APFS, btrfs, XFS; otherwise a sparse copy)
//    info.txt    what it is, for the reader
//
//  Rules:
//  - The state is a memory image of this version of the emulator: a snapshot is refused if the
//    layout of the structures, the ROMs or the SCSI devices differ (sections checked before
//    anything is modified). It is a debugging tool, not an archive format.
//  - After a load the disks are private copies (MAP_PRIVATE on diskN.img): neither the user's
//    images nor the snapshot are ever written, the same snapshot can be replayed any number of
//    times. What the guest writes is lost at the end, unless another snapshot is taken.
//  - CD-ROM and tape images are not copied: the file is opened again.
//  - The network connections of the host side (slirp) are not saved: the guest keeps its
//    address, but its open TCP connections are lost.
//  - The page cache is saved with the ATC: its hits do not touch the ATC, so without it the
//    table walks, the cycles and the trace would differ after a load.
//

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <time.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <zlib.h>
#ifdef __APPLE__
#include <sys/clonefile.h>
#endif
#ifdef __linux__
#include <sys/ioctl.h>
#include <linux/fs.h>
#endif

#include "system.h"
#include "snapshot.h"

#define SNAP_VERSION    1
#define CHUNK           65536u                      // RAM chunk
#define DISK_CHUNK      (1024u * 1024u)             // disk comparison / copy
#define CHUNK_END       0xFFFFFFFFu

struct SNAP {
    SNAP_MODE   mode;
    FILE        *f;                                 // save
    BYTE        *buf;                               // check, load: whole state file
    size_t      len;
    bool        ok;
    char        err[256];
};

typedef struct {
    char        magic[8];                           // "MVMESNAP"
    DWORD       version;
    // layout of the structures copied as they are
    DWORD       szCpu, szFpu, szMmu, szIo, szDev, szTerm, szLongDouble;
    // machine
    DWORD       ramIN, ramVMEL;
    bool        fbEnabled;
    WORD        fbWidth, fbHeight;
    BYTE        fbDepth;
    BYTE        lun[8];
    DWORD       romCrc[2];
    int64_t     date;                               // host time of the snapshot
} SNAP_HEADER;

//################
//  sections
//################

static void snap_fail(SNAP *s, const char *fmt, const char *a) {
    if (s->ok) snprintf(s->err, sizeof(s->err), fmt, a);
    s->ok = false;
}

SNAP_MODE Snapshot_Mode(const SNAP *s) { return s->mode; }

static const BYTE *snap_find(const SNAP *s, const char *tag, uint64_t *size) {
    size_t p = 0;
    while (p + 16 <= s->len) {
        uint64_t n;
        memcpy(&n, s->buf + p + 8, 8);
        if (n > s->len - p - 16) return NULL;       // truncated file
        if (strncmp((const char *)s->buf + p, tag, 8) == 0) { *size = n; return s->buf + p + 16; }
        p += 16 + (size_t)n;
    }
    return NULL;
}

static bool snap_section(SNAP *s, const char *tag, void *data, size_t size, bool required) {
    if (s->mode == SNAP_SAVE) {
        char t[8] = {0};
        uint64_t n = size;
        memcpy(t, tag, strlen(tag) < 8 ? strlen(tag) : 8);
        if (fwrite(t, 1, 8, s->f) != 8 || fwrite(&n, 1, 8, s->f) != 8 || fwrite(data, 1, size, s->f) != size)
            snap_fail(s, "write error: %s", strerror(errno));
        return true;
    }
    uint64_t n = 0;
    const BYTE *p = snap_find(s, tag, &n);
    if (p == NULL) {
        if (required) snap_fail(s, "section %s missing", tag);
        return false;
    }
    if (n != size) {
        snap_fail(s, "section %s: other size (snapshot of another version)", tag);
        return false;
    }
    if (s->mode == SNAP_LOAD) memcpy(data, p, size);
    return true;
}

void Snapshot_Data(SNAP *s, const char *tag, void *data, size_t size)     { snap_section(s, tag, data, size, true); }
bool Snapshot_Optional(SNAP *s, const char *tag, void *data, size_t size) { return snap_section(s, tag, data, size, false); }

//################
//  CPU: pointers of the host replaced by indexes / offsets
//################

// host pointer of the page cache -> 0 none, 1 RAM, 2 and 3 ROM banks (high part), offset (low part)
static uint64_t host_to_ref(const BYTE *h) {
    if (h == NULL) return 0;
    if (System.ram && h >= System.ram && h < System.ram + System.fbEnd)
        return (1ull << 40) | (uint64_t)(h - System.ram);
    for (int b = 0; b < 2; b++)
        if (System.rom[b] && h >= System.rom[b] && h < System.rom[b] + ROM_BANK_SIZE)
            return ((uint64_t)(2 + b) << 40) | (uint64_t)(h - System.rom[b]);
    return 0;
}
static BYTE *ref_to_host(uint64_t r) {
    uint64_t off = r & 0xFFFFFFFFFFull;
    switch (r >> 40) {
        case 1:  return (System.ram && off < System.fbEnd) ? System.ram + off : NULL;
        case 2:
        case 3:  return (System.rom[(r >> 40) - 2] && off < ROM_BANK_SIZE) ? System.rom[(r >> 40) - 2] + off : NULL;
        default: return NULL;
    }
}

typedef struct {
    DWORD       ope, opf, opp;                      // index in the tables, ~0: none, ~1: opx
    DWORD       code;                               // index in Mmu.rd, ~0: none
    uint64_t    rd[PC30_ENTRIES], wr[PC30_ENTRIES];
} CPU_REFS;

static void cache_save(CPU30_MMU *m, PC30Entry *tab, uint64_t *ref) {
    for (int i = 0; i < PC30_ENTRIES; i++) {
        ref[i] = (tab[i].gen == m->gen) ? host_to_ref(tab[i].host) : 0;
        if (ref[i] == 0) memset(&tab[i], 0, sizeof(tab[i]));        // stale entry: can never match again
        tab[i].host = NULL;
    }
}
static void cache_load(PC30Entry *tab, const uint64_t *ref) {
    for (int i = 0; i < PC30_ENTRIES; i++) {
        tab[i].host = ref_to_host(ref[i]);
        if (tab[i].host == NULL) memset(&tab[i], 0, sizeof(tab[i]));
    }
}

static void snap_cpu(SNAP *s, int i, CPU30 *live) {
    char tag[12], tagRef[12];
    snprintf(tag, sizeof(tag), "CPU%d", i);
    snprintf(tagRef, sizeof(tagRef), "CPU%dREF", i);
    CPU30    *c = malloc(sizeof(*c));
    CPU_REFS *r = calloc(1, sizeof(*r));
    if (c == NULL || r == NULL) { snap_fail(s, "%s", "no memory"); free(c); free(r); return; }
    memcpy(c, live, sizeof(*c));
    if (s->mode == SNAP_SAVE) {
        const OP *o = c->Cpu.ope;
        r->ope  = (o >= __ops && o < __ops + 65536) ? (DWORD)(o - __ops) : (o == &live->Cpu.opx) ? ~1u : ~0u;
        r->opf  = (c->Cpu.opf >= __opsf_0 && c->Cpu.opf < __opsf_0 + 65536) ? (DWORD)(c->Cpu.opf - __opsf_0) : ~0u;
        r->opp  = (c->Cpu.opp >= __opsp_0 && c->Cpu.opp < __opsp_0 + 65536) ? (DWORD)(c->Cpu.opp - __opsp_0) : ~0u;
        r->code = c->Mmu.code ? (DWORD)(c->Mmu.code - live->Mmu.rd) : ~0u;
        c->Cpu.ope = NULL; c->Cpu.opf = NULL; c->Cpu.opp = NULL; c->Mmu.code = NULL;
        c->Cpu.opx.op = NULL; c->Cpu.opx.gop = NULL;
        cache_save(&c->Mmu, c->Mmu.rd, r->rd);
        cache_save(&c->Mmu, c->Mmu.wr, r->wr);
    }
    Snapshot_Data(s, tag, c, sizeof(*c));
    Snapshot_Data(s, tagRef, r, sizeof(*r));
    if (s->mode == SNAP_LOAD) {
        c->Cpu.ope = (r->ope == ~1u) ? &live->Cpu.opx : (r->ope < 65536) ? &__ops[r->ope] : NULL;
        c->Cpu.opf = (r->opf < 65536) ? &__opsf_0[r->opf] : NULL;
        c->Cpu.opp = (r->opp < 65536) ? &__opsp_0[r->opp] : NULL;
        cache_load(c->Mmu.rd, r->rd);
        cache_load(c->Mmu.wr, r->wr);
        c->Mmu.code = (r->code < PC30_ENTRIES) ? &live->Mmu.rd[r->code] : NULL;
        memcpy(live, c, sizeof(*c));
    }
    free(c);
    free(r);
}

//################
//  devices
//################

static void snap_io(SNAP *s) {
    IO *live = &System.Io;
    IO *io = malloc(sizeof(*io));
    if (io == NULL) { snap_fail(s, "%s", "no memory"); return; }
    memcpy(io, live, sizeof(*io));
    if (s->mode == SNAP_SAVE) {                     // nothing of the host in the file
        for (int i = 0; i < 2; i++) io->Serial1.r[i].terminal = io->Serial2.r[i].terminal = NULL;
        for (int i = 0; i < 8; i++) {
            SCSI_DEV *d = &io->Scsi.bus.dev[i];
            d->disc.disk = NULL; d->tape.buffer = NULL; d->load = d->save = d->eject = NULL;
            d->bus = NULL; d->scsi_ctrl_changed = NULL; d->scsi_dev_doFSA = NULL;
        }
    }
    Snapshot_Data(s, "IO", io, sizeof(*io));
    if (s->mode == SNAP_LOAD) {
        for (int i = 0; i < 2; i++) {
            io->Serial1.r[i].terminal = live->Serial1.r[i].terminal;
            io->Serial2.r[i].terminal = live->Serial2.r[i].terminal;
        }
        for (int i = 0; i < 8; i++) {
            SCSI_DEV *d = &io->Scsi.bus.dev[i], *l = &live->Scsi.bus.dev[i];
            // image: what was opened by the caller (snap_media), with the position of the snapshot
            d->disc.disk = l->disc.disk; d->disc.hsize = l->disc.hsize; d->disc.fd = l->disc.fd;
            d->disc.mmapUsed = l->disc.mmapUsed;
            memcpy(d->disc.snapFile, l->disc.snapFile, sizeof(d->disc.snapFile));
            d->tape.fd = l->tape.fd; d->tape.buffer = l->tape.buffer;
            if (!l->tape.loaded) d->tape.loaded = false;
            d->load = l->load; d->save = l->save; d->eject = l->eject;
            d->bus = l->bus; d->scsi_ctrl_changed = l->scsi_ctrl_changed; d->scsi_dev_doFSA = l->scsi_dev_doFSA;
        }
        memcpy(live, io, sizeof(*io));
    }
    free(io);
    for (int i = 1; i < 8; i++) {                   // tape: data buffer
        SCSI_DEV *d = &live->Scsi.bus.dev[i];
        if (System.Io.Scsi.bus.dev_count > i && d->id >= 0 && d->kind == 2 && d->tape.buffer) {
            char tag[8];
            snprintf(tag, sizeof(tag), "TAPE%d", i);
            Snapshot_Data(s, tag, d->tape.buffer, TAPE_BUF_SIZE);
        }
    }
}

static void snap_terminal(SNAP *s, const char *tag, TERMINAL *t) {
    struct { TERM_CORE core; uint64_t next; uint8_t in[TERM_INPUT_SIZE]; int head, count; } *b = calloc(1, sizeof(*b));
    if (b == NULL) { snap_fail(s, "%s", "no memory"); return; }
    SDL_LockMutex(t->lock);
    b->core = t->core;
    b->core.reply = NULL; b->core.reply_ctx = NULL;
    b->next = t->pty_next_read;
    memcpy(b->in, t->in_buf, sizeof(b->in));
    b->head = t->in_head; b->count = t->in_count;
    Snapshot_Data(s, tag, b, sizeof(*b));
    if (s->mode == SNAP_LOAD) {
        b->core.reply = t->core.reply; b->core.reply_ctx = t->core.reply_ctx;
        t->core = b->core;
        t->core.dirty = true;
        t->redraw = true;
        t->pty_next_read = b->next;
        memcpy(t->in_buf, b->in, sizeof(b->in));
        t->in_head = b->head; t->in_count = b->count;
    }
    SDL_UnlockMutex(t->lock);
    free(b);
}

static void snap_scalars(SNAP *s) {
    struct {
        uint64_t cycles, instructions, stop_cycles, freq_eff;
        DWORD freq, serial_baud;
        long long rtcFixedDate;
        int rtcBase;
        BYTE is68881, is68882;
        bool linuxRunning, puTest, sysreset_req, ctrlH_del;
    } v;
    memset(&v, 0, sizeof(v));
    v.cycles = System.cycles; v.instructions = System.instructions; v.stop_cycles = System.stop_cycles;
    v.freq_eff = System.freq_eff; v.freq = System.freq; v.serial_baud = System.serial_baud;
    v.rtcFixedDate = System.rtcFixedDate; v.rtcBase = System.rtcBase;
    v.is68881 = System.is68881; v.is68882 = System.is68882;
    v.linuxRunning = System.linuxRunning; v.puTest = System.puTest;
    v.sysreset_req = System.sysreset_req; v.ctrlH_del = System.ctrlH_del;
    Snapshot_Data(s, "SYSTEM", &v, sizeof(v));
    if (s->mode != SNAP_LOAD) return;
    System.cycles = v.cycles; System.instructions = v.instructions; System.stop_cycles = v.stop_cycles;
    System.freq_eff = v.freq_eff; System.freq = v.freq; System.serial_baud = v.serial_baud;
    System.rtcFixedDate = v.rtcFixedDate; System.rtcBase = v.rtcBase;
    System.is68881 = v.is68881; System.is68882 = v.is68882;
    System.linuxRunning = v.linuxRunning; System.puTest = v.puTest;
    System.sysreset_req = v.sysreset_req; System.ctrlH_del = v.ctrlH_del;
}

// s95: controller and running secondaries, only with NCPU > 1 (nothing in the file otherwise)
static void snap_smp(SNAP *s) {
    SMP v = Smp;
    if (s->mode != SNAP_SAVE) {
        uint64_t n = 0;
        const BYTE *p = snap_find(s, "SMP", &n);
        if (p == NULL) { memset(&v, 0, sizeof(v)); v.n = 1; }
        else if (n == sizeof(v)) memcpy(&v, p, sizeof(v));
        else { snap_fail(s, "%s", "section SMP: other size (snapshot of another version)"); return; }
        if (v.n != Smp.n) { snap_fail(s, "%s", "other number of CPUs (NCPU), set it first"); return; }
    }
    if (v.n == 1) return;
    Snapshot_Data(s, "SMP", &v, sizeof(v));
    for (int i = 1; i < v.n; i++)
        if (v.c[i].run) snap_cpu(s, i, Smp_Cpu(i));
    if (s->mode == SNAP_LOAD && s->ok) Smp = v;
}

static void snap_state(SNAP *s) {
    snap_scalars(s);
    snap_cpu(s, 0, CPU0);
    snap_smp(s);
    snap_io(s);
    snap_terminal(s, "TERMA", &System.TermA);
    snap_terminal(s, "TERMB", &System.TermB);
    snap_terminal(s, "TERMC", &System.TermC);
    snap_terminal(s, "TERMD", &System.TermD);
    Io_Snapshot(s);
    Lance_Snapshot(s);
    Serials_Snapshot(s);
    Fb_Snapshot(s);
    Net_Snapshot(s);
    Trace_Snapshot(s);
}

//################
//  RAM
//################

static bool all_zero(const BYTE *p, size_t n) {
    return n == 0 || (p[0] == 0 && memcmp(p, p + 1, n - 1) == 0);
}

static bool ram_save(const char *path, char *err, size_t errSize, uint64_t *stored) {
    FILE *f = fopen(path, "wb");
    uLong bound = compressBound(CHUNK);
    BYTE *z = malloc(bound);
    bool ok = (f != NULL) && (z != NULL);
    *stored = 0;
    for (uint64_t off = 0; ok && off < System.fbEnd; off += CHUNK) {
        DWORD n = (System.fbEnd - off < CHUNK) ? (DWORD)(System.fbEnd - off) : CHUNK;
        const BYTE *p = System.ram + off;
        if (all_zero(p, n)) continue;
        uLongf zn = bound;
        const BYTE *out = z;
        if (compress2(z, &zn, p, n, 1) != Z_OK || zn >= n) { out = p; zn = n; }     // length n: not compressed
        DWORD h[2] = { (DWORD)(off / CHUNK), (DWORD)zn };
        ok = fwrite(h, sizeof(h), 1, f) == 1 && fwrite(out, 1, zn, f) == zn;
        *stored += zn;
    }
    DWORD e[2] = { CHUNK_END, 0 };
    if (ok) ok = fwrite(e, sizeof(e), 1, f) == 1;
    if (!ok) snprintf(err, errSize, "%s: %s", path, strerror(errno));
    if (f && fclose(f) != 0 && ok) { ok = false; snprintf(err, errSize, "%s: %s", path, strerror(errno)); }
    free(z);
    return ok;
}

// apply false: the file is only read and checked
static bool ram_load(const char *path, DWORD total, bool apply, char *err, size_t errSize) {
    FILE *f = fopen(path, "rb");
    if (f == NULL) { snprintf(err, errSize, "%s: %s", path, strerror(errno)); return false; }
    BYTE *z = malloc(CHUNK), *u = malloc(CHUNK);
    DWORD next = 0, chunks = (DWORD)(((uint64_t)total + CHUNK - 1) / CHUNK), h[2];
    bool ok = z && u, end = false;
    while (ok && !end) {
        ok = fread(h, sizeof(h), 1, f) == 1;
        if (!ok) break;
        end = (h[0] == CHUNK_END);
        DWORD to = end ? chunks : h[0];
        if (to > chunks || to < next || (!end && to == chunks)) { ok = false; break; }
        if (apply)
            for (DWORD i = next; i < to; i++) {                         // chunks left out: zeros
                uint64_t off = (uint64_t)i * CHUNK;
                size_t n = (total - off < CHUNK) ? (size_t)(total - off) : CHUNK;
                if (!all_zero(System.ram + off, n)) memset(System.ram + off, 0, n);
            }
        if (end) break;
        uint64_t off = (uint64_t)to * CHUNK;
        DWORD n = (total - off < CHUNK) ? (DWORD)(total - off) : CHUNK;
        ok = h[1] > 0 && h[1] <= n && fread(z, 1, h[1], f) == h[1];
        if (ok && h[1] < n) {
            uLongf un = CHUNK;
            ok = uncompress(u, &un, z, h[1]) == Z_OK && un == n;
        }
        if (ok && apply) memcpy(System.ram + off, (h[1] < n) ? u : z, n);
        next = to + 1;
    }
    if (!ok) snprintf(err, errSize, "%s: damaged file", path);
    free(z);
    free(u);
    fclose(f);
    return ok;
}

//################
//  disks
//################

static bool clone_file(const char *src, const char *dst) {
#if defined(__APPLE__)
    return clonefile(src, dst, 0) == 0;
#elif defined(__linux__) && defined(FICLONE)
    int in = open(src, O_RDONLY);
    if (in < 0) return false;
    int out = open(dst, O_WRONLY | O_CREAT | O_EXCL, 0666);
    bool ok = (out >= 0) && ioctl(out, FICLONE, in) == 0;
    if (out >= 0) { close(out); if (!ok) unlink(dst); }
    close(in);
    return ok;
#else
    (void)src; (void)dst;
    return false;
#endif
}

// image of the disk as the guest sees it: clone of the file it comes from, then the blocks that
// differ (RAM copy or private mapping); without clone, the blocks that are not zero
static bool disk_save(const SCSI_DISC *d, const char *dst, char *err, size_t errSize) {
    char xname[1024], tmp[1100];
    const char *src = d->snapFile[0] ? d->snapFile : expandPathOr(d->name, xname);
    snprintf(tmp, sizeof(tmp), "%.1090s.tmp", dst);
    unlink(tmp);
    if (d->mmapUsed && !d->snapFile[0] && msync(d->disk, d->hsize, MS_SYNC) != 0) {
        snprintf(err, errSize, "msync %s: %s", d->name, strerror(errno));
        return false;
    }
    struct stat st;
    bool cloned = stat(src, &st) == 0 && (uint64_t)st.st_size == (uint64_t)d->hsize && clone_file(src, tmp);
    bool same = cloned && d->mmapUsed && !d->snapFile[0];           // shared mapping: identical to the file
    int fd = open(tmp, O_RDWR | O_CREAT, 0666);
    BYTE *b = malloc(DISK_CHUNK);
    bool ok = fd >= 0 && b != NULL && fchmod(fd, 0644) == 0;
    if (ok && !cloned) ok = ftruncate(fd, (off_t)d->hsize) == 0;    // sparse
    for (size_t off = 0; ok && !same && off < d->hsize; off += DISK_CHUNK) {
        size_t n = (d->hsize - off < DISK_CHUNK) ? d->hsize - off : DISK_CHUNK;
        const BYTE *p = d->disk + off;
        if (cloned) {
            if (pread(fd, b, n, (off_t)off) == (ssize_t)n && memcmp(b, p, n) == 0) continue;
        } else if (all_zero(p, n))
            continue;
        ok = pwrite(fd, p, n, (off_t)off) == (ssize_t)n;
    }
    if (fd >= 0 && close(fd) != 0) ok = false;
    if (ok) ok = rename(tmp, dst) == 0;
    if (!ok) { snprintf(err, errSize, "%s: %s", dst, strerror(errno)); unlink(tmp); }
    free(b);
    return ok;
}

static BYTE *disk_map(const char *path, size_t want, char *err, size_t errSize) {
    struct stat st;
    BYTE *p = MAP_FAILED;
    int fd = open(path, O_RDONLY);
    if (fd < 0 || fstat(fd, &st) != 0)
        snprintf(err, errSize, "%s: %s", path, strerror(errno));
    else if ((size_t)st.st_size != want)
        snprintf(err, errSize, "%s: unexpected size", path);
    else {
        p = mmap(NULL, want, PROT_READ | PROT_WRITE, MAP_PRIVATE, fd, 0);
        if (p == MAP_FAILED) snprintf(err, errSize, "mmap %s: %s", path, strerror(errno));
    }
    if (fd >= 0) close(fd);
    return (p == MAP_FAILED) ? NULL : p;
}

//################
//  save / load
//################

static bool snap_path(const char *name, char *dir, size_t size) {
    char x[1024];
    if (name == NULL || name[0] == 0) return false;
    if (strchr(name, '/') || name[0] == '~')
        snprintf(dir, size, "%s", expandPathOr(name, x));
    else
        snprintf(dir, size, "%s/%s", expandPathOr("~/MVME/Snapshots", x), name);
    return true;
}

static bool make_dirs(const char *dir) {
    char p[1024];
    snprintf(p, sizeof(p), "%s", dir);
    for (char *q = p + 1; *q; q++)
        if (*q == '/') { *q = 0; mkdir(p, 0777); *q = '/'; }
    struct stat st;
    return (mkdir(p, 0777) == 0 || errno == EEXIST) && stat(p, &st) == 0 && S_ISDIR(st.st_mode);
}

static void fill_header(SNAP_HEADER *h) {
    memset(h, 0, sizeof(*h));
    memcpy(h->magic, "MVMESNAP", 8);
    h->version = SNAP_VERSION;
    h->szCpu = sizeof(MC680x0); h->szFpu = sizeof(MC68881); h->szMmu = sizeof(CPU30_MMU);
    h->szIo = sizeof(IO); h->szDev = sizeof(SCSI_DEV); h->szTerm = sizeof(TERM_CORE);
    h->szLongDouble = sizeof(long double);
    h->ramIN = System.size_ramIN; h->ramVMEL = System.size_ramVMEL;
    h->fbEnabled = System.fbEnabled;
    h->fbWidth = System.fbWidth; h->fbHeight = System.fbHeight; h->fbDepth = System.fbDepth;
    for (int i = 0; i < 7; i++) h->lun[i] = System.Io.ScsiLun[i];
    for (int b = 0; b < 2; b++)
        h->romCrc[b] = System.rom[b] ? (DWORD)crc32(0, System.rom[b], ROM_BANK_SIZE) : 0;
    h->date = (int64_t)time(NULL);
}

static bool loaded_disk(const SCSI_DEV *d) { return d->id >= 0 && d->kind == 0 && d->disc.disk != NULL && d->disc.hsize != 0; }

bool Snapshot_Save(const char *name, char *msg, size_t msgSize) {
    char dir[1024], path[1100], tmp[1100], err[1400] = "";
    if (!snap_path(name, dir, sizeof(dir))) { snprintf(msg, msgSize, "snapshot: no name"); return false; }
    if (!make_dirs(dir)) { snprintf(msg, msgSize, "snapshot: %s: %s", dir, strerror(errno)); return false; }
    uint64_t t0 = SDL_GetTicks(), stored = 0;
    SCSI_BUS *bus = &System.Io.Scsi.bus;

    // the state file is removed first and written last: without it the directory is not a snapshot
    snprintf(path, sizeof(path), "%s/state", dir);
    unlink(path);
    snprintf(tmp, sizeof(tmp), "%s/ram", dir);
    bool ok = ram_save(tmp, err, sizeof(err), &stored);
    for (int i = 1; ok && i < bus->dev_count; i++)
        if (loaded_disk(&bus->dev[i])) {
            snprintf(tmp, sizeof(tmp), "%s/disk%d.img", dir, bus->dev[i].id);
            ok = disk_save(&bus->dev[i].disc, tmp, err, sizeof(err));
        }
    if (ok) {
        SNAP s = { .mode = SNAP_SAVE, .ok = true };
        SNAP_HEADER h;
        fill_header(&h);
        snprintf(tmp, sizeof(tmp), "%s/state.tmp", dir);
        s.f = fopen(tmp, "wb");
        if (s.f == NULL) snap_fail(&s, "state: %s", strerror(errno));
        else {
            Snapshot_Data(&s, "HEADER", &h, sizeof(h));
            snap_state(&s);
            if (fclose(s.f) != 0) snap_fail(&s, "state: %s", strerror(errno));
            if (s.ok && rename(tmp, path) != 0) snap_fail(&s, "state: %s", strerror(errno));
        }
        ok = s.ok;
        if (!ok) snprintf(err, sizeof(err), "%s", s.err);
    }
    if (!ok) { snprintf(msg, msgSize, "snapshot not saved: %s", err); return false; }

    snprintf(tmp, sizeof(tmp), "%s/info.txt", dir);
    FILE *f = fopen(tmp, "w");
    if (f) {
        time_t now = time(NULL);
        char d[64];
        strftime(d, sizeof(d), "%Y-%m-%d %H:%M:%S", localtime(&now));
        fprintf(f, "GoMvme147 snapshot, %s\nconfiguration: %s\nRAM: %u KB on board, %u KB VME\n", d,
                System.configName ? System.configName : "-", System.size_ramIN / 1024, System.size_ramVMEL / 1024);
        fprintf(f, "PC %08X SR %04X, %llu cycles, %llu instructions\n", CPU0->Cpu.PC, CPU0->Cpu.SR.sr,
                (unsigned long long)System.cycles, (unsigned long long)System.instructions);
        fprintf(f, "SCSI: %s\n", System.Io.Scsi.active ? "command in progress" : "idle");
        for (int i = 1; i < bus->dev_count; i++) {
            const SCSI_DEV *v = &bus->dev[i];
            if (loaded_disk(v)) fprintf(f, "SCSI %d: disk, copied from %s\n", v->id, v->disc.name);
            else if (v->id >= 0 && v->kind == 1 && v->disc.disk) fprintf(f, "SCSI %d: CD-ROM, not copied: %s\n", v->id, v->disc.name);
            else if (v->id >= 0 && v->kind == 2 && v->tape.loaded) fprintf(f, "SCSI %d: tape, not copied: %s\n", v->id, v->tape.name);
        }
        fclose(f);
    }
    snprintf(msg, msgSize, "snapshot saved: %s (RAM %.1f MB, %.1f s)", dir, stored / 1048576.0, (SDL_GetTicks() - t0) / 1000.0);
    fprintf(stderr, "%s\n", msg);
    return true;
}

bool Snapshot_Load(const char *name, char *msg, size_t msgSize) {
    char dir[1024], path[1100], err[1400] = "";
    if (!snap_path(name, dir, sizeof(dir))) { snprintf(msg, msgSize, "snapshot: no name"); return false; }
    uint64_t t0 = SDL_GetTicks();
    SNAP s = { .mode = SNAP_CHECK, .ok = true };
    SNAP_HEADER h, me;
    SCSI_BUS *bus = &System.Io.Scsi.bus;
    BYTE *map[8] = { NULL };
    IO *io = NULL;                                  // devices of the snapshot (names and sizes of the images)
    bool ok = false;

    // 1. everything is read and checked, nothing is modified
    snprintf(path, sizeof(path), "%s/state", dir);
    FILE *f = fopen(path, "rb");
    struct stat st;
    if (f == NULL || fstat(fileno(f), &st) != 0) { snprintf(err, sizeof(err), "%s: %s", path, strerror(errno)); goto done; }
    s.len = (size_t)st.st_size;
    s.buf = malloc(s.len ? s.len : 1);
    if (s.buf == NULL || fread(s.buf, 1, s.len, f) != s.len) { snprintf(err, sizeof(err), "%s: read error", path); goto done; }
    s.mode = SNAP_LOAD;
    memset(&h, 0, sizeof(h));
    Snapshot_Data(&s, "HEADER", &h, sizeof(h));
    s.mode = SNAP_CHECK;
    if (!s.ok || memcmp(h.magic, "MVMESNAP", 8) != 0) { snprintf(err, sizeof(err), "%s: not a snapshot of this version", path); goto done; }
    fill_header(&me);
    if (h.version != me.version || memcmp(&h.szCpu, &me.szCpu, offsetof(SNAP_HEADER, ramIN) - offsetof(SNAP_HEADER, szCpu)) != 0) {
        snprintf(err, sizeof(err), "made by another version of the emulator"); goto done;
    }
    if (memcmp(h.romCrc, me.romCrc, sizeof(h.romCrc)) != 0) { snprintf(err, sizeof(err), "other ROMs (ROM_BANK1 / ROM_BANK2)"); goto done; }
    if (memcmp(h.lun, me.lun, sizeof(h.lun)) != 0) { snprintf(err, sizeof(err), "other SCSI devices (SCSIBUS)"); goto done; }
    snap_state(&s);
    if (!s.ok) { snprintf(err, sizeof(err), "%s", s.err); goto done; }
    uint64_t n;
    io = malloc(sizeof(*io));
    if (io == NULL) { snprintf(err, sizeof(err), "no memory"); goto done; }
    memcpy(io, snap_find(&s, "IO", &n), sizeof(*io));
    if (io->Scsi.bus.dev_count != bus->dev_count) { snprintf(err, sizeof(err), "other SCSI devices"); goto done; }
    for (int i = 1; i < bus->dev_count; i++) {
        const SCSI_DEV *d = &io->Scsi.bus.dev[i];
        if (d->id < 0 || d->kind != 0 || d->disc.hsize == 0) continue;
        snprintf(path, sizeof(path), "%s/disk%d.img", dir, d->id);
        map[i] = disk_map(path, d->disc.hsize, err, sizeof(err));
        if (map[i] == NULL) goto done;
    }
    if (h.ramIN != me.ramIN || h.ramVMEL != me.ramVMEL || h.fbEnabled != me.fbEnabled || h.fbWidth != me.fbWidth ||
        h.fbHeight != me.fbHeight || h.fbDepth != me.fbDepth) {
        snprintf(err, sizeof(err), "other memory or framebuffer size (%u + %u KB, framebuffer %s %ux%ux%u): set it first",
                 h.ramIN / 1024, h.ramVMEL / 1024, h.fbEnabled ? "on" : "off", h.fbWidth, h.fbHeight, h.fbDepth);
        goto done;
    }
    snprintf(path, sizeof(path), "%s/ram", dir);
    if (!ram_load(path, System.fbEnd, false, err, sizeof(err))) goto done;

    // 2. media: private mapping of the copies; CD-ROM and tape files opened again if needed
    for (int i = 1; i < bus->dev_count; i++) {
        SCSI_DEV *l = &bus->dev[i];
        const SCSI_DEV *d = &io->Scsi.bus.dev[i];
        if (l->id < 0) continue;
        if (l->kind == 0) {
            if (l->disc.disk) scsi_disk_eject(&l->disc);
            if (map[i]) {
                l->disc.disk = map[i]; l->disc.hsize = d->disc.hsize; l->disc.mmapUsed = true;
                snprintf(l->disc.snapFile, sizeof(l->disc.snapFile), "%.980s/disk%d.img", dir, d->id);
                map[i] = NULL;
            }
        } else if (l->kind == 1) {
            bool want = d->disc.hsize != 0;
            if (l->disc.disk && (!want || strcmp(l->disc.name, d->disc.name) != 0)) scsi_cdrom_eject(&l->disc);
            if (want && l->disc.disk == NULL && (!scsi_cdrom_load(&l->disc, d->disc.name, true) || l->disc.hsize != d->disc.hsize)) {
                fprintf(stderr, "snapshot: CD-ROM %s not available, drive empty\n", d->disc.name);
                if (l->disc.disk) scsi_cdrom_eject(&l->disc);
            }
        } else if (l->kind == 2) {
            if (l->tape.loaded && (!d->tape.loaded || strcmp(l->tape.name, d->tape.name) != 0)) scsi_tape_eject(&l->tape);
            if (d->tape.loaded && !l->tape.loaded && !scsi_tape_load(&l->tape, d->tape.name, d->tape.write_protect))
                fprintf(stderr, "snapshot: tape %s not available, drive empty\n", d->tape.name);
        }
    }

    // 3. RAM and state
    ok = ram_load(path, System.fbEnd, true, err, sizeof(err));
    s.mode = SNAP_LOAD;
    snap_state(&s);
    if (!s.ok) { ok = false; snprintf(err, sizeof(err), "%s", s.err); }
    for (int i = 0; i < Smp.n; i++) Mem30_WatchUpdate(Smp_Cpu(i));     // watchpoints of this session, not of the snapshot
    Fb_FullDirty = 1;
    Fb_Dirty = 1;
done:
    if (f) fclose(f);
    for (int i = 0; i < 8; i++) if (map[i]) munmap(map[i], io->Scsi.bus.dev[i].disc.hsize);
    free(io);
    free(s.buf);
    if (ok) snprintf(msg, msgSize, "snapshot loaded: %s (%.1f s), disks private: changes are not kept", dir, (SDL_GetTicks() - t0) / 1000.0);
    else    snprintf(msg, msgSize, "snapshot not loaded: %s", err);
    fprintf(stderr, "%s\n", msg);
    return ok;
}
