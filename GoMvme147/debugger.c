//
//  debugger.c
//  Mvme147
//
//  Created by Olivier De Smet on 27/11/2026. & Claude
//
//  68030 debugger, step D1 (see debugger.h).
//
//  Window (F10 from either window): text grid drawn with the glyph atlas of the terminals,
//  in green. Panes: status, registers (CPU, MMU, FPU), disassembly (follows PC unless 'd addr'),
//  memory (follows A7 unless 'm addr'), message line, command line.
//
//  Keys in the debugger window:
//    F5 stop / go    F7 trace one instruction    F8 proceed (over BSR / JSR / TRAP / DBcc)
//    F10 close       Enter: run the command (empty line repeats t / p)
//    Up / Down: command history    PgUp / PgDn: memory pane    Esc: clear the line
//
//  Commands (147Bug style, numbers in hex, '$' or '0x' allowed, register names accepted:
//  d0-d7 a0-a7 sp pc usp isp msp vbr; '+' and '-' without spaces: pc-2, a2+d1, a6-$1C):
//    g [addr]          go (from addr)            s              stop
//    t [n]             trace n instructions      p              proceed
//    br [addr ...]     set breakpoints / list    nobr [addr]    remove one / all
//    d [addr]          disassemble from addr     m [addr [fc]]  memory dump (fc 1, 2, 5, 6)
//                      (until the next stop: the code pane then follows PC again)
//    rs reg value      set D0-D7, A0-A7, PC      help / ?       this list
//    bv [vec ...]      stop on exception vectors (number or name) / list    nobv [vec]
//    wa addr [len] [r|w|rw]   watchpoint on data accesses (logical)         nowa [addr]
//    hist [on|off]     instruction history in the code pane (recording keeps the debug loop)
//    hist save [file]  instruction history written as a text file (archiving)
//    sym [file.map | on | off | check]   load the kernel symbols of a GNU ld map file (no
//                      argument: dialog; an invalid file is refused, nothing loaded), stop /
//                      resume using them (the table stays loaded), or show the 'version'
//                      string of the running kernel (does the map match it?)
//    ln expr           symbol of an address (and address of a symbol)
//    io [pcc|vme|scc0|scc1|scsi|lance|rtc|bram]  I/O registers by name instead of the code and
//                      memory panes ("ghost" read: no side effect); io alone: back
//    mmu [atc | addr [fc] [w]]  TC, CRP, SRP, TT0/1, MMUSR decoded, and the table walk of PC
//                      (or of addr, fc 0-7, w = write access) without side effect, or the ATC
//    fpu               FPCR / FPSR decoded, FP0-FP7 raw, class and exact value (20 digits)
//    linux [go]        at the 147-Bug> prompt: kernel, bootinfo, initrd and relay
//                      written to RAM, then "G <relay>" to type at the prompt; go: jump to it now
//
//  Symbols (D4): global symbols of the "Linker script and memory map" part of the map file
//  ("0xADDR  name" lines) and the .text sections ("file.o"), used for supervisor code only
//  (user processes reuse the same addresses): branch targets and absolute operands in the
//  disassembly ("<name+$off>", "<file.o+$off>" for static functions), "name:" lines at the
//  start of functions, and names in expressions (br trap1, d fault+10).
//
//  Thread safety: registers are shown live (racy reads, display only). Memory and
//  disassembly are only read while the emulation thread is parked (Dbg_Park), because
//  the translation and the disassembler use the CPU state (fc, Dbg_Cpu->Cpu.bus). Only plain
//  memory (RAM, ROM) is read: never I/O registers (side effects).
//

#include "system.h"
#include "snapshot.h"
#include "debugger.h"
#include "mmu30.h"
#include "linux.h"

#include <string.h>
#include <stdarg.h>
#include <ctype.h>

// ----------------------------------------------------------------------------
//  Execution control (shared with the emulation thread)
// ----------------------------------------------------------------------------
enum { DBG_RUNNING, DBG_STOPPING, DBG_STOPPED, DBG_STEPPING };

#define DBG_MAX_BP      16

static struct {
    SDL_AtomicInt state;                    // DBG_*
    SDL_AtomicInt parked;                   // emulation thread sleeping in the halt state
    int     steps;                          // DBG_STEPPING: instructions left
    DWORD   skip;                           // bit per CPU: no breakpoint stop at the resume PC
    DWORD   bp[DBG_MAX_BP];
    int     nbp;                            // written with release, read with acquire
    bool    tmp_on;                         // temporary breakpoint (proceed)
    DWORD   tmp_bp;
    int     tmp_cpu;
    // s96: several CPUs
    int     cur_cpu;                        // CPU of the instruction being executed
    int     step_cpu;                       // DBG_STEPPING: CPU traced (the others run meanwhile)
    int     only;                           // CPU to which br, bv and wa apply, -1: all
    int     stop_cpu;                       // CPU of the last stop, -1: asked by the user
    char    reason[96];                     // why it stopped (written before DBG_STOPPED)
    SDL_AtomicInt stop_seq;                 // stop count (incremented after DBG_STOPPED, emulation thread only)
    // D3: stop on exception vectors
    bool    bv[256];
    int     nbv;
    DWORD   exc_seen;                       // cpu->excCount before the instruction
    DWORD   cur_pc;                         // PC of the instruction being executed
    WORD    cur_sr;                         // its SR (user / supervisor code space)
    // D3: watchpoints (logical data addresses)
    struct { DWORD addr, len; bool r, w; } wa[8];
    int     nwa;
    bool    wa_hit;                         // set by Dbg_Watch, reported by Dbg_AfterOp
    char    wa_text[64];
    bool    stop_watch;                     // last stop: watchpoint (code pane shows stop_insn first)
    DWORD   stop_insn;                      // instruction that made the watched access
    BYTE    stop_fc;                        // its code space (2 user, 6 supervisor)
    // D3: instruction history (debug loop only)
    bool    hist_on;                        // keep the debug loop to record
    struct { DWORD pc; WORD sr; BYTE cpu; } hist[256];
    uint64_t hist_n;
} dc = { .only = -1, .stop_cpu = -1 };

CPU30 *Dbg_Cpu = &System.cpu0;                // s96: CPU shown
static void show_cpu(int i) { Dbg_Cpu = Smp_Cpu(i); }

volatile bool dbg_watch_on = false;

static const char *vec_name(int v) {
    static char b[16];
    switch (v) {
        case 2:  return "bus error";
        case 3:  return "address error";
        case 4:  return "illegal instruction";
        case 5:  return "zero divide";
        case 6:  return "CHK";
        case 7:  return "TRAPcc/TRAPV";
        case 8:  return "privilege violation";
        case 9:  return "trace";
        case 10: return "line A";
        case 11: return "line F";
        case 13: return "coprocessor protocol";
        case 14: return "format error";
        case 15: return "uninitialized interrupt";
        case 24: return "spurious interrupt";
        case 56: return "MMU configuration";
        default: break;
    }
    if (v >= 25 && v <= 31) { snprintf(b, sizeof(b), "autovector %d", v - 24); return b; }
    if (v >= 32 && v <= 47) { snprintf(b, sizeof(b), "TRAP #%d", v - 32); return b; }
    if (v >= 48 && v <= 54) return "FPU exception";
    if (v >= 64) return "interrupt (user vector)";
    return "exception";
}

// cpu: the CPU that stopped, shown by the window; -1: stop asked by the user, same CPU shown
static void dbg_stopped(int cpu, const char *fmt, ...) {          // emulation thread
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(dc.reason, sizeof(dc.reason), fmt, ap);
    va_end(ap);
    if (cpu >= 0 && Smp.n > 1) {
        size_t l = strlen(dc.reason);
        snprintf(dc.reason + l, sizeof(dc.reason) - l, ", CPU %d", cpu);
    }
    dc.stop_cpu = cpu;
    dc.tmp_on = false;
    dc.stop_watch = false;
    SDL_SetAtomicInt(&dc.state, DBG_STOPPED);
    SDL_SetAtomicInt(&dc.stop_seq, SDL_GetAtomicInt(&dc.stop_seq) + 1);
}

int Dbg_SliceMode(void) {
    int s = SDL_GetAtomicInt(&dc.state);
    if (s == DBG_STOPPING) {
        dbg_stopped(-1, "stopped");
        s = DBG_STOPPED;
    }
    if (s == DBG_STOPPED)
        return DBG_SLICE_HALT;
    if ((s == DBG_STEPPING) || dc.tmp_on || (__atomic_load_n(&dc.nbp, __ATOMIC_ACQUIRE) > 0)
        || dc.nbv || dc.nwa || dc.hist_on)
        return DBG_SLICE_DEBUG;
    return DBG_SLICE_FAST;
}

void Dbg_Park(bool parked) {
    SDL_SetAtomicInt(&dc.parked, parked ? 1 : 0);
}

// s96: both hooks are called for the CPU whose turn it is (Smp_Current)
bool Dbg_BeforeOp(void) {
    const MC680x0 *c = &Smp_Current->Cpu;
    const int me = Smp_Index(Smp_Current);
    dc.cur_cpu = me;
    if (SDL_GetAtomicInt(&dc.state) == DBG_STOPPING) {
        dbg_stopped(-1, "stopped");
        return true;
    }
    dc.exc_seen = c->excCount;
    if (c->state == STOP)                   // waiting for an interrupt: PC already past the STOP
        return false;
    dc.cur_pc = c->PC;
    dc.cur_sr = c->SR.sr;
    {
        int i = (int)(dc.hist_n++ & 255);
        dc.hist[i].pc = c->PC;
        dc.hist[i].sr = c->SR.sr;
        dc.hist[i].cpu = (BYTE)me;
    }
    if (dc.skip & (1u << me)) {             // first instruction after go / trace
        dc.skip &= ~(1u << me);
        return false;
    }
    DWORD pc = c->PC;
    if (dc.tmp_on && (pc == dc.tmp_bp) && (me == dc.tmp_cpu)) {
        dbg_stopped(me, "proceed");
        return true;
    }
    if (dc.only >= 0 && me != dc.only)
        return false;
    int n = __atomic_load_n(&dc.nbp, __ATOMIC_ACQUIRE);
    for (int i = 0; i < n; i++) {
        if (dc.bp[i] == pc) {
            dbg_stopped(me, "breakpoint %08X", pc);
            return true;
        }
    }
    return false;
}

bool Dbg_AfterOp(bool wasStopped) {
    const MC680x0 *c = &Smp_Current->Cpu;
    const int me = dc.cur_cpu;
    const bool watched = (dc.only < 0 || me == dc.only);
    if (dc.wa_hit && !watched)
        dc.wa_hit = false;
    if (dc.wa_hit) {
        dc.wa_hit = false;
        dc.stop_insn = dc.cur_pc;
        dc.stop_fc = (dc.cur_sr & 0x2000) ? 6 : 2;
        if (c->excCount != dc.exc_seen) {   // the access (or the instruction) faulted
            int v = c->lastVector;
            dbg_stopped(me, "%s at PC %08X -> vector %d (%s)", dc.wa_text, dc.cur_pc, v, vec_name(v));
        } else {
            dbg_stopped(me, "%s at PC %08X", dc.wa_text, dc.cur_pc);
        }
        dc.stop_watch = true;               // after dbg_stopped (which clears it)
        return true;
    }
    if (c->excCount != dc.exc_seen && watched) {
        int v = c->lastVector;
        if (dc.bv[v]) {
            dbg_stopped(me, "vector %d (%s), instruction at %08X", v, vec_name(v), dc.cur_pc);
            return true;
        }
    }
    if (c->state == HALT) {
        dbg_stopped(me, "processor halted");
        return true;
    }
    int s = SDL_GetAtomicInt(&dc.state);
    if (s == DBG_STOPPING) {
        dbg_stopped(-1, "stopped");
        return true;
    }
    if ((s == DBG_STEPPING) && !wasStopped && me == dc.step_cpu) {  // passes in STOP do not count
        if (--dc.steps <= 0) {
            dbg_stopped(me, "trace");
            return true;
        }
    }
    return false;
}

// data access on the full path (mem30.c): first hit of the instruction recorded,
// the stop happens after the instruction (Dbg_AfterOp)
void Dbg_Watch(DWORD la, BYTE s, bool write, const BYTE *data) {
    if (dc.wa_hit) return;
    for (int i = 0; i < dc.nwa; i++) {
        if (write ? !dc.wa[i].w : !dc.wa[i].r) continue;
        if ((la < dc.wa[i].addr + dc.wa[i].len) && (dc.wa[i].addr < la + s)) {
            // the access (address, size of the instruction's access) and the watched range
            char sz = (s == 1) ? 'B' : ((s == 2) ? 'W' : 'L');
            if (write && data) {
                DWORD v = 0;
                for (int k = s - 1; k >= 0; k--) v = (v << 8) | data[k];   // data[0] = LSB
                snprintf(dc.wa_text, sizeof(dc.wa_text), "write .%c %08X = %0*X (watch %X+%X)", sz, la,
                         s * 2, v, dc.wa[i].addr, dc.wa[i].len);
            } else {
                snprintf(dc.wa_text, sizeof(dc.wa_text), "%s .%c %08X (watch %X+%X)", write ? "write" : "read",
                         sz, la, dc.wa[i].addr, dc.wa[i].len);
            }
            dc.wa_hit = true;
            return;
        }
    }
}

bool Dbg_WatchGranule(DWORD la, DWORD len) {
    for (int i = 0; i < dc.nwa; i++)
        if ((la < dc.wa[i].addr + dc.wa[i].len) && (dc.wa[i].addr < la + len))
            return true;
    return false;
}

// ----------------------------------------------------------------------------
//  Kernel symbols (main thread; the disassembler hook is only called from the main thread
//  while the emulation is parked, or from debug messages of the emulation thread, which only
//  read the tables: they are replaced with the emulation parked)
// ----------------------------------------------------------------------------
typedef struct { DWORD addr; char *name; int order; } DBG_SYM;
typedef struct { DWORD addr, size; char *file; } DBG_OBJ;

static DBG_SYM *syms = NULL;
static int      nsyms = 0;
static DBG_OBJ *objs = NULL;                // .text section of each object file
static int      nobjs = 0;
static char    *sym_pool = NULL;            // all the strings
static char     sym_file[1024] = "";
static bool     sym_on = true;              // 'sym off': table kept, not used

static int cmp_sym(const void *a, const void *b) {         // by address, then file order
    const DBG_SYM *p = a, *q = b;
    if (p->addr != q->addr) return (p->addr < q->addr) ? -1 : 1;
    return (p->order < q->order) ? -1 : (p->order > q->order);
}
static int cmp_obj(const void *a, const void *b) {
    DWORD x = ((const DBG_OBJ *)a)->addr, y = ((const DBG_OBJ *)b)->addr;
    return (x < y) ? -1 : (x > y);
}

// symbol with the greatest addr <= a (the first one in file order when several share it), -1 if none
static int sym_floor(DWORD a) {
    int lo = 0, hi = nsyms - 1, r = -1;
    while (lo <= hi) {
        int m = (lo + hi) / 2;
        if (syms[m].addr <= a) { r = m; lo = m + 1; } else hi = m - 1;
    }
    while (r > 0 && syms[r - 1].addr == syms[r].addr) r--;
    return r;
}
static int obj_floor(DWORD a) {
    int lo = 0, hi = nobjs - 1, r = -1;
    while (lo <= hi) {
        int m = (lo + hi) / 2;
        if (objs[m].addr <= a) { r = m; lo = m + 1; } else hi = m - 1;
    }
    return r;
}

// symbol at or before a (kernel only: supervisor spaces), within 64 KB; the object file
// when the address is in a .text section that starts after that symbol (static function)
static const char *sym_lookup(DWORD a, BYTE fc, DWORD *off) {
    if (nsyms == 0 || !sym_on || !(fc & 4))
        return NULL;
    int i = sym_floor(a);
    int o = obj_floor(a);
    bool in_obj = (o >= 0) && (a < objs[o].addr + objs[o].size);
    if (in_obj && (i < 0 || syms[i].addr < objs[o].addr)) {
        *off = a - objs[o].addr;
        return objs[o].file;
    }
    if (i < 0 || a - syms[i].addr >= 0x10000)
        return NULL;
    *off = a - syms[i].addr;
    return syms[i].name;
}

static bool sym_by_name(const char *name, DWORD *a) {
    if (!sym_on) return false;
    for (int i = 0; i < nsyms; i++)
        if (!strcmp(syms[i].name, name)) { *a = syms[i].addr; return true; }
    return false;
}

static bool is_ident(char c) {
    return isalnum((unsigned char)c) || c == '_' || c == '.' || c == '$';
}

// GNU ld map file: symbols and .text sections after "Linker script and memory map"
static int sym_load(const char *path, char *err, size_t errlen) {
    char xpath[1024];
    FILE *f = fopen(expandPathOr(path, xpath), "r");
    if (f == NULL) { snprintf(err, errlen, "cannot open %s", xpath); return -1; }
    int cap_s = 16384, cap_o = 2048, ns = 0, no = 0;
    size_t cap_p = 1 << 20, np = 0;
    DBG_SYM *s = malloc(sizeof(DBG_SYM) * (size_t)cap_s);
    DBG_OBJ *o = malloc(sizeof(DBG_OBJ) * (size_t)cap_o);
    char *pool = malloc(cap_p);
    // offsets in the pool while it may move; pointers fixed at the end
    size_t *soff = malloc(sizeof(size_t) * (size_t)cap_s), *ooff = malloc(sizeof(size_t) * (size_t)cap_o);
    char line[2048];
    bool in_map = false, binary = false;
    while (fgets(line, sizeof(line), f)) {
        if (strlen(line) < sizeof(line) - 1 && !feof(f) && line[strlen(line) - 1] != '\n') {
            binary = true;                  // a NUL byte cut the line: not a text file
            break;
        }
        if (!in_map) {
            if (!strncmp(line, "Linker script and memory map", 28)) in_map = true;
            continue;
        }
        char *p = line;
        char name[512];
        unsigned long long addr, size;
        bool is_obj = false;
        if (!strncmp(p, " .text ", 7) || !strncmp(p, " .text\t", 7)) {
            // " .text  0x00008884  0xf8 mainbus.o"
            char file[1024];
            if (sscanf(p + 6, " 0x%llx 0x%llx %1023s", &addr, &size, file) != 3 || size == 0) continue;
            char *b = strrchr(file, '/');
            snprintf(name, sizeof(name), "%s", b ? b + 1 : file);
            is_obj = true;
        } else {
            // "                0x000082ee                fault"
            while (*p == ' ') p++;
            if (strncmp(p, "0x", 2) || p == line + 1) continue;   // symbols are indented
            if (sscanf(p, "0x%llx %511s", &addr, name) != 2) continue;
            char *q = p;
            while (*q && *q != ' ') q++;                            // after the address
            while (*q == ' ') q++;
            q += strlen(name);
            while (*q == ' ' || *q == '\n' || *q == '\r') q++;
            if (*q) continue;                                       // "a = b", PROVIDE (...), ...
            bool ok = true;
            for (char *c = name; *c; c++) if (!is_ident(*c)) { ok = false; break; }
            if (!ok || !(isalpha((unsigned char)name[0]) || name[0] == '_')) continue;
            size = 0;
        }
        size_t len = strlen(name) + 1;
        if (np + len > cap_p) { cap_p *= 2; pool = realloc(pool, cap_p); }
        memcpy(pool + np, name, len);
        if (is_obj) {
            if (no == cap_o) { cap_o *= 2; o = realloc(o, sizeof(DBG_OBJ) * (size_t)cap_o); ooff = realloc(ooff, sizeof(size_t) * (size_t)cap_o); }
            o[no].addr = (DWORD)addr; o[no].size = (DWORD)size; ooff[no++] = np;
        } else {
            if (ns == cap_s) { cap_s *= 2; s = realloc(s, sizeof(DBG_SYM) * (size_t)cap_s); soff = realloc(soff, sizeof(size_t) * (size_t)cap_s); }
            s[ns].addr = (DWORD)addr; s[ns].order = ns; soff[ns++] = np;
        }
        np += len;
    }
    fclose(f);
    // validity: text file, GNU ld map part, enough symbols and .text sections; otherwise
    // nothing is loaded (the current table, if any, is kept)
    const char *why = NULL;
    if (binary)        why = "binary file";
    else if (!in_map)  why = "no \"Linker script and memory map\" part";
    else if (ns < 100) why = "fewer than 100 symbols";
    else if (no == 0)  why = "no .text section";
    if (why) {
        free(s); free(o); free(pool); free(soff); free(ooff);
        snprintf(err, errlen, "%s: not a valid kernel map file (%s), nothing loaded", path, why);
        return -1;
    }
    for (int i = 0; i < ns; i++) s[i].name = pool + soff[i];
    for (int i = 0; i < no; i++) o[i].file = pool + ooff[i];
    free(soff); free(ooff);
    qsort(s, (size_t)ns, sizeof(DBG_SYM), cmp_sym);
    qsort(o, (size_t)no, sizeof(DBG_OBJ), cmp_obj);
    // replace the tables (emulation parked, or not running the disassembler)
    Disasm_Symbol = NULL;
    free(syms); free(objs); free(sym_pool);
    syms = s; nsyms = ns; objs = o; nobjs = no; sym_pool = pool;
    snprintf(sym_file, sizeof(sym_file), "%s", path);
    snprintf(System.symFile, sizeof(System.symFile), "%s", path);   // saved by Save Config
    sym_on = true;
    Disasm_Symbol = sym_lookup;
    return ns;
}

bool Dbg_LoadSymbols(const char *path) {
    char err[1200];
    int k = sym_load(path, err, sizeof(err));
    if (k < 0) {
        fprintf(stderr, "Debugger: %s\n", err);
        return false;
    }
    fprintf(stderr, "Debugger: %d symbols, %d object files from %s\n", k, nobjs, path);
    return true;
}

// UI (SYMBOLS field emptied): table removed, emulation paused
void Dbg_ClearSymbols(void) {
    Disasm_Symbol = NULL;
    free(syms); free(objs); free(sym_pool);
    syms = NULL; nsyms = 0; objs = NULL; nobjs = 0; sym_pool = NULL;
    sym_file[0] = 0;
    System.symFile[0] = 0;
    fprintf(stderr, "Debugger: symbol table removed\n");
}

int Dbg_SymbolCount(void) {
    return nsyms;
}

// file dialog: the callback may come from another thread, the file is loaded by Dbg_Draw
static char sym_pending[1024];
static SDL_AtomicInt sym_pending_on;
static void SDLCALL sym_dialog_cb(void *userdata, const char * const *filelist, int filter) {
    (void)userdata; (void)filter;
    if (filelist == NULL || filelist[0] == NULL) return;
    snprintf(sym_pending, sizeof(sym_pending), "%s", filelist[0]);
    SDL_SetAtomicInt(&sym_pending_on, 1);
}

// ----------------------------------------------------------------------------
//  Window and text grid
// ----------------------------------------------------------------------------
#define COLS        100
#define ROWS        44

enum { C_NORM, C_HIGH, C_PC, C_RED, C_HEAD, C_DIM, C_NCOL };
static const Uint8 colors[C_NCOL][3] = {
    {   0, 220,  90 },      // normal: green
    { 170, 255, 170 },      // highlighted
    { 255, 220,  60 },      // PC line
    { 255,  80,  80 },      // breakpoints, errors
    {  80, 200, 255 },      // headers
    {  90, 130,  90 },      // dim
};

static SDL_Window   *win = NULL;
static SDL_Renderer *ren = NULL;
static SDL_Texture  *font = NULL, *fontI = NULL;
static bool          shown = false;

static char grid[ROWS][COLS];
static BYTE attr[ROWS][COLS];

static void g_clear(void) {
    memset(grid, ' ', sizeof(grid));
    memset(attr, C_NORM, sizeof(attr));
}

static void g_put(int row, int col, int color, const char *fmt, ...) {
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (row < 0 || row >= ROWS) return;
    for (int i = 0; buf[i] && col < COLS; i++, col++) {
        if (col < 0) continue;
        grid[row][col] = buf[i];
        attr[row][col] = (BYTE)color;
    }
}

static void g_fill(int row, int color, char c) {
    for (int i = 0; i < COLS; i++) {
        grid[row][i] = c;
        attr[row][i] = (BYTE)color;
    }
}

// ----------------------------------------------------------------------------
//  Views and command line state (main thread)
// ----------------------------------------------------------------------------
static bool  dis_follow = true;         // disassembly from PC
static DWORD dis_addr = 0;
static bool  mem_follow = true;         // memory from A7
static DWORD mem_addr = 0;
static int   mem_fc = -1;               // -1: data space of the current mode
static char  line[COLS];                // command being typed
static int   line_len = 0;
static char  hist[16][COLS];
static int   hist_n = 0, hist_pos = 0;
static char  last_cmd[COLS] = "";
static char  msg[COLS * 2] = "F5 stop/go  F7 trace  F8 proceed  F10 close  -  type help";
static int   msg_color = C_DIM;
static bool  show_help = false;
static bool  view_hist = false;         // code pane: instruction history instead of disassembly

static void set_msg(int color, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);
    msg_color = color;
}

static bool is_parked(void) {
    return (SDL_GetAtomicInt(&dc.state) == DBG_STOPPED) && SDL_GetAtomicInt(&dc.parked);
}

// plain memory read through the MMU, without side effects (emulation thread parked)
static bool dbg_read(DWORD la, BYTE fc, BYTE *out, int n) {
    BUS_STATE bus = Dbg_Cpu->Cpu.bus;
    DWORD pa = Mmu30_FindTranslate(Dbg_Cpu, fc, la, false);
    Dbg_Cpu->Cpu.bus = bus;
    if (pa == 0xFFFFFFFF)
        return false;
    if ((pa >= 0xFFFE0000) && (pa + (DWORD)n <= 0xFFFE1000)) {     // BRAM (MK48T02): stored bytes,
        memcpy(out, &System.Io.bram[pa - 0xFFFE0000], (size_t)n);  // clock registers included
        return true;
    }
    BYTE *p = ReadPtrMEM30NOMMU(pa, (DWORD)n);
    if (p == NULL)
        return false;
    memcpy(out, p, (size_t)n);              // big-endian 68k byte order in host memory
    return true;
}

// the disassembler peeks through PeekWORD (current translation, ReadMEM30NOMMU):
// only called when the bytes are plain memory
static bool dbg_code_readable(DWORD la, BYTE fc) {
    BYTE tmp[22];
    if (!dbg_read(la, fc, tmp, 2))
        return false;
    DWORD end = la + sizeof(tmp) - 1;           // longest 68030 instruction: 22 bytes
    return dbg_read(end - 1, fc, tmp, 2);
}

// ----------------------------------------------------------------------------
//  Drawing
// ----------------------------------------------------------------------------
static const char *state_name(void) {
    switch (SDL_GetAtomicInt(&dc.state)) {
        case DBG_RUNNING:  return "RUNNING";
        case DBG_STOPPING: return "STOPPING";
        case DBG_STEPPING: return "TRACING";
        default:           return "STOPPED";
    }
}

static void draw_status(void) {
    MC680x0 *c = &Dbg_Cpu->Cpu;
    g_fill(0, C_HEAD, ' ');
    int s = SDL_GetAtomicInt(&dc.state);
    if (s == DBG_STOPPED)
        g_put(0, 1, C_PC, "STOPPED (%s)", dc.reason);
    else
        g_put(0, 1, C_HIGH, "%s", state_name());
    int col = 40;
    if (s == DBG_STOPPED) {
        int len = 1 + 10 + (int)strlen(dc.reason);  // "STOPPED (" ... ")"
        if (len + 3 > col) col = len + 3;
    }
    g_put(0, col, C_HEAD, "cycles %llu  instr %llu  %s", (unsigned long long)System.cycles,
          (unsigned long long)System.instructions,
          c->state == STOP ? "[cpu STOP]" : (c->state == HALT ? "[cpu HALT]" : ""));
}

// ----------------------------------------------------------------------------
//  Exact decimal value of a 68881 extended register (FPX), independent of the host long double
//  (a 64-bit double on arm64: the extended exponent range does not fit). value = m * 2^e with
//  e = biased exponent - 16383 - 63 (68881: exponent 0 is 2^-16383, as fpx_unpack in fpu881.c).
//  m * 2^e (e >= 0) or m * 5^-e (e < 0, value = that * 10^e) is computed as a big integer in base
//  10^9, then rounded to the requested number of significant digits (half up).
// ----------------------------------------------------------------------------
#define BIG_LIMBS 1400                      // 5^16446 * 2^64 has about 11 520 decimal digits

static int big_mul(DWORD *b, int n, DWORD k) {      // b *= k (k < 2^32), returns the new length
    uint64_t c = 0;
    for (int i = 0; i < n; i++) {
        c += (uint64_t)b[i] * k;
        b[i] = (DWORD)(c % 1000000000u);
        c /= 1000000000u;
    }
    while (c && n < BIG_LIMBS) { b[n++] = (DWORD)(c % 1000000000u); c /= 1000000000u; }
    return n;
}

// d significant digits of m * 2^e: digits in dig[] (ASCII), returns the decimal exponent of the first one
static int fpx_digits(QWORD m, int e, int d, char *dig) {
    static DWORD b[BIG_LIMBS];
    int n = 0;
    QWORD t = m;
    do { b[n++] = (DWORD)(t % 1000000000u); t /= 1000000000u; } while (t);
    int e10 = 0;
    if (e >= 0) {
        for (; e >= 29; e -= 29) n = big_mul(b, n, 1u << 29);
        if (e) n = big_mul(b, n, 1u << e);
    } else {
        int k = -e;
        e10 = e;
        for (; k >= 13; k -= 13) n = big_mul(b, n, 1220703125u);      // 5^13
        DWORD p = 1;
        while (k--) p *= 5;
        n = big_mul(b, n, p);
    }
    // decimal string of the big integer (most significant first)
    static char str[BIG_LIMBS * 9 + 16];
    int len = snprintf(str, 16, "%u", b[n - 1]);
    for (int i = n - 2; i >= 0; i--) { snprintf(str + len, 10, "%09u", b[i]); len += 9; }
    // round to d digits
    int carry = (len > d) && (str[d] >= '5');
    for (int i = 0; i < d; i++) dig[i] = (i < len) ? str[i] : '0';
    for (int i = d - 1; carry && i >= 0; i--) {
        if (dig[i] == '9') dig[i] = '0';
        else { dig[i]++; carry = 0; }
    }
    int exp = len - 1 + e10;
    if (carry) { memmove(dig + 1, dig, (size_t)d - 1); dig[0] = '1'; exp++; }
    dig[d] = 0;
    return exp;
}

// "-1.2345678901234567890e+4931", "+0", "-inf", "NaN", ... (d significant digits)
static const char *fpx_str(const FPX *x, int d, char *b, size_t len) {
    int s = (x->se >> 15) & 1, be = x->se & 0x7FFF;
    if (be == 0x7FFF) {
        if ((x->m << 1) == 0) snprintf(b, len, "%cinf", s ? '-' : '+');
        else snprintf(b, len, "%sNaN", (x->m & 0x4000000000000000ULL) ? "" : "S");
        return b;
    }
    if (x->m == 0) { snprintf(b, len, "%c0", s ? '-' : '+'); return b; }
    char dig[32];
    if (d > 30) d = 30;
    int e10 = fpx_digits(x->m, be - 16383 - 63, d, dig);
    snprintf(b, len, "%c%c.%se%+d", s ? '-' : '+', dig[0], dig + 1, e10);
    return b;
}

static const char *fpx_class(const FPX *x) {
    int be = x->se & 0x7FFF;
    if (be == 0x7FFF) return ((x->m << 1) == 0) ? "infinity" : ((x->m & 0x4000000000000000ULL) ? "NaN" : "signalling NaN");
    if (x->m == 0) return "zero";
    if (be == 0 && !(x->m & 0x8000000000000000ULL)) return "denormal";
    if (!(x->m & 0x8000000000000000ULL)) return "unnormal";
    return "normal";
}

// cache: the conversion of a large exponent takes a few hundred microseconds, the registers rarely change
static const char *fpx_cached(int reg, int d, const FPX *x) {
    static struct { FPX x; int d; bool ok; char s[48]; } c[16];
    int i = reg * 2 + (d > 12);
    if (!c[i].ok || c[i].d != d || c[i].x.m != x->m || c[i].x.se != x->se) {
        fpx_str(x, d, c[i].s, sizeof(c[i].s));
        c[i].x = *x; c[i].d = d; c[i].ok = true;
    }
    return c[i].s;
}

static void draw_regs(void) {
    MC680x0 *c = &Dbg_Cpu->Cpu;
    WORD sr = c->SR.sr;
    g_put(2, 1, C_HEAD, "PC");
    g_put(2, 4, C_PC, "%08X", c->PC);
    g_put(2, 14, C_HEAD, "SR");
    g_put(2, 17, C_HIGH, "%04X", sr);
    g_put(2, 22, C_NORM, "%s%s %c %c I%d %c%c%c%c%c",
          (sr & 0x8000) ? "T1" : "..", (sr & 0x4000) ? "T0" : "..",
          (sr & 0x2000) ? 'S' : 'U', (sr & 0x1000) ? 'M' : '.', (sr >> 8) & 7,
          (sr & 0x10) ? 'X' : '.', (sr & 0x08) ? 'N' : '.', (sr & 0x04) ? 'Z' : '.',
          (sr & 0x02) ? 'V' : '.', (sr & 0x01) ? 'C' : '.');
    g_put(2, 45, C_NORM, "USP %08X  ISP %08X  MSP %08X", c->R[16].l, c->R[17].l, c->R[18].l);
    {
        DWORD off;
        const char *name = sym_lookup(c->PC, (sr & 0x2000) ? 6 : 2, &off);
        if (name)
            g_put(1, 1, C_HEAD, "PC in <%s+$%X>", name, off);
        else if (nsyms)
            g_put(1, 1, C_DIM, "%s", (sr & 0x2000) ? "PC: no kernel symbol" : "PC in user space");
    }

    if (Smp.n > 1) {                        // s96: r running, s STOP, h HALT, - not started; [shown]
        int col = COLS - 5 * Smp.n - 5;
        g_put(1, col, C_HEAD, "CPU");
        for (int i = 0; i < Smp.n; i++) {
            const int st = Smp_Cpu(i)->Cpu.state;
            bool on = Smp.c[i].run, me = (Smp_Cpu(i) == Dbg_Cpu);
            g_put(1, col + 4 + 5 * i, me ? C_PC : on ? (st == HALT ? C_RED : st == STOP ? C_DIM : C_NORM) : C_DIM, me ? "[%d%c]" : " %d%c ",
                  i, !on ? '-' : st == HALT ? 'h' : st == STOP ? 's' : 'r');
        }
    }

    for (int i = 0; i < 8; i++) {
        g_put(3, 1 + i * 12, C_HEAD, "D%d", i);
        g_put(3, 4 + i * 12, C_NORM, "%08X", c->R[i].l);
        g_put(4, 1 + i * 12, C_HEAD, "A%d", i);
        g_put(4, 4 + i * 12, C_NORM, "%08X", c->R[8 + i].l);
    }
    g_put(5, 1, C_NORM, "VBR %08X  SFC %d  DFC %d  CACR %08X  CAAR %08X  IPL %d  last vector %d",
          c->VBR, c->SFC, c->DFC, c->CACR, c->CAAR, c->irq.last, c->lastVector);
    g_put(6, 1, C_NORM, "TC %08X  CRP %08X_%08X  SRP %08X_%08X  TT0 %08X  TT1 %08X  MMUSR %04X",
          c->TC.l, c->CRP.dw1, c->CRP.dw0, c->SRP.dw1, c->SRP.dw0, c->TT0.l, c->TT1.l, c->MMUSR.w);
    MC68881 *f = &Dbg_Cpu->Fpu;
    g_put(7, 1, C_NORM, "FPCR %08X  FPSR %08X  FPIAR %08X", f->FPCR.l, f->FPSR.l, f->FPIAR.l);
    for (int i = 0; i < 8; i++) {
        int row = 8 + i / 4, col = 1 + (i % 4) * 25;
        g_put(row, col, C_HEAD, "FP%d", i);
        g_put(row, col + 4, C_NORM, "%s", fpx_cached(i, 10, &f->X[i]));   // exact, 10 digits ("fpu": 20)
    }
}

static bool is_bp(DWORD a) {
    for (int i = 0; i < dc.nbp; i++)
        if (dc.bp[i] == a) return true;
    return false;
}

#define DIS_ROW     11
#define DIS_LINES   18
#define MEM_ROW     (DIS_ROW + DIS_LINES + 1)
#define MEM_LINES   10

static void draw_history(bool parked) {
    g_fill(DIS_ROW - 1, C_DIM, '-');
    g_put(DIS_ROW - 1, 2, C_HEAD, " history: last instructions, oldest first (%s, %llu recorded) ",
          dc.hist_on ? "recording" : "debug loop only", (unsigned long long)dc.hist_n);
    if (!parked) {
        g_put(DIS_ROW, 2, C_DIM, "(running: stop to see the history)");
        return;
    }
    uint64_t n = dc.hist_n < DIS_LINES ? dc.hist_n : DIS_LINES;
    static char buf[512];
    CPU30 *const shown_cpu = Dbg_Cpu;
    for (uint64_t k = 0; k < n; k++) {
        uint64_t idx = dc.hist_n - n + k;
        DWORD pc = dc.hist[idx & 255].pc;
        WORD  sr = dc.hist[idx & 255].sr;
        BYTE  fc = (sr & 0x2000) ? 6 : 2;
        int row = DIS_ROW + (int)k;
        char who[8] = " ";                          // s96: CPU of each line, code read through its MMU
        if (Smp.n > 1) snprintf(who, sizeof(who), " %-2d ", dc.hist[idx & 255].cpu);
        Dbg_Cpu = Smp_Cpu(dc.hist[idx & 255].cpu);
        if (dbg_code_readable(pc, fc)) {
            Cpu30_Disassemble(pc, fc, buf, true);
            g_put(row, 0, (k == n - 1) ? C_HIGH : C_NORM, "%s%c%08X %04X %s", who, (sr & 0x2000) ? 'S' : 'U', pc, sr, buf);
        } else {
            g_put(row, 0, C_DIM, "%s%c%08X %04X <not readable>", who, (sr & 0x2000) ? 'S' : 'U', pc, sr);
        }
    }
    Dbg_Cpu = shown_cpu;
}

// Text dump of the instruction history (oldest first), with the disassembly
// and the kernel symbol of each PC, for archiving.
static void hist_save(const char *name) {
    char path[1024];
    if (!expandPath(name, path)) snprintf(path, sizeof(path), "%s", name);
    FILE *f = fopen(path, "w");
    if (f == NULL) { set_msg(C_RED, "cannot write %s", path); return; }
    uint64_t n = dc.hist_n < 256 ? dc.hist_n : 256;
    fprintf(f, "# GoMvme147 instruction history: %llu recorded, last %llu, oldest first\n",
            (unsigned long long)dc.hist_n, (unsigned long long)n);
    fprintf(f, "# cycles %llu  (S/U = supervisor/user, then PC, SR, disassembly, symbol)\n",
            (unsigned long long)System.cycles);
    static char buf[512];
    CPU30 *const shown_cpu = Dbg_Cpu;
    for (uint64_t k = 0; k < n; k++) {
        uint64_t idx = dc.hist_n - n + k;
        DWORD pc = dc.hist[idx & 255].pc;
        WORD  sr = dc.hist[idx & 255].sr;
        BYTE  fc = (sr & 0x2000) ? 6 : 2;
        DWORD off = 0;
        Dbg_Cpu = Smp_Cpu(dc.hist[idx & 255].cpu);
        if (Smp.n > 1) fprintf(f, "%-2d ", dc.hist[idx & 255].cpu);
        const char *sym = sym_on ? sym_lookup(pc, fc, &off) : NULL;
        if (dbg_code_readable(pc, fc)) Cpu30_Disassemble(pc, fc, buf, true);
        else snprintf(buf, sizeof(buf), "<not readable>");
        fprintf(f, "%c%08X %04X  %-48s", (sr & 0x2000) ? 'S' : 'U', pc, sr, buf);
        if (sym) fprintf(f, "  %s+0x%X", sym, off);
        fputc('\n', f);
    }
    Dbg_Cpu = shown_cpu;
    fclose(f);
    set_msg(C_DIM, "history: %llu lines written to %s", (unsigned long long)n, path);
}

static void io_annotate(int row, DWORD a, const char *text, bool live);

static void draw_disasm_at(bool parked, int row0, int nlines);

static void draw_disasm(bool parked) {
    if (view_hist) {
        draw_history(parked);
        return;
    }
    draw_disasm_at(parked, DIS_ROW, DIS_LINES);
}

static void draw_disasm_at(bool parked, int row0, int nlines) {
    MC680x0 *c = &Dbg_Cpu->Cpu;
    BYTE fc = (c->SR.sr & 0x2000) ? 6 : 2;
    DWORD a = dis_follow ? c->PC : dis_addr;
    g_fill(row0 - 1, C_DIM, '-');
    g_put(row0 - 1, 2, C_HEAD, " disassembly %s fc %d ", dis_follow ? "(follows PC)" : "", fc);
    if (!parked) {
        g_put(row0, 2, C_DIM, "(running: stop to see the code)");
        return;
    }
    static char buf[512];
    int first = 0;
    if (dis_follow && dc.stop_watch && (SDL_GetAtomicInt(&dc.state) == DBG_STOPPED)
        && dbg_code_readable(dc.stop_insn, dc.stop_fc)) {
        DWORD next = Cpu30_Disassemble(dc.stop_insn, dc.stop_fc, buf, true);
        g_put(row0, 0, C_RED, "! %08X  %s", dc.stop_insn, buf);
        if (dc.stop_fc != fc)
            g_put(row0, 80, C_RED, "(%s code)", (dc.stop_fc == 6) ? "supervisor" : "user");
        first = 1;
        if ((next != a) || (dc.stop_fc != fc)) {    // not sequential (branch, exception): separator
            g_put(row0 + 1, 2, C_DIM, "...");
            first = 2;
        }
    }
    for (int i = first; i < nlines; i++) {
        int row = row0 + i;
        bool bp = is_bp(a);
        int color = (a == c->PC) ? C_PC : (bp ? C_RED : C_NORM);
        if (!dbg_code_readable(a, fc)) {
            g_put(row, 1, C_DIM, "  %08X  <not readable>", a);
            break;
        }
        if (nsyms && sym_on && (fc & 4) && (i < nlines - 1)) {   // start of a kernel function
            int k = sym_floor(a);
            if (k >= 0 && syms[k].addr == a) {
                char lab[COLS];
                int len = snprintf(lab, sizeof(lab), "%s", syms[k].name);
                for (int j = k + 1; j < nsyms && syms[j].addr == a && len < COLS - 8; j++)   // aliases
                    len += snprintf(lab + len, sizeof(lab) - (size_t)len, " = %s", syms[j].name);
                g_put(row, 2, C_HEAD, "%s:", lab);
                i++;
                row++;
            }
        }
        DWORD next = Cpu30_Disassemble(a, fc, buf, true);
        g_put(row, 0, color, "%c%c%08X  %s", (a == c->PC) ? '>' : ' ', bp ? '*' : ' ', a, buf);
        io_annotate(row, a, buf, a == c->PC);       // I/O registers accessed by this instruction
        if (next <= a) break;
        a = next;
    }
}

static void draw_memory(bool parked) {
    MC680x0 *c = &Dbg_Cpu->Cpu;
    BYTE fc = (mem_fc >= 0) ? (BYTE)mem_fc : ((c->SR.sr & 0x2000) ? 5 : 1);
    DWORD a = (mem_follow ? c->R[15].l : mem_addr) & ~15u;
    g_fill(MEM_ROW - 1, C_DIM, '-');
    g_put(MEM_ROW - 1, 2, C_HEAD, " memory %s fc %d ", mem_follow ? "(follows A7)" : "", fc);
    if (!parked) {
        g_put(MEM_ROW, 2, C_DIM, "(running: stop to see the memory)");
        return;
    }
    for (int i = 0; i < MEM_LINES; i++, a += 16) {
        int row = MEM_ROW + i;
        BYTE b[16];
        g_put(row, 1, C_HEAD, "%08X", a);
        if (!dbg_read(a, fc, b, 16)) {
            g_put(row, 11, C_DIM, "-- not plain memory (I/O, hole or no translation) --");
            continue;
        }
        char hex[64], asc[17];
        int k = 0;
        for (int j = 0; j < 16; j++) {
            k += snprintf(hex + k, sizeof(hex) - k, "%02X%s", b[j], (j == 7) ? "  " : " ");
            asc[j] = (b[j] >= 32 && b[j] < 127) ? (char)b[j] : '.';
        }
        asc[16] = 0;
        g_put(row, 11, C_NORM, "%s", hex);
        g_put(row, 62, C_DIM, "|%s|", asc);
    }
}

// ----------------------------------------------------------------------------
//  I/O register view (D4b): "ghost" reads, emulation parked. PCC and VMEchip: the real read
//  function inside a save / restore of the chip state (some reads refresh status bits);
//  SCC: Serial_Peek (no acknowledge, no FIFO read); WD33C93, LANCE, MK48T02: stored state.
// ----------------------------------------------------------------------------
enum { IO_NONE, IO_PCC, IO_VME, IO_SCC0, IO_SCC1, IO_SCSI, IO_LANCE, IO_RTC, IO_BRAM, IO_MMU, IO_FPU, IO_SMP };
static int io_view = IO_NONE;
#define IO_CODE     5                       // lines of code kept above the registers
#define IO_R0       (DIS_ROW + IO_CODE + 1) // first row of the registers

typedef struct { BYTE off; BYTE size; const char *name; } IOREG;

static const IOREG pcc_regs[] = {
    { 0x00, 4, "DMA table address" },       { 0x04, 4, "DMA data address" },
    { 0x08, 4, "DMA link/FC/byte count" },  { 0x0C, 4, "DMA data holding" },
    { 0x10, 2, "timer 1 preload" },         { 0x12, 2, "timer 1 count" },
    { 0x14, 2, "timer 2 preload" },         { 0x16, 2, "timer 2 count" },
    { 0x18, 1, "timer 1 int control" },     { 0x19, 1, "timer 1 control" },
    { 0x1A, 1, "timer 2 int control" },     { 0x1B, 1, "timer 2 control" },
    { 0x1C, 1, "AC fail int control" },     { 0x1D, 1, "watchdog control" },
    { 0x1E, 1, "printer int control" },     { 0x1F, 1, "printer control" },
    { 0x20, 1, "DMA int control" },         { 0x21, 1, "DMA control/status" },
    { 0x22, 1, "bus error int control" },   { 0x23, 1, "DMA status" },
    { 0x24, 1, "abort int control" },       { 0x25, 1, "table addr FC control" },
    { 0x26, 1, "serial int control" },      { 0x27, 1, "general purpose ctrl" },
    { 0x28, 1, "LAN int control" },         { 0x29, 1, "general purpose status" },
    { 0x2A, 1, "SCSI int control" },        { 0x2B, 1, "slave base address" },
    { 0x2C, 1, "software int 1 control" },  { 0x2D, 1, "int vector base" },
    { 0x2E, 1, "software int 2 control" },  { 0x2F, 1, "revision level" },
};
static const IOREG vme_regs[] = {
    { 0x01, 1, "system controller cfg" },   { 0x03, 1, "requester cfg" },
    { 0x05, 1, "master cfg" },              { 0x07, 1, "slave cfg" },
    { 0x09, 1, "timer cfg" },               { 0x0B, 1, "slave address modifier" },
    { 0x0D, 1, "master address modifier" }, { 0x0F, 1, "int handler mask" },
    { 0x11, 1, "utility int mask" },        { 0x13, 1, "utility int vector" },
    { 0x15, 1, "int request" },             { 0x17, 1, "VMEbus status/ID" },
    { 0x19, 1, "bus error status" },        { 0x1B, 1, "GCSR base address cfg" },
    { 0x21, 1, "global register 0" },       { 0x23, 1, "global register 1" },
    { 0x25, 1, "board ID" },                { 0x27, 1, "GP control/status 0" },
    { 0x29, 1, "GP control/status 1" },     { 0x2B, 1, "GP control/status 2" },
    { 0x2D, 1, "GP control/status 3" },     { 0x2F, 1, "GP control/status 4" },
};
static const IOREG scsi_regs[] = {
    { 0x00, 1, "own ID / CDB size" },       { 0x01, 1, "control" },
    { 0x02, 1, "timeout period" },          { 0x03, 1, "CDB 1 / total sectors" },
    { 0x04, 1, "CDB 2 / total heads" },     { 0x05, 1, "CDB 3 / total cyl MSB" },
    { 0x06, 1, "CDB 4 / total cyl LSB" },   { 0x07, 1, "CDB 5 / log addr MSB" },
    { 0x08, 1, "CDB 6 / log addr 2" },      { 0x09, 1, "CDB 7 / log addr 3" },
    { 0x0A, 1, "CDB 8 / log addr LSB" },    { 0x0B, 1, "CDB 9 / sector number" },
    { 0x0C, 1, "CDB 10 / head number" },    { 0x0D, 1, "CDB 11 / cyl MSB" },
    { 0x0E, 1, "CDB 12 / cyl LSB" },        { 0x0F, 1, "target LUN" },
    { 0x10, 1, "command phase" },           { 0x11, 1, "synchronous transfer" },
    { 0x12, 3, "transfer count" },          { 0x15, 1, "destination ID" },
    { 0x16, 1, "source ID" },               { 0x17, 1, "SCSI status" },
    { 0x18, 1, "command" },                 { 0x19, 1, "data" },
    { 0x1A, 1, "queue tag" },               { 0x1F, 1, "auxiliary status" },
};

static BYTE ghost_pcc(int reg) {
    PCC save = System.Io.Pcc;               // 0x26 / 0x28 / 0x2A refresh their status bit
    BYTE v = Pcc_Read(reg & 0x3F);
    System.Io.Pcc = save;
    return v;
}

static BYTE ghost_vme(int reg) {
    return VmeChip_Peek((WORD)(reg & 0x3F));    // no side effect (VmeChip_Read clears the bus error status)
}

static void io_put_reg(int row, int col, DWORD base, const IOREG *r, DWORD v) {
    g_put(row, col, C_HEAD, "%08X", base + r->off);
    g_put(row, col + 9, C_NORM, "%-23s", r->name);
    const char *sz = (r->size == 1) ? "B" : ((r->size == 2) ? "W" : ((r->size == 3) ? "24" : "L"));
    g_put(row, col + 32, C_DIM, ".%-2s", sz);
    g_put(row, col + 36, C_HIGH, "%0*X", r->size * 2, v);
}

static void io_table(const IOREG *regs, int n, DWORD base, int kind) {
    int rows = (n + 1) / 2;
    for (int i = 0; i < n; i++) {
        DWORD v = 0;
        for (int k = 0; k < regs[i].size; k++) {
            int reg = regs[i].off + k;
            BYTE b = 0;
            if (kind == IO_PCC)       b = ghost_pcc(reg);
            else if (kind == IO_VME)  b = ghost_vme(reg);
            else if (kind == IO_SCSI) b = (reg == 0x00) ? System.Io.Scsi.own_id : System.Io.Scsi.regs[reg & 0x1F];
            v = (v << 8) | b;
        }
        io_put_reg(IO_R0 + (i % rows), (i < rows) ? 1 : 51, base, &regs[i], v);
    }
}

static void io_scc(int chip) {
    SERIAL *s = (chip == 0) ? &System.Io.Serial1 : &System.Io.Serial2;
    static const BYTE rr[] = { 0, 1, 2, 3, 8, 10, 12, 13, 15 };
    static const BYTE wr[] = { 1, 3, 4, 5, 9, 10, 11, 12, 13, 14, 15 };
    for (int c = 0; c < 2; c++) {
        int col = 1 + c * 50;
        Z8530 *ch = &s->r[c];
        g_put(IO_R0, col, C_HEAD, "channel %c%s", 'A' + c,
              (chip == 0 && c == 0) ? "  (Serial 0, console)" : "");
        int row = IO_R0 + 1;
        for (size_t i = 0; i < sizeof(rr); i++, row++) {
            bool valid;
            BYTE v = Serial_Peek(s, c, rr[i], &valid);
            g_put(row, col, C_NORM, "RR%-2d", rr[i]);
            if (valid) g_put(row, col + 6, C_HIGH, "%02X", v);
            else       g_put(row, col + 6, C_DIM, "--");
            if (rr[i] == 8) g_put(row, col + 10, C_DIM, "rx FIFO %d", ch->rx_count);
        }
        row = IO_R0 + 1;
        for (size_t i = 0; i < sizeof(wr); i++, row++) {
            g_put(row, col + 22, C_NORM, "WR%-2d", wr[i]);
            g_put(row, col + 28, C_HIGH, "%02X", ch->w[wr[i]]);
        }
    }
    g_put(IO_R0 + 13, 1, C_DIM, "register pointer %d   (RR2/RR3 without acknowledge, RR8 = oldest FIFO character, not removed)", s->rp);
}

static void io_lance(void) {
    AM7990 *l = &System.Io.Lance;
    int r = IO_R0;
    WORD c0 = l->csr[0];
    static const char *bits[16] = { "INIT", "STRT", "STOP", "TDMD", "TXON", "RXON", "INEA", "INTR",
                                    "IDON", "TINT", "RINT", "MERR", "MISS", "CERR", "BABL", "ERR" };
    g_put(r, 1, C_HEAD, "FFFE1800"); g_put(r, 10, C_NORM, "RDP -> CSR%d", l->rap & 3);
    g_put(r++, 51, C_DIM, "FFFE1802  RAP %d", l->rap);
    g_put(r, 1, C_NORM, "CSR0"); g_put(r, 7, C_HIGH, "%04X", c0);
    int k = 13;
    for (int b = 15; b >= 0; b--)
        if (c0 & (1 << b)) { g_put(r, k, C_NORM, "%s", bits[b]); k += (int)strlen(bits[b]) + 1; }
    r++;
    g_put(r++, 1, C_NORM, "CSR1 %04X  CSR2 %04X  (init block address %06X)   CSR3 %04X", l->csr[1], l->csr[2],
          ((DWORD)(l->csr[2] & 0xFF) << 16) | l->csr[1], l->csr[3]);
    r++;
    g_put(r++, 1, C_NORM, "mode %04X   physical address %02X:%02X:%02X:%02X:%02X:%02X   filter %016llX",
          l->mode, l->physical_addr[0], l->physical_addr[1], l->physical_addr[2], l->physical_addr[3],
          l->physical_addr[4], l->physical_addr[5], (unsigned long long)l->logical_addr_filter);
    g_put(r++, 1, C_NORM, "rx ring %06X  %d entries  pos %d     tx ring %06X  %d entries  pos %d",
          l->rx_ring_base, l->rx_ring_mask + 1, l->rx_ring_pos, l->tx_ring_base, l->tx_ring_mask + 1, l->tx_ring_pos);
    g_put(r++, 1, C_NORM, "rx md %04X %04X %04X %04X     tx md %04X %04X %04X %04X",
          l->rx_md[0], l->rx_md[1], l->rx_md[2], l->rx_md[3], l->tx_md[0], l->tx_md[1], l->tx_md[2], l->tx_md[3]);
    g_put(r++, 1, C_NORM, "timers (cycles): poll %d  send %d  recv %d     INTR line %d   frames rx %u tx %u",
          l->timer_poll, l->timer_send, l->timer_recv, l->intr_out_state ? 1 : 0, l->rx_frames, l->tx_frames);
}

static void io_rtc(void) {
    static const char *names[8] = { "control", "seconds", "minutes", "hours", "day", "date", "month", "year" };
    BYTE *b = &System.Io.bram[0x7F8];
    for (int i = 0; i < 8; i++) {
        g_put(IO_R0 + i, 1, C_HEAD, "%08X", 0xFFFE07F8 + i);
        g_put(IO_R0 + i, 10, C_NORM, "%-10s", names[i]);
        g_put(IO_R0 + i, 22, C_HIGH, "%02X", b[i]);
    }
    int year = 1968 + (b[7] >> 4) * 10 + (b[7] & 0x0F);    // NetBSD/mvme68k: year - 1968, in BCD
    g_put(IO_R0 + 9, 1, C_NORM, "%04d-%02X-%02X %02X:%02X:%02X UTC (year register %02X: BCD, base 1968)  oscillator %s",
          year, b[6], b[5], b[3] & 0x3F, b[2] & 0x7F, b[1] & 0x7F, b[7],
          System.Io.clk_stop ? "stopped" : "running");
    g_put(IO_R0 + 10, 1, C_DIM, "values of the last clock update (a CPU read refreshes them first)");
}

// 147Bug map of the battery backed RAM (MVME147BUG manual, "BBRAM locations"). Used to name the
// accesses (io_name) and by the "io bram" view. More specific entries come first: the lookup
// keeps the first entry containing the offset.
enum { BF_HEX, BF_CHAR, BF_BCD_MHZ, BF_BOARD, BF_MAC, BF_LONG, BF_TEXT, BF_NONE };
typedef struct { WORD off; WORD size; BYTE fmt; bool view; const char *name; } BRFIELD;

static const BRFIELD bram_map[] = {
    { 0x000, 0x010, BF_NONE,    false, "burn-in pattern" },
    { 0x000, 0x400, BF_NONE,    false, "user area" },
    { 0x400, 0x200, BF_NONE,    false, "OS area" },
    { 0x600, 0x0C2, BF_NONE,    false, "IOT disk/tape map" },
    { 0x6C2, 0x07D, BF_NONE,    false, "Bug area" },
    { 0x73F, 1,     BF_CHAR,    true,  "concurrent mode (Y/N)" },
    { 0x741, 1,     BF_HEX,     true,  "VME int handler mask" },
    { 0x742, 1,     BF_HEX,     true,  "confidence test fail" },
    { 0x743, 1,     BF_BCD_MHZ, true,  "CPU clock frequency" },
    { 0x744, 2,     BF_HEX,     true,  "console port number" },
    { 0x746, 16,    BF_NONE,    false, "serial port map" },
    { 0x756, 1,     BF_HEX,     true,  "VME utility int mask" },
    { 0x757, 1,     BF_HEX,     true,  "VME utility int vector" },
    { 0x758, 1,     BF_HEX,     true,  "VME GCSR base cfg" },
    { 0x759, 1,     BF_HEX,     true,  "VME board ID" },
    { 0x75A, 2,     BF_HEX,     true,  "VMEchip regs checksum" },
    { 0x75C, 4,     BF_LONG,    true,  "VBR saved (MEMFIND)" },
    { 0x760, 4,     BF_BOARD,   true,  "board number / rev" },
    { 0x764, 4,     BF_LONG,    true,  "offboard RAM start" },
    { 0x768, 4,     BF_LONG,    true,  "offboard RAM end" },
    { 0x76C, 1,     BF_CHAR,    true,  "SST memory test" },
    { 0x76D, 1,     BF_HEX,     true,  "board config register" },
    { 0x76E, 1,     BF_CHAR,    true,  "reset SCSI bus switch" },
    { 0x76F, 1,     BF_NONE,    false, "reserved" },
    { 0x770, 1,     BF_CHAR,    true,  "grafix board switch" },
    { 0x771, 1,     BF_CHAR,    true,  "onboard diag switch" },
    { 0x772, 1,     BF_HEX,     true,  "system mem sizing flag" },
    { 0x773, 1,     BF_CHAR,    true,  "auto self test" },
    { 0x774, 4,     BF_LONG,    true,  "onboard RAM end+1" },
    { 0x778, 3,     BF_MAC,     true,  "Ethernet address" },
    { 0x77B, 1,     BF_HEX,     true,  "onboard mem sizing flag" },
    { 0x77C, 6,     BF_NONE,    false, "SCSI jmp command entry" },
    { 0x782, 6,     BF_NONE,    false, "SCSI jmp reactivation" },
    { 0x788, 6,     BF_NONE,    false, "SCSI jmp interrupt" },
    { 0x78E, 6,     BF_NONE,    false, "SCSI jmp FUNNEL command" },
    { 0x794, 6,     BF_NONE,    false, "SCSI jmp come-again" },
    { 0x79A, 6,     BF_NONE,    false, "SCSI jmp RTE" },
    { 0x7A0, 6,     BF_NONE,    false, "reserved" },
    { 0x7A6, 1,     BF_HEX,     true,  "local SCSI ID" },
    { 0x7A7, 0x1F,  BF_NONE,    false, "SCSI trace switches" },
    { 0x7C6, 1,     BF_HEX,     true,  "autoboot controller" },
    { 0x7C7, 1,     BF_HEX,     true,  "autoboot device" },
    { 0x7C8, 0x1C,  BF_NONE,    false, "autoboot string" },
    { 0x7E4, 1,     BF_HEX,     true,  "offboard addr multiplier" },
    { 0x7E5, 5,     BF_NONE,    false, "reserved" },
    { 0x7EA, 6,     BF_HEX,     true,  "ROMboot direct address" },
    { 0x7F0, 1,     BF_CHAR,    true,  "autoboot enable (Y/N)" },
    { 0x7F1, 1,     BF_CHAR,    true,  "autoboot at (P/R)" },
    { 0x7F2, 1,     BF_CHAR,    true,  "ROMboot enable (Y/N)" },
    { 0x7F3, 1,     BF_CHAR,    true,  "ROMboot from VME (Y/N)" },
    { 0x7F4, 1,     BF_CHAR,    true,  "ROMboot at (P/R)" },
    { 0x7F5, 1,     BF_HEX,     true,  "RTC flag" },
    { 0x7F6, 1,     BF_CHAR,    true,  "Bug/System (B/S)" },
    { 0x7F7, 1,     BF_NONE,    false, "reserved" },
};
#define N_BRAM_MAP  ((int)(sizeof(bram_map) / sizeof(bram_map[0])))

static const BRFIELD *bram_field(DWORD o) {
    for (int i = 0; i < N_BRAM_MAP; i++)
        if (o >= bram_map[i].off && o < (DWORD)bram_map[i].off + bram_map[i].size)
            return &bram_map[i];
    return NULL;
}

static bool is_bcd(BYTE v) { return ((v >> 4) <= 9) && ((v & 0x0F) <= 9); }

// decoded value of a field
static void bram_value(const BRFIELD *f, char *b, size_t len) {
    const BYTE *m = &System.Io.bram[f->off];
    int k = 0;
    b[0] = 0;
    switch (f->fmt) {
        case BF_CHAR:
            if (m[0] >= 32 && m[0] < 127) snprintf(b, len, "%02X '%c'", m[0], m[0]);
            else snprintf(b, len, "%02X", m[0]);
            break;
        case BF_BCD_MHZ:
            if (is_bcd(m[0])) snprintf(b, len, "%02X (%X MHz)", m[0], m[0]);
            else snprintf(b, len, "%02X", m[0]);
            break;
        case BF_BOARD:                          // base number (BCD.W), B number (BCD), revision (ASCII)
            snprintf(b, len, "%02X%02X-%02X rev %c", m[0], m[1], m[2], (m[3] >= 32 && m[3] < 127) ? m[3] : '?');
            break;
        case BF_MAC:                            // low 3 bytes, Motorola prefix 08:00:3E
            snprintf(b, len, "08:00:3E:%02X:%02X:%02X", m[0], m[1], m[2]);
            break;
        case BF_LONG:
            snprintf(b, len, "%02X%02X%02X%02X", m[0], m[1], m[2], m[3]);
            break;
        default:
            for (int i = 0; i < f->size && k < (int)len - 3; i++)
                k += snprintf(b + k, len - (size_t)k, "%02X", m[i]);
            break;
    }
}

static void bram_text(WORD off, int n, char *b) {
    for (int i = 0; i < n; i++) {
        BYTE c = System.Io.bram[off + i];
        b[i] = (c >= 32 && c < 127) ? (char)c : '.';
    }
    b[n] = 0;
}

static void io_bram(void) {
    const BRFIELD *v[64];
    int n = 0;
    for (int i = 0; i < N_BRAM_MAP && n < 64; i++)
        if (bram_map[i].view) v[n++] = &bram_map[i];
    int rows = (n + 1) / 2;
    char val[48];
    for (int i = 0; i < n; i++) {
        int row = IO_R0 + (i % rows), col = (i < rows) ? 1 : 51;
        bram_value(v[i], val, sizeof(val));
        g_put(row, col, C_HEAD, "%03X", v[i]->off);
        g_put(row, col + 4, C_NORM, "%-24s", v[i]->name);
        g_put(row, col + 29, C_HIGH, "%s", val);
    }
    int r = IO_R0 + rows;
    char txt[32];
    bram_text(0x7C8, 0x1C, txt);
    g_put(r, 1, C_HEAD, "7C8");
    g_put(r, 5, C_NORM, "autoboot string");
    g_put(r++, 30, C_HIGH, "|%s|", txt);
    g_put(r, 1, C_HEAD, "746");
    g_put(r, 5, C_NORM, "serial port map");
    int k = 30;
    for (int i = 0; i < 16; i += 2, k += 5)
        g_put(r, k, C_HIGH, "%02X%02X", System.Io.bram[0x746 + i], System.Io.bram[0x747 + i]);
    r++;
    g_put(r, 1, C_DIM, "offsets from FFFE0000, 147Bug map: 000-3FF user, 400-5FF OS, 600-6C1 IOT, 6C2-73E Bug");
}

// ----------------------------------------------------------------------------
//  MMU view: TC / root pointers / TTx / MMUSR decoded, table walk of one logical address
//  (Mmu30_DebugWalk: no U / M update, ATC unchanged, cycles restored) or the ATC entries.
// ----------------------------------------------------------------------------
static bool  mmu_atc = false;           // ATC entries instead of the table walk
static bool  mmu_follow = true;         // walk of PC (code space of the current mode)
static DWORD mmu_la = 0;
static BYTE  mmu_fc = 5;
static bool  mmu_write = false;

static const char *dt_name(int dt) {
    static const char *n[4] = { "invalid", "page", "valid 4", "valid 8" };
    return n[dt & 3];
}

static void mmu_regs(int r) {
    MC680x0 *c = &Dbg_Cpu->Cpu;
    DWORD tc = c->TC.l;
    int ps = (tc >> 20) & 15, is = (tc >> 16) & 15;
    int ti[4] = { (int)((tc >> 12) & 15), (int)((tc >> 8) & 15), (int)((tc >> 4) & 15), (int)(tc & 15) };
    int sum = ps + is;
    for (int i = 0; i < 4 && ti[i]; i++) sum += ti[i];
    g_put(r, 1, C_HEAD, "TC");
    g_put(r, 6, C_HIGH, "%08X", tc);
    g_put(r, 16, (tc & 0x80000000) ? C_NORM : C_DIM, "%s SRE=%d FCL=%d PS=%d (%u KB) IS=%d TIA=%d TIB=%d TIC=%d TID=%d",
          (tc & 0x80000000) ? "enabled " : "disabled", (tc >> 25) & 1, (tc >> 24) & 1, ps,
          (ps >= 8) ? (1u << ps) >> 10 : 0, is, ti[0], ti[1], ti[2], ti[3]);
    if (sum != 32) g_put(r, 92, C_RED, "sum %d", sum);
    r++;
    for (int k = 0; k < 2; k++, r++) {
        DWORD hi = k ? c->SRP.dw1 : c->CRP.dw1, lo = k ? c->SRP.dw0 : c->CRP.dw0;
        g_put(r, 1, C_HEAD, k ? "SRP" : "CRP");
        g_put(r, 6, C_HIGH, "%08X_%08X", hi, lo);
        g_put(r, 25, C_NORM, "%s limit %04X  DT %s  %s %08X%s", (hi & 0x80000000) ? "lower" : "upper",
              (hi >> 16) & 0x7FFF, dt_name(hi & 3), ((hi & 3) == 1) ? "page base" : "table", lo & 0xFFFFFFF0,
              (k && !(tc & 0x02000000)) ? "  (unused: SRE=0)" : "");
    }
    for (int k = 0; k < 2; k++, r++) {
        DWORD tt = k ? c->TT1.l : c->TT0.l;
        DWORD base = tt >> 24, mask = (tt >> 16) & 0xFF;
        g_put(r, 1, C_HEAD, "TT%d", k);
        g_put(r, 6, C_HIGH, "%08X", tt);
        if (!(tt & 0x8000)) { g_put(r, 16, C_DIM, "disabled"); continue; }
        g_put(r, 16, C_NORM, "%08X-%08X  FC %d mask %d  %s  CI=%d",
              (base & ~mask) << 24, ((base | mask) << 24) | 0x00FFFFFF, (tt >> 4) & 7, tt & 7,
              (tt & 0x100) ? "reads and writes" : ((tt & 0x200) ? "reads only" : "writes only"), (tt >> 10) & 1);
    }
    WORD sr = c->MMUSR.w;
    g_put(r, 1, C_HEAD, "MMUSR");
    g_put(r, 7, C_HIGH, "%04X", sr);
    g_put(r, 16, C_NORM, "%s%s%s%s%s%s%sN=%d   (last PTEST)", (sr & 0x8000) ? "B " : "", (sr & 0x4000) ? "L " : "",
          (sr & 0x2000) ? "S " : "", (sr & 0x0800) ? "W " : "", (sr & 0x0400) ? "I " : "",
          (sr & 0x0200) ? "M " : "", (sr & 0x0040) ? "T " : "", sr & 7);
}

// decoded descriptor (dt and the bits that exist in its format)
static void mmu_desc(char *b, size_t len, BYTE size, DWORD d0, DWORD d1, bool indirect) {
    int dt = d0 & 3;
    bool lg = (size == 8);
    DWORD a = lg ? d1 : d0;
    int k = 0;
    if (dt == 0) { snprintf(b, len, "invalid"); return; }
    if (indirect) { snprintf(b, len, "indirect -> %08X (%s)", a & 0xFFFFFFFC, dt_name(dt)); return; }
    if (dt == 1) k = snprintf(b, len, "page %08X", a & 0xFFFFFF00);
    else         k = snprintf(b, len, "table %08X, next %s", a & 0xFFFFFFF0, (dt == 2) ? "short" : "long");
    if (lg) k += snprintf(b + k, len - (size_t)k, "  %s %04X", (d0 & 0x80000000) ? "lower" : "upper", (d0 >> 16) & 0x7FFF);
    if (lg && (d0 & 0x100)) k += snprintf(b + k, len - (size_t)k, " S");
    if (d0 & 0x04) k += snprintf(b + k, len - (size_t)k, " WP");
    if (d0 & 0x08) k += snprintf(b + k, len - (size_t)k, " U");
    if (dt == 1 && (d0 & 0x10)) k += snprintf(b + k, len - (size_t)k, " M");
    if (dt == 1 && (d0 & 0x40)) snprintf(b + k, len - (size_t)k, " CI");
}

static void mmu_walk(int r) {
    MC680x0 *c = &Dbg_Cpu->Cpu;
    DWORD la = mmu_la;
    BYTE fc = mmu_fc;
    if (mmu_follow) { la = c->PC; fc = (c->SR.sr & 0x2000) ? 6 : 2; }
    MMU30_WALKINFO w;
    Mmu30_DebugWalk(Dbg_Cpu, fc, la, mmu_write, &w);
    g_put(r, 1, C_HEAD, "walk of %08X fc %d %s%s", la, fc, mmu_write ? "write" : "read", mmu_follow ? " (PC)" : "");
    if (w.enabled && !w.tt)
        g_put(r, 40, C_DIM, "root pointer %s, descriptors as read in memory", w.srp ? "SRP" : "CRP");
    r++;
    static const char *lv[4] = { "TIA", "TIB", "TIC", "TID" };
    char d[96];
    for (int i = 0; i < w.n; i++, r++) {
        bool ind = (i + 1 < w.n) && (w.d[i + 1].step == MMU30_STEP_INDIRECT);
        const char *name = (w.d[i].step == MMU30_STEP_FC) ? "FC" : ((w.d[i].step == MMU30_STEP_INDIRECT) ? "ind" : lv[w.d[i].lvl & 3]);
        g_put(r, 3, C_NORM, "%-3s", name);
        if (w.d[i].step != MMU30_STEP_INDIRECT) g_put(r, 7, C_DIM, "[%X]", w.d[i].idx);
        g_put(r, 15, C_HEAD, "@%08X", w.d[i].addr);
        if (w.d[i].size == 8) g_put(r, 25, C_HIGH, "%08X_%08X", w.d[i].d0, w.d[i].d1);
        else                  g_put(r, 25, C_HIGH, "%08X", w.d[i].d0);
        mmu_desc(d, sizeof(d), w.d[i].size, w.d[i].d0, w.d[i].d1, ind);
        g_put(r, 44, C_NORM, "%s", d);
    }
    if (!w.enabled)      g_put(r++, 3, C_NORM, "MMU disabled (TC.E = 0): PA = LA = %08X", la);
    else if (fc == 7)    g_put(r++, 3, C_NORM, "CPU space (fc 7): not translated");
    else if (w.tt)       g_put(r++, 3, C_NORM, "transparent translation (TT0 / TT1): PA = LA = %08X", la);
    else if (w.fault) {
        const char *why = w.berr ? "bus error reading a descriptor" : (w.lim ? "limit violation" :
                          (w.sviol ? "supervisor only (S)" : "invalid descriptor"));
        g_put(r++, 3, C_RED, "fault: %s  (the ATC would get an entry with B = 1)", why);
    } else {
        static const char *ends[] = { "normal", "early termination", "indirect", "root pointer is a page", "", "", "", "", "" };
        g_put(r++, 3, C_PC, "-> PA %08X   %s%s%s%s", w.pa, ends[w.end % 9], w.wp ? "  WP" : "", w.m ? "  M" : "", w.ci ? "  CI" : "");
    }
    // ATC entry for this page (what the CPU really uses until a PFLUSH)
    if (w.enabled && !w.tt && fc != 7) {
        int ps = (c->TC.l >> 20) & 15;
        DWORD pmask = (ps >= 8) ? ((1u << ps) - 1) : 0xFF;
        MMU30_ATCINFO e;
        int found = -1;
        for (int i = 0; Mmu30_DebugAtc(Dbg_Cpu, i, &e); i++)
            if (e.v && e.fc == fc && e.lpage == (la & ~pmask)) { found = i; break; }
        if (found < 0) g_put(r, 3, C_DIM, "ATC: no entry for this page (next access: table walk)");
        else {
            g_put(r, 3, C_NORM, "ATC entry %d: %08X -> %08X%s%s%s%s", found, e.lpage, e.ppage,
                  e.b ? "  B" : "", e.wp ? "  WP" : "", e.m ? "  M" : "", e.ci ? "  CI" : "");
            if (!e.b && !w.fault && (e.ppage | (la & pmask)) != w.pa)
                g_put(r, 60, C_RED, "differs from the tables (no PFLUSH?)");
        }
    }
}

static void mmu_atc_list(int r) {
    g_put(r++, 1, C_HEAD, "ATC (22 entries, fully associative)   age = LRU ticks since last use");
    MMU30_ATCINFO e;
    int n = 0;
    while (Mmu30_DebugAtc(Dbg_Cpu, n, &e)) n++;
    int rows = (n + 1) / 2;
    for (int i = 0; i < n; i++) {
        Mmu30_DebugAtc(Dbg_Cpu, i, &e);
        int row = r + (i % rows), col = (i < rows) ? 1 : 51;
        g_put(row, col, C_DIM, "%2d", i);
        if (!e.v) { g_put(row, col + 3, C_DIM, "--"); continue; }
        g_put(row, col + 3, C_NORM, "fc%d %08X -> %08X", e.fc, e.lpage, e.ppage);
        g_put(row, col + 29, e.b ? C_RED : C_NORM, "%s%s%s%s", e.b ? "B " : "", e.wp ? "WP " : "", e.m ? "M " : "", e.ci ? "CI" : "");
        g_put(row, col + 40, C_DIM, "%u", e.age);
    }
}

static void io_mmu(void) {
    mmu_regs(IO_R0);
    if (mmu_atc) mmu_atc_list(IO_R0 + 7);
    else         mmu_walk(IO_R0 + 7);
}

// ----------------------------------------------------------------------------
//  FPU view: FPCR / FPSR decoded, FP0-FP7 raw (sign+exponent, mantissa), class and exact value
// ----------------------------------------------------------------------------
static int exc_names(char *b, size_t len, BYTE bits) {
    static const char *n[8] = { "INEX1", "INEX2", "DZ", "UNFL", "OVFL", "OPERR", "SNAN", "BSUN" };
    int k = 0;
    b[0] = 0;
    for (int i = 7; i >= 0; i--)
        if (bits & (1 << i)) k += snprintf(b + k, len - (size_t)k, "%s ", n[i]);
    if (!k) snprintf(b, len, "-");
    return k;
}

static void io_fpu(void) {
    MC68881 *f = &Dbg_Cpu->Fpu;
    int r = IO_R0;
    char b1[64], b2[64];
    g_put(r, 1, C_HEAD, "%s", System.is68882 ? "MC68882" : "MC68881");
    g_put(r, 10, C_NORM, "state %s", f->justreset ? "reset (FSAVE gives a NULL frame)" : "idle");
    if (f->busy_reg >= 0) g_put(r, 50, C_NORM, "busy: FP%d, next PC %08X", f->busy_reg, f->busy_pc);
    r++;
    if (f->pending) g_put(r, 10, C_RED, "pending exception: vector %d (taken at the next FPU instruction)", f->pending);
    else if (f->taken) g_put(r, 10, C_NORM, "exception taken: vector %d (not saved by FSAVE yet)", f->taken);
    r += 2;
    DWORD cr = f->FPCR.l, sr = f->FPSR.l;
    static const char *rnd[4] = { "to nearest", "toward zero", "toward -inf", "toward +inf" };
    static const char *prec[4] = { "extended", "single", "double", "(undefined)" };
    exc_names(b1, sizeof(b1), (BYTE)(cr >> 8));
    g_put(r, 1, C_HEAD, "FPCR");
    g_put(r, 7, C_HIGH, "%08X", cr);
    g_put(r++, 17, C_NORM, "round %s, precision %s, enabled: %s", rnd[(cr >> 4) & 3], prec[(cr >> 6) & 3], b1);
    exc_names(b1, sizeof(b1), (BYTE)(sr >> 8));
    g_put(r, 1, C_HEAD, "FPSR");
    g_put(r, 7, C_HIGH, "%08X", sr);
    g_put(r++, 17, C_NORM, "cc %s%s%s%s  quotient %c%d  EXC %s", (sr & 0x08000000) ? "N " : "", (sr & 0x04000000) ? "Z " : "",
          (sr & 0x02000000) ? "I " : "", (sr & 0x01000000) ? "NAN " : "", (sr & 0x00800000) ? '-' : '+',
          (int)((sr >> 16) & 0x7F), b1);
    {
        static const char *an[5] = { "INEX", "DZ", "UNFL", "OVFL", "IOP" };
        int k = 0;
        b2[0] = 0;
        for (int i = 4; i >= 0; i--)
            if (sr & (0x08u << i)) k += snprintf(b2 + k, sizeof(b2) - (size_t)k, "%s ", an[i]);
        g_put(r++, 17, C_NORM, "AEXC %s", k ? b2 : "-");
    }
    g_put(r, 1, C_HEAD, "FPIAR");
    g_put(r++, 7, C_HIGH, "%08X", f->FPIAR.l);
    r++;
    g_put(r++, 1, C_DIM, "reg  sign/exp mantissa          class           value (20 significant digits)");
    for (int i = 0; i < 8; i++, r++) {
        const FPX *x = &f->X[i];
        int be = x->se & 0x7FFF;
        g_put(r, 1, C_HEAD, "FP%d", i);
        g_put(r, 6, C_HIGH, "%04X %016llX", x->se, (unsigned long long)x->m);
        g_put(r, 29, C_NORM, "%-15s", fpx_class(x));
        g_put(r, 45, C_PC, "%s", fpx_cached(i, 20, x));
        if (be != 0x7FFF && x->m) g_put(r, 76, C_DIM, "2^%d", be - 16383);
    }
}

// s96: controller and state of every CPU
static void io_smp(void) {
    int r = IO_R0;
    if (Smp.n < 2) { g_put(r, 2, C_DIM, "one CPU: no controller (NCPU line of the configuration)"); return; }
    g_put(r++, 1, C_NORM, "NCPUS %d   COUNTER %llu.%06llu ms   DEVIRQ_ROUTE %08X   turn of CPU %d", Smp.n,
          (unsigned long long)(Smp.ns / 1000000), (unsigned long long)(Smp.ns % 1000000), Smp.devirq_route, Smp.turn);
    r++;
    g_put(r++, 1, C_HEAD, "CPU state PC       SR   irq  IPI  cfg  timer    ns left     exp cfg  START PC / SP / ARG");
    for (int i = 0; i < Smp.n && r < ROWS - 2; i++) {
        const SMP_CPU *p = &Smp.c[i];
        const MC680x0 *c = &Smp_Cpu(i)->Cpu;
        char left[24] = "-";
        if (p->deadline != ~(uint64_t)0)
            snprintf(left, sizeof(left), "%llu", (unsigned long long)(p->deadline > Smp.ns ? p->deadline - Smp.ns : 0));
        g_put(r++, 1, !p->run ? C_DIM : Smp_Cpu(i) == Dbg_Cpu ? C_PC : C_NORM,
              "%2d  %-5s %08X %04X  %d   %04X %04X %-8s %-11s  %d  %04X  %08X %08X %08X", i,
              !p->run ? "off" : c->state == STOP ? "STOP" : c->state == HALT ? "HALT" : "run", c->PC, c->SR.sr, c->irq.level, p->ipi,
              p->ipi_config, (p->timer_ctrl & 1) ? ((p->timer_ctrl & 2) ? "periodic" : "one-shot") : "off", left,
              p->expired, p->timer_config, p->start_pc, p->start_sp, p->start_arg);
    }
}

static void draw_io(bool parked) {
    static const char *title[] = { "", "PCC (FFFE1000)", "VMEchip (FFFE2000)", "SCC zsc0 (FFFE3000)",
                                   "SCC zsc1 (FFFE3800)", "WD33C93 (FFFE4000)", "LANCE Am7990 (FFFE1800)",
                                   "MK48T02 clock (FFFE07F8)", "BBRAM, 147Bug area (FFFE0000)",
                                   "MMU 68030 (registers, table walk, ATC)", "FPU (exact extended precision)", "SMP controller (FFFEA000)" };
    draw_disasm_at(parked, DIS_ROW, IO_CODE);    // the code stays visible (F7 in the I/O view)
    g_fill(IO_R0 - 1, C_DIM, '-');
    if (io_view == IO_MMU)
        g_put(IO_R0 - 1, 2, C_HEAD, " %s, no side effect (mmu atc | mmu addr [fc] [w]; d: back) ", title[io_view]);
    else if (io_view == IO_FPU)
        g_put(IO_R0 - 1, 2, C_HEAD, " %s (d: back to code and memory) ", title[io_view]);
    else
        g_put(IO_R0 - 1, 2, C_HEAD, " I/O registers: %s, ghost read (io: back to code and memory) ", title[io_view]);
    if (!parked) {
        g_put(IO_R0, 2, C_DIM, "(running: stop to see the registers)");
        return;
    }
    switch (io_view) {
        case IO_PCC:   io_table(pcc_regs, (int)(sizeof(pcc_regs) / sizeof(pcc_regs[0])), 0xFFFE1000, IO_PCC); break;
        case IO_VME:   io_table(vme_regs, (int)(sizeof(vme_regs) / sizeof(vme_regs[0])), 0xFFFE2000, IO_VME); break;
        case IO_SCSI:
            io_table(scsi_regs, (int)(sizeof(scsi_regs) / sizeof(scsi_regs[0])), 0xFFFE4000, IO_SCSI);
            g_put(IO_R0 + 14, 1, C_DIM, "address register %02X   (stored values: reading SCSI status would clear the interrupt)",
                  System.Io.Scsi.addr);
            break;
        case IO_SCC0:  io_scc(0); break;
        case IO_SCC1:  io_scc(1); break;
        case IO_LANCE: io_lance(); break;
        case IO_RTC:   io_rtc(); break;
        case IO_BRAM:  io_bram(); break;
        case IO_MMU:   io_mmu(); break;
        case IO_FPU:   io_fpu(); break;
        case IO_SMP:   io_smp(); break;
        default: break;
    }
}

// name of an I/O address (NULL outside the I/O space)
static const char *io_name(DWORD a, char *b, size_t len) {
    if (a - SMP_BASE < SMP_SIZE && Smp.n > 1) {             // s96: SMP controller
        static const struct { WORD off; const char *name; } reg[] = {
            { 0x000, "ID" }, { 0x004, "NCPUS" }, { 0x008, "VERSION" }, { 0x010, "IPI_PENDING" }, { 0x014, "IPI_CLEAR" },
            { 0x018, "IPI_CONFIG" }, { 0x020, "TIMER_CTRL" }, { 0x024, "TIMER_INTERVAL" }, { 0x028, "TIMER_STATUS" },
            { 0x02C, "TIMER_CONFIG" }, { 0x100, "IPI_SEND" }, { 0x110, "DEVIRQ_ROUTE" }, { 0x120, "COUNTER_LO" }, { 0x124, "COUNTER_HI" } };
        static const char *start[4] = { "START_PC", "START_SP", "START_ARG", "CPU_CTRL" };
        DWORD k = a - SMP_BASE;
        if (k >= 0x200 && k < 0x300) { snprintf(b, len, "SMP %s(%u)", start[(k >> 2) & 3], (k - 0x200) >> 4); return b; }
        for (size_t i = 0; i < sizeof(reg) / sizeof(reg[0]); i++)
            if (reg[i].off == (k & ~3u)) { snprintf(b, len, "SMP %s", reg[i].name); return b; }
        snprintf(b, len, "SMP +$%03X", k);
        return b;
    }
    if (a < 0xFFFE0000 || a > 0xFFFE4FFF)
        return NULL;
    DWORD o = a - 0xFFFE0000;
    static const char *clk[8] = { "control", "seconds", "minutes", "hours", "day", "date", "month", "year" };
    if (o < 0x1000) {                                       // BRAM (MK48T02)
        if ((o & 0xFF8) == 0x7F8) { snprintf(b, len, "RTC %s", clk[o & 7]); return b; }
        const BRFIELD *f = bram_field(o);                   // 147Bug map (800-FFF: plain storage)
        if (f == NULL) snprintf(b, len, "BRAM +$%03X", (unsigned)o);
        else if (f->size > 1) snprintf(b, len, "BRAM %s +$%X", f->name, (unsigned)(o - f->off));
        else snprintf(b, len, "BRAM %s", f->name);
        return b;
    }
    if (o < 0x1800) {                                       // PCC (repeated every 64 bytes)
        int r = (int)(o & 0x3F);
        for (size_t i = 0; i < sizeof(pcc_regs) / sizeof(pcc_regs[0]); i++)
            if (r >= pcc_regs[i].off && r < pcc_regs[i].off + pcc_regs[i].size) {
                if (pcc_regs[i].size > 1) snprintf(b, len, "PCC %s +%d", pcc_regs[i].name, r - pcc_regs[i].off);
                else snprintf(b, len, "PCC %s", pcc_regs[i].name);
                return b;
            }
        snprintf(b, len, "PCC reg $%02X", r);
        return b;
    }
    if (o < 0x2000) {                                       // LANCE
        snprintf(b, len, (o & 2) ? "LANCE RAP" : "LANCE RDP (CSR%d)", System.Io.Lance.rap & 3);
        return b;
    }
    if (o < 0x2800) {                                       // VMEchip
        int r = (int)(o & 0x3F);
        for (size_t i = 0; i < sizeof(vme_regs) / sizeof(vme_regs[0]); i++)
            if (r == vme_regs[i].off) { snprintf(b, len, "VMEchip %s", vme_regs[i].name); return b; }
        snprintf(b, len, "VMEchip reg $%02X", r);
        return b;
    }
    if (o < 0x3000) { snprintf(b, len, "printer"); return b; }
    if (o < 0x4000) {                                       // SCC: zsc0 at 3000, zsc1 at 3800
        static const char *p[4] = { "channel B control", "channel B data", "channel A control", "channel A data" };
        snprintf(b, len, "zsc%d %s", (o >= 0x3800) ? 1 : 0, p[o & 3]);
        return b;
    }
    int r = (int)(o & 0x1F);                                // WD33C93
    if ((r & 1) == 0) { snprintf(b, len, "WD33C93 address / aux status"); return b; }
    int ir = System.Io.Scsi.addr & 0x1F;
    const char *n = "?";
    for (size_t i = 0; i < sizeof(scsi_regs) / sizeof(scsi_regs[0]); i++)
        if (ir >= scsi_regs[i].off && ir < scsi_regs[i].off + scsi_regs[i].size) n = scsi_regs[i].name;
    snprintf(b, len, "WD33C93 data -> reg $%02X %s", ir, n);
    return b;
}

static long parse_disp(const char *p, const char *end) {    // "$4E", "-$4", "$FFFC"
    bool neg = false;
    if (p < end && *p == '-') { neg = true; p++; }
    if (p < end && *p == '$') p++;
    long v = 0;
    for (; p < end && isxdigit((unsigned char)*p); p++)
        v = v * 16 + (isdigit((unsigned char)*p) ? *p - '0' : (tolower((unsigned char)*p) - 'a' + 10));
    return neg ? -v : v;
}

// effective addresses in the text of a disassembled instruction: absolute .L addresses always,
// register-based modes only for the instruction at PC (current registers)
static int ea_list(const char *txt, bool live, DWORD *out, int max) {
    MC680x0 *c = &Dbg_Cpu->Cpu;
    int n = 0, sz = 2;
    const char *ops = txt;
    if (strlen(txt) > 27) ops = txt + 27;                   // mnemonic after the hex words
    const char *dot = strchr(ops, '.');
    const char *sp = strchr(ops, ' ');
    if (dot && (!sp || dot < sp)) sz = (dot[1] == 'B') ? 1 : ((dot[1] == 'L') ? 4 : 2);
    if (sp) ops = sp;
    for (const char *p = ops; *p && n < max; p++) {
        if (*p == '#') {                                    // immediate: skip the operand
            while (p[1] && p[1] != ',') p++;
            continue;
        }
        if (*p == '$' && (p == ops || p[-1] == ' ' || p[-1] == ',')) {     // absolute $XXXXXXXX.L
            const char *q = p + 1;
            DWORD v = 0;
            int k = 0;
            while (isxdigit((unsigned char)*q)) { v = v * 16 + (DWORD)(isdigit((unsigned char)*q) ? *q - '0' : (tolower((unsigned char)*q) - 'a' + 10)); q++; k++; }
            if (k >= 5 && q[0] == '.' && q[1] == 'L') out[n++] = v;
            p = q - 1;
            continue;
        }
        if (*p == '(' && live) {
            const char *e = strchr(p, ')');
            if (!e) break;
            bool pre = (p > ops && p[-1] == '-');
            // fields between the parentheses
            const char *f[4]; const char *fe[4];
            int nf = 0;
            const char *q = p + 1;
            while (q < e && nf < 4) {
                const char *cm = memchr(q, ',', (size_t)(e - q));
                if (!cm) cm = e;
                f[nf] = q; fe[nf] = cm; nf++;
                q = cm + 1;
            }
            long disp = 0;
            int ai = 0;
            if (nf >= 2) { disp = parse_disp(f[0], fe[0]); ai = 1; }
            if (nf >= 1 && (fe[ai] - f[ai]) == 2 && f[ai][0] == 'A' && isdigit((unsigned char)f[ai][1])) {
                DWORD an = c->R[8 + (f[ai][1] - '0')].l;
                DWORD ea = pre ? an - (DWORD)((sz == 1 && f[ai][1] == '7') ? 2 : sz) : an + (DWORD)disp;
                if (nf >= ai + 2) {                         // index register Xn.s*k
                    const char *x = f[ai + 1];
                    if ((x[0] == 'D' || x[0] == 'A') && isdigit((unsigned char)x[1])) {
                        DWORD xv = c->R[(x[0] == 'A' ? 8 : 0) + (x[1] - '0')].l;
                        if (x[2] == '.' && x[3] == 'W') xv = (DWORD)(SDWORD)(SWORD)(WORD)xv;
                        const char *st = memchr(x, '*', (size_t)(fe[ai + 1] - x));
                        if (st) xv *= (DWORD)(st[1] - '0');
                        ea += xv;
                    }
                }
                out[n++] = ea;
            }
            p = e;
        }
    }
    return n;
}

// an immediate equal to the base address of a device (MOVEA.L #$FFFE1000,A0, LEA ...)
static const char *imm_base(const char *txt) {
    static const struct { DWORD a; const char *n; } bases[] = {
        { 0xFFFE0000, "BRAM base" }, { 0xFFFE07F8, "RTC base" }, { 0xFFFE1000, "PCC base" },
        { 0xFFFE1800, "LANCE base" }, { 0xFFFE2000, "VMEchip base" }, { 0xFFFE2800, "printer base" },
        { 0xFFFE3000, "zsc0 base" }, { 0xFFFE3800, "zsc1 base" }, { 0xFFFE4000, "WD33C93 base" },
    };
    for (const char *p = strchr(txt, '#'); p; p = strchr(p + 1, '#')) {
        if (p[1] != '$') continue;
        DWORD v = (DWORD)strtoul(p + 2, NULL, 16);
        for (size_t i = 0; i < sizeof(bases) / sizeof(bases[0]); i++)
            if (v == bases[i].a) return bases[i].n;
    }
    return NULL;
}

static void io_annotate(int row, DWORD a, const char *text, bool live) {
    (void)a;
    DWORD ea[4];
    int n = ea_list(text, live, ea, 4);
    char line[COLS], nm[64];
    int k = 0;
    line[0] = 0;
    const char *base = imm_base(text);
    if (base)
        k += snprintf(line, sizeof(line), "; %s", base);
    const char *mn = (strlen(text) > 27) ? text + 27 : text;
    bool addr_only = !strncmp(mn, "LEA", 3) || !strncmp(mn, "PEA", 3);   // no access: an address
    for (int i = 0; i < n; i++) {
        if (io_name(ea[i], nm, sizeof(nm)) == NULL) continue;
        if (addr_only) {
            char tmp[16];
            snprintf(tmp, sizeof(tmp), "#$%08X", ea[i]);
            const char *b = imm_base(tmp);
            k += snprintf(line + k, sizeof(line) - (size_t)k, "; %s%s", b ? "" : "address of ", b ? b : nm);
        } else {
            k += snprintf(line + k, sizeof(line) - (size_t)k, "; %s", nm);
        }
    }
    if (k == 0) return;
    int col = 12 + (int)strlen(text) + 2;
    if (col < 66) col = 66;
    if (col + k > COLS) col = COLS - k;
    if (col < 40) col = 40;
    g_put(row, col, C_HEAD, "%s", line);
}

static void draw_help(void) {
    static const char *h[] = {
        "g [addr]          go (from addr)               s               stop",
        "t [n]             trace n instructions         p               proceed (over BSR/JSR/TRAP/DBcc)",
        "br [addr ...]     set breakpoints / list       nobr [addr|all] remove one / all",
        "d [addr]          disassemble from addr (until the next stop)  d   follow PC again",
        "m [addr [fc]]     memory dump (fc 1 2 5 6)     m               follow A7 again",
        "rs reg value      set D0-D7, A0-A7, PC         help, ?         this list",
        "bv [vec ...]      stop on vectors / list       nobv [vec|all]  remove one / all",
        "                  vec: number (hex) or bus addr ill zero chk priv linea linef fmt spur trap0-trap15",
        "wa addr [len] [r|w|rw]  data watchpoint       nowa [addr|all] remove one / all",
        "hist [on|off]     history view; on = record (debug loop)      d: back to disassembly",
        "hist save [file]  write the history as text (default ~/MVME/dbg_history.txt)",
        "sym [file|on|off|check]  kernel symbols (no argument: dialog)  ln expr  symbol of an address",
        "io [pcc|vme|scc0|scc1|scsi|lance|rtc|bram|smp]  I/O registers (ghost read)  io: back",
        "cpu [n | only n | all]  CPU shown and traced (F6: next) | br, bv, wa: on CPU n only | on all",
        "mmu [atc | addr [fc] [w]]  MMU registers + table walk (PC, or addr) / ATC entries  d: back",
        "fpu               FPCR / FPSR decoded, FP0-FP7 raw and exact extended value      d: back",
        "snap save|load N  whole machine to / from ~/MVME/Snapshots/N (after a load the disks are private copies)",
        "linux [go]        at the 147-Bug> prompt: load Linux in RAM, shows the G to type; go: run it",
        "numbers in hex ($, 0x); registers d0-d7 a0-a7 sp pc usp isp msp vbr; + - without spaces: pc-2 a2+d1",
        "keys: F5 stop/go  F6 next CPU  F7 trace  F8 proceed  F10 close  Up/Down history  PgUp/PgDn memory",
    };
    g_fill(DIS_ROW - 1, C_DIM, '-');
    g_put(DIS_ROW - 1, 2, C_HEAD, " help (any command closes it) ");
    for (int i = 0; i < (int)(sizeof(h) / sizeof(h[0])); i++)
        g_put(DIS_ROW + i, 1, C_HIGH, "%s", h[i]);
}

static void render(void) {
    int w, h;
    SDL_GetRenderOutputSize(ren, &w, &h);
    float cw = (float)w / COLS, ch = (float)h / ROWS;
    SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
    SDL_RenderClear(ren);
    for (int r = 0; r < ROWS; r++) {
        for (int col = 0; col < COLS; col++) {
            char k = grid[r][col];
            if (k == ' ') continue;
            const Uint8 *rgb = colors[attr[r][col]];
            SDL_SetTextureColorMod(font, rgb[0], rgb[1], rgb[2]);
            SDL_FRect src = Terminal_GlyphSrc((unsigned char)k);
            SDL_FRect dst = { col * cw, r * ch, cw, ch };
            SDL_RenderTexture(ren, font, &src, &dst);
        }
    }
    // cursor at the end of the command line
    int cc = 2 + line_len;
    if (cc < COLS) {
        SDL_SetTextureColorMod(fontI, colors[C_HIGH][0], colors[C_HIGH][1], colors[C_HIGH][2]);
        SDL_FRect src = Terminal_GlyphSrc(' ');
        SDL_FRect dst = { cc * cw, (ROWS - 1) * ch, cw, ch };
        SDL_RenderTexture(ren, fontI, &src, &dst);
    }
    SDL_RenderPresent(ren);
}

void Dbg_Draw(void) {
    int s = SDL_GetAtomicInt(&dc.state);
    if (SDL_GetAtomicInt(&sym_pending_on)) {        // file chosen in the dialog
        SDL_SetAtomicInt(&sym_pending_on, 0);
        if (is_parked()) {
            char err[1200];
            int k = sym_load(sym_pending, err, sizeof(err));
            if (k < 0) set_msg(C_RED, "%s", err);
            else set_msg(C_HIGH, "%d symbols, %d object files", k, nobjs);
        } else {
            set_msg(C_RED, "running: stop first, then sym again");
        }
    }
    if (!shown) {
        if (s == DBG_STOPPED && win == NULL)
            return;
        if (s == DBG_STOPPED)               // stopped by a breakpoint with the window closed
            Dbg_Toggle();
        else
            return;
    }
    // A new stop is detected by its sequence number, not by a RUNNING -> STOPPED transition:
    // a short run (e.g. F5 from a breakpoint inside a loop) can start and stop again between
    // two redraws (40 ms), the state is then STOPPED at both redraws.
    static int seen_seq = 0;
    int seq = SDL_GetAtomicInt(&dc.stop_seq);
    if ((s == DBG_STOPPED) && (seq != seen_seq)) {
        seen_seq = seq;
        set_msg(C_PC, "stopped: %s", dc.reason);   // replaces "running" / "trace n"
        dis_follow = true;                  // a new stop: the code pane follows PC again
        if (dc.stop_cpu >= 0) show_cpu(dc.stop_cpu);
    }

    if (Smp_Index(Dbg_Cpu) >= Smp.n) show_cpu(0);   // fewer CPUs since the last reset
    bool parked = is_parked();
    g_clear();
    draw_status();
    draw_regs();
    if (show_help) {                        // over the code and memory panes
        draw_help();
    } else if (io_view != IO_NONE) {
        draw_io(parked);
    } else {
        draw_disasm(parked);
        draw_memory(parked);
    }
    g_put(ROWS - 2, 1, msg_color, "%s", msg);
    g_put(ROWS - 1, 0, C_HIGH, "> %.*s", line_len, line);
    render();

    static char title[128], shown_title[128];
    snprintf(title, sizeof(title), "Mvme147 Debugger - %s%s%s", state_name(),
             (s == DBG_STOPPED) ? " - " : "", (s == DBG_STOPPED) ? dc.reason : "");
    if (strcmp(title, shown_title)) {
        strcpy(shown_title, title);
        SDL_SetWindowTitle(win, title);
    }
}

// ----------------------------------------------------------------------------
//  Commands
// ----------------------------------------------------------------------------
static bool reg_value(const char *t, DWORD *v) {
    MC680x0 *c = &Dbg_Cpu->Cpu;
    char n[8];
    int i;
    for (i = 0; t[i] && i < 7; i++) n[i] = (char)tolower((unsigned char)t[i]);
    n[i] = 0;
    if ((n[0] == 'd' || n[0] == 'a') && n[1] >= '0' && n[1] <= '7' && n[2] == 0) {
        *v = c->R[(n[0] == 'a' ? 8 : 0) + (n[1] - '0')].l;
        return true;
    }
    if (!strcmp(n, "sp"))  { *v = c->R[15].l; return true; }
    if (!strcmp(n, "pc"))  { *v = c->PC; return true; }
    if (!strcmp(n, "usp")) { *v = c->R[16].l; return true; }
    if (!strcmp(n, "isp")) { *v = c->R[17].l; return true; }
    if (!strcmp(n, "msp")) { *v = c->R[18].l; return true; }
    if (!strcmp(n, "vbr")) { *v = c->VBR; return true; }
    return false;
}

static bool parse_term(const char *t, DWORD *v) {
    if (reg_value(t, v))                    // a register name wins over a hex number ($a2 = 0xA2)
        return true;
    if (*t != '$' && sym_by_name(t, v))     // then a kernel symbol ($ forces hex)
        return true;
    if (*t == '$') t++;
    else if (t[0] == '0' && (t[1] == 'x' || t[1] == 'X')) t += 2;
    if (!*t) return false;
    char *end;
    unsigned long long x = strtoull(t, &end, 16);
    if (*end) return false;
    *v = (DWORD)x;
    return true;
}

// expression without spaces: term (+|- term)*, a term being a register or a hex number,
// e.g. pc-2, a2+d1, a6-$1C, sp+10 (32-bit wrap-around)
static bool parse_num(const char *t, DWORD *v) {
    char term[COLS];
    DWORD acc = 0;
    int sign = 1;
    const char *p = t;
    if (*p == '-') { sign = -1; p++; }
    else if (*p == '+') p++;
    for (;;) {
        int k = 0;
        while (*p && *p != '+' && *p != '-' && k < COLS - 1) term[k++] = *p++;
        term[k] = 0;
        DWORD x;
        if (!parse_term(term, &x))
            return false;
        acc = (sign > 0) ? acc + x : acc - x;
        if (!*p) break;
        sign = (*p == '+') ? 1 : -1;
        p++;
    }
    *v = acc;
    return true;
}

static bool need_stopped(void) {
    if (is_parked())
        return true;
    set_msg(C_RED, "running: stop first (s or F5)");
    return false;
}

// s96: the breakpoint at the PC of the CPU that stopped and of the CPU shown is passed once
static DWORD skip_mask(void) {
    return (1u << Smp_Index(Dbg_Cpu)) | (dc.stop_cpu >= 0 ? 1u << dc.stop_cpu : 0);
}

// the CPU shown executes something (trace, proceed)
static bool need_started(void) {
    int i = Smp_Index(Dbg_Cpu);
    if (Smp.c[i].run || i == 0) return true;
    set_msg(C_RED, "CPU %d is not started", i);
    return false;
}

static void dbg_go(void) {
    dc.skip = skip_mask();
    SDL_SetAtomicInt(&dc.state, DBG_RUNNING);
    set_msg(C_DIM, "running");
}

static void dbg_stop(void) {
    if (SDL_GetAtomicInt(&dc.state) != DBG_STOPPED)
        SDL_SetAtomicInt(&dc.state, DBG_STOPPING);
}

static void dbg_trace(int n) {
    if (!need_stopped() || !need_started()) return;
    dc.step_cpu = Smp_Index(Dbg_Cpu);
    dc.steps = (n < 1) ? 1 : n;
    dc.skip = skip_mask();
    SDL_SetAtomicInt(&dc.state, DBG_STEPPING);
    set_msg(C_DIM, "trace %d", dc.steps);
}

static void dbg_proceed(void) {
    if (!need_stopped() || !need_started()) return;
    MC680x0 *c = &Dbg_Cpu->Cpu;
    BYTE fc = (c->SR.sr & 0x2000) ? 6 : 2;
    BYTE op[2];
    if (dbg_code_readable(c->PC, fc) && dbg_read(c->PC, fc, op, 2)) {
        WORD w = (WORD)((op[0] << 8) | op[1]);
        bool call = ((w & 0xFF00) == 0x6100)            // BSR
                 || ((w & 0xFFC0) == 0x4E80)            // JSR
                 || ((w & 0xFFF0) == 0x4E40)            // TRAP #n
                 || (w == 0x4E76)                       // TRAPV
                 || ((w & 0xF0F8) == 0x50F8 && (w & 7) >= 2 && (w & 7) <= 4)   // TRAPcc
                 || ((w & 0xF0F8) == 0x50C8);                   // DBcc: run the loop to its end
        if (call) {
            static char buf[512];
            dc.tmp_bp = Cpu30_Disassemble(c->PC, fc, buf, false);
            dc.tmp_cpu = Smp_Index(Dbg_Cpu);
            dc.tmp_on = true;
            dc.skip = skip_mask();
            SDL_SetAtomicInt(&dc.state, DBG_RUNNING);
            set_msg(C_DIM, "proceed to %08X", dc.tmp_bp);
            return;
        }
    }
    dbg_trace(1);
}

static void bp_list(void) {
    if (dc.nbp == 0) {
        set_msg(C_DIM, "no breakpoint");
        return;
    }
    char b[COLS * 2];
    int k = snprintf(b, sizeof(b), "breakpoints:");
    for (int i = 0; i < dc.nbp; i++)
        k += snprintf(b + k, sizeof(b) - k, " %08X", dc.bp[i]);
    set_msg(C_HIGH, "%s", b);
}

static void bp_add(DWORD a) {
    if (is_bp(a)) return;
    if (dc.nbp >= DBG_MAX_BP) {
        set_msg(C_RED, "too many breakpoints (%d)", DBG_MAX_BP);
        return;
    }
    dc.bp[dc.nbp] = a;
    __atomic_store_n(&dc.nbp, dc.nbp + 1, __ATOMIC_RELEASE);
}

static void bp_remove(DWORD a) {
    // compact the table, then publish the new count (the emulation thread may read it)
    int n = dc.nbp, j = 0;
    DWORD keep[DBG_MAX_BP];
    for (int i = 0; i < n; i++)
        if (dc.bp[i] != a) keep[j++] = dc.bp[i];
    __atomic_store_n(&dc.nbp, 0, __ATOMIC_RELEASE);
    memcpy(dc.bp, keep, sizeof(DWORD) * (size_t)j);
    __atomic_store_n(&dc.nbp, j, __ATOMIC_RELEASE);
}

static int parse_vector(const char *t) {
    static const struct { const char *name; int v; } names[] = {
        { "bus", 2 }, { "addr", 3 }, { "ill", 4 }, { "zero", 5 }, { "chk", 6 }, { "trapv", 7 },
        { "priv", 8 }, { "trace", 9 }, { "linea", 10 }, { "linef", 11 }, { "fmt", 14 }, { "spur", 24 },
    };
    char l[16];
    int i;
    for (i = 0; t[i] && i < 15; i++) l[i] = (char)tolower((unsigned char)t[i]);
    l[i] = 0;
    for (size_t k = 0; k < sizeof(names) / sizeof(names[0]); k++)
        if (!strcmp(l, names[k].name)) return names[k].v;
    if (!strncmp(l, "trap", 4) && l[4]) {
        int n = atoi(l + 4);
        return (n >= 0 && n <= 15) ? 32 + n : -1;
    }
    DWORD v;
    if (parse_num(t, &v) && v < 256) return (int)v;
    return -1;
}

static void wa_list(void) {
    if (dc.nwa == 0) {
        set_msg(C_DIM, "no watchpoint");
        return;
    }
    char b[COLS * 2];
    int k = snprintf(b, sizeof(b), "watchpoints:");
    for (int i = 0; i < dc.nwa && k < (int)sizeof(b) - 24; i++)
        k += snprintf(b + k, sizeof(b) - k, " %08X+%X %s%s", dc.wa[i].addr, dc.wa[i].len,
                      dc.wa[i].r ? "r" : "", dc.wa[i].w ? "w" : "");
    set_msg(C_HIGH, "%s", b);
}

static void dbg_command(char *cmd) {
    char *tok[8];
    int n = 0;
    for (char *p = strtok(cmd, " \t"); p && n < 8; p = strtok(NULL, " \t"))
        tok[n++] = p;
    if (n == 0) return;
    for (char *p = tok[0]; *p; p++) *p = (char)tolower((unsigned char)*p);
    show_help = false;
    DWORD v;

    if (!strcmp(tok[0], "g")) {
        if (!need_stopped()) return;
        if (n > 1) {
            if (!parse_num(tok[1], &v)) { set_msg(C_RED, "bad address %s", tok[1]); return; }
            if (v & 1) { set_msg(C_RED, "odd address %08X (rs pc forces an odd PC: address error)", v); return; }
            Dbg_Cpu->Cpu.PC = v;
        }
        dbg_go();
    } else if (!strcmp(tok[0], "s")) {
        dbg_stop();
    } else if (!strcmp(tok[0], "t")) {
        DWORD k = 1;
        if (n > 1 && !parse_num(tok[1], &k)) { set_msg(C_RED, "bad count %s", tok[1]); return; }
        dbg_trace((int)k);
    } else if (!strcmp(tok[0], "p")) {
        dbg_proceed();
    } else if (!strcmp(tok[0], "br")) {
        for (int i = 1; i < n; i++) {
            if (!parse_num(tok[i], &v)) { set_msg(C_RED, "bad address %s", tok[i]); return; }
            if (v & 1) { set_msg(C_RED, "odd address %08X: no breakpoint (instructions are word aligned)", v); return; }
            bp_add(v);
        }
        bp_list();
    } else if (!strcmp(tok[0], "nobr")) {
        if (n == 1 || !strcmp(tok[1], "all")) {
            __atomic_store_n(&dc.nbp, 0, __ATOMIC_RELEASE);
        } else {
            for (int i = 1; i < n; i++) {
                if (!parse_num(tok[i], &v)) { set_msg(C_RED, "bad address %s", tok[i]); return; }
                bp_remove(v);
            }
        }
        bp_list();
    } else if (!strcmp(tok[0], "d")) {
        view_hist = false;
        io_view = IO_NONE;
        if (n == 1) {
            dis_follow = true;
        } else {
            if (!parse_num(tok[1], &v)) { set_msg(C_RED, "bad address %s", tok[1]); return; }
            dis_addr = v;
            dis_follow = false;
        }
    } else if (!strcmp(tok[0], "m")) {
        if (n == 1) {
            mem_follow = true;
            mem_fc = -1;
        } else {
            if (!parse_num(tok[1], &v)) { set_msg(C_RED, "bad address %s", tok[1]); return; }
            mem_addr = v;
            mem_follow = false;
            if (n > 2) {
                int fc = atoi(tok[2]);
                if (fc < 0 || fc > 7) { set_msg(C_RED, "bad fc %s", tok[2]); return; }
                mem_fc = fc;
            }
        }
    } else if (!strcmp(tok[0], "rs")) {
        if (!need_stopped()) return;
        if (n < 3 || !parse_num(tok[2], &v)) { set_msg(C_RED, "rs reg value"); return; }
        char r[4] = { 0 };
        for (int i = 0; i < 3 && tok[1][i]; i++) r[i] = (char)tolower((unsigned char)tok[1][i]);
        if ((r[0] == 'd' || r[0] == 'a') && r[1] >= '0' && r[1] <= '7' && r[2] == 0)
            Dbg_Cpu->Cpu.R[(r[0] == 'a' ? 8 : 0) + (r[1] - '0')].l = v;
        else if (!strcmp(r, "pc"))
            Dbg_Cpu->Cpu.PC = v;
        else { set_msg(C_RED, "rs: D0-D7, A0-A7 or PC"); return; }
        set_msg(C_DIM, "%s = %08X", tok[1], v);
    } else if (!strcmp(tok[0], "bv") || !strcmp(tok[0], "nobv")) {
        bool set = (tok[0][0] == 'b');
        if (!set && (n == 1 || !strcmp(tok[1], "all"))) {
            memset(dc.bv, 0, sizeof(dc.bv));
            n = 1;                          // nothing more to parse
        }
        for (int i = 1; i < n; i++) {
            int vec = parse_vector(tok[i]);
            if (vec < 0) { set_msg(C_RED, "bad vector %s", tok[i]); return; }
            dc.bv[vec] = set;
        }
        int k = 0, cnt = 0;
        char b[COLS * 2];
        k = snprintf(b, sizeof(b), "stop on vectors:");
        for (int v = 0; v < 256; v++)
            if (dc.bv[v]) { cnt++; if (k < COLS - 8) k += snprintf(b + k, sizeof(b) - k, " %d", v); }
        dc.nbv = cnt;
        set_msg(cnt ? C_HIGH : C_DIM, "%s", cnt ? b : "no vector stop");
    } else if (!strcmp(tok[0], "wa")) {
        if (!need_stopped()) return;
        if (n == 1) { wa_list(); return; }
        DWORD len = 1;
        bool r = true, w = true;
        if (!parse_num(tok[1], &v)) { set_msg(C_RED, "bad address %s", tok[1]); return; }
        for (int i = 2; i < n; i++) {
            if (!strcmp(tok[i], "r"))       { r = true;  w = false; }
            else if (!strcmp(tok[i], "w"))  { r = false; w = true; }
            else if (!strcmp(tok[i], "rw")) { r = true;  w = true; }
            else if (!parse_num(tok[i], &len) || len == 0) { set_msg(C_RED, "bad length %s", tok[i]); return; }
        }
        if (dc.nwa >= 8) { set_msg(C_RED, "too many watchpoints (8)"); return; }
        dc.wa[dc.nwa].addr = v;
        dc.wa[dc.nwa].len = len;
        dc.wa[dc.nwa].r = r;
        dc.wa[dc.nwa].w = w;
        dc.nwa++;
        dbg_watch_on = true;
        for (int i = 0; i < Smp.n; i++) Mem30_WatchUpdate(Smp_Cpu(i));                // mark the cached granules (emulation parked)
        wa_list();
    } else if (!strcmp(tok[0], "nowa")) {
        if (!need_stopped()) return;
        if (n == 1 || !strcmp(tok[1], "all")) {
            dc.nwa = 0;
        } else {
            if (!parse_num(tok[1], &v)) { set_msg(C_RED, "bad address %s", tok[1]); return; }
            int j = 0;
            for (int i = 0; i < dc.nwa; i++)
                if (dc.wa[i].addr != v) dc.wa[j++] = dc.wa[i];
            dc.nwa = j;
        }
        dbg_watch_on = (dc.nwa > 0);
        for (int i = 0; i < Smp.n; i++) Mem30_WatchUpdate(Smp_Cpu(i));                // unmark what is no longer watched
        wa_list();
    } else if (!strcmp(tok[0], "hist")) {
        if (n > 1 && !strcmp(tok[1], "save")) {         // hist save [file]: text dump for archiving
            if (!need_stopped()) return;
            hist_save(n > 2 ? tok[2] : "~/MVME/dbg_history.txt");
            return;
        }
        if (n > 1 && !strcmp(tok[1], "on"))  dc.hist_on = true;
        if (n > 1 && !strcmp(tok[1], "off")) dc.hist_on = false;
        view_hist = true;
        set_msg(C_DIM, "history %s (d: back to the disassembly)", dc.hist_on ? "recording" : "recorded in the debug loop only");
    } else if (!strcmp(tok[0], "sym")) {
        if (n == 2 && !strcmp(tok[1], "check")) {     // the map matches the running kernel?
            if (!need_stopped()) return;
            DWORD a;
            bool on = sym_on;
            sym_on = true;
            bool found = (nsyms > 0) && sym_by_name("version", &a);
            sym_on = on;
            if (!found) { set_msg(C_RED, "no 'version' symbol (sym file.map first)"); return; }
            char str[COLS];
            int k = 0;
            BYTE b;
            while (k < COLS - 30 && dbg_read(a + (DWORD)k, 5, &b, 1) && b >= 32 && b < 127)
                str[k++] = (char)b;
            str[k] = 0;
            if (k == 0) set_msg(C_RED, "version (%08X): not readable or empty: kernel not running, or another kernel", a);
            else set_msg(C_HIGH, "version: %s", str);
            return;
        }
        if (n == 2 && (!strcmp(tok[1], "on") || !strcmp(tok[1], "off"))) {
            if (nsyms == 0) { set_msg(C_RED, "no symbol table loaded (sym file.map)"); return; }
            sym_on = !strcmp(tok[1], "on");
            set_msg(sym_on ? C_HIGH : C_DIM, "symbols %s (%d from %s)", sym_on ? "on" : "off", nsyms, sym_file);
            return;
        }
        if (n == 1) {
            SDL_DialogFileFilter flt[] = { { "Map files", "map" }, { "All files", "*" } };
            SDL_ShowOpenFileDialog(sym_dialog_cb, NULL, win, flt, 2, sym_file[0] ? sym_file : NULL, false);
            set_msg(C_DIM, "choose the kernel .map file");
            return;
        }
        if (!need_stopped()) return;
        char path[1024] = "", err[1200];
        for (int i = 1; i < n; i++) {               // a path with spaces: tokens joined again
            if (i > 1) strncat(path, " ", sizeof(path) - strlen(path) - 1);
            strncat(path, tok[i], sizeof(path) - strlen(path) - 1);
        }
        int k = sym_load(path, err, sizeof(err));
        if (k < 0) set_msg(C_RED, "%s", err);
        else set_msg(C_HIGH, "%d symbols, %d object files", k, nobjs);
    } else if (!strcmp(tok[0], "ln")) {
        if (n < 2 || !parse_num(tok[1], &v)) { set_msg(C_RED, "ln expression"); return; }
        DWORD off;
        const char *name = sym_lookup(v, 6, &off);
        if (name) set_msg(C_HIGH, "%08X = %s+$%X", v, name, off);
        else set_msg(C_DIM, "%08X: no symbol", v);
    } else if (!strcmp(tok[0], "io")) {
        static const char *names[] = { "", "pcc", "vme", "scc0", "scc1", "scsi", "lance", "rtc", "bram" };
        if (n == 1) { io_view = IO_NONE; return; }
        for (int i = 1; i < 9; i++)
            if (!strcmp(tok[1], names[i])) { io_view = i; return; }
        if (!strcmp(tok[1], "smp")) { io_view = IO_SMP; return; }
        set_msg(C_RED, "io pcc | vme | scc0 | scc1 | scsi | lance | rtc | bram | smp");
    } else if (!strcmp(tok[0], "fpu")) {
        io_view = IO_FPU;
        show_help = false;
    } else if (!strcmp(tok[0], "mmu")) {
        io_view = IO_MMU;
        show_help = false;
        if (n == 1) { mmu_atc = false; mmu_follow = true; return; }
        if (!strcmp(tok[1], "atc")) { mmu_atc = true; return; }
        if (!parse_num(tok[1], &v)) { set_msg(C_RED, "mmu [atc | addr [fc] [w]]"); return; }
        BYTE fc = (Dbg_Cpu->Cpu.SR.sr & 0x2000) ? 5 : 1;
        bool w = false;
        for (int i = 2; i < n; i++) {
            if (!strcmp(tok[i], "w")) w = true;
            else if (tok[i][0] >= '0' && tok[i][0] <= '7' && tok[i][1] == 0) fc = (BYTE)(tok[i][0] - '0');
            else { set_msg(C_RED, "mmu addr [fc 0-7] [w]"); return; }
        }
        mmu_atc = false; mmu_follow = false; mmu_la = v; mmu_fc = fc; mmu_write = w;
    } else if (!strcmp(tok[0], "linux")) {
        if (!need_stopped()) return;
        bool go = (n > 1 && !strcmp(tok[1], "go"));
        DWORD relay;
        char m[COLS * 2];
        if (!Linux_Stage(&relay, m, sizeof(m))) { set_msg(C_RED, "%s", m); return; }
        if (go) {
            CPU0->Cpu.PC = relay;                  // the relay masks interrupts itself
            dbg_go();
        }
        set_msg(C_HIGH, "%s", m);
    } else if (!strcmp(tok[0], "snap")) {           // s94: works running or stopped (paused meanwhile)
        bool save = (n > 2 && !strcmp(tok[1], "save")), load = (n > 2 && !strcmp(tok[1], "load"));
        if (!save && !load) { set_msg(C_RED, "snap save name | snap load name   (~/MVME/Snapshots/name, or a path)"); return; }
        char m[1400];
        System_Pause();
        bool ok = save ? Snapshot_Save(tok[2], m, sizeof(m)) : Snapshot_Load(tok[2], m, sizeof(m));
        System_Resume();
        set_msg(ok ? C_HIGH : C_RED, "%s", m);
    } else if (!strcmp(tok[0], "cpu")) {            // s96
        DWORD k = 0;
        bool only = (n > 2 && !strcmp(tok[1], "only"));
        if (n > 1 && !strcmp(tok[1], "all")) {
            dc.only = -1;
        } else if (n > 1) {
            const char *t = tok[only ? 2 : 1];
            char *e;
            k = (DWORD)strtoul(t, &e, 10);
            if (*e || k >= (DWORD)Smp.n) { set_msg(C_RED, "cpu [0-%d] | cpu only n | cpu all", Smp.n - 1); return; }
            show_cpu((int)k);
            dis_follow = true;
            if (only) dc.only = (int)k;
        }
        k = (DWORD)Smp_Index(Dbg_Cpu);
        if (dc.only < 0) set_msg(C_HIGH, "CPU %u of %d shown; br, bv and wa: all the CPUs", k, Smp.n);
        else set_msg(C_HIGH, "CPU %u of %d shown; br, bv and wa: CPU %d only (cpu all: all)", k, Smp.n, dc.only);
    } else if (!strcmp(tok[0], "help") || !strcmp(tok[0], "?")) {
        show_help = true;
    } else {
        set_msg(C_RED, "unknown command %s (help)", tok[0]);
    }
}

static void run_line(void) {
    char cmd[COLS];
    memcpy(cmd, line, (size_t)line_len);
    cmd[line_len] = 0;
    if (line_len == 0) {
        if (last_cmd[0] == 't' || last_cmd[0] == 'p')   // empty line repeats trace / proceed
            strcpy(cmd, last_cmd);
        else
            return;
    } else {
        strcpy(last_cmd, cmd);
        if (hist_n == 0 || strcmp(hist[(hist_n - 1) % 16], cmd)) {
            strcpy(hist[hist_n % 16], cmd);
            hist_n++;
        }
    }
    hist_pos = hist_n;
    line_len = 0;
    dbg_command(cmd);
}

// ----------------------------------------------------------------------------
//  Window management and events (main thread)
// ----------------------------------------------------------------------------
void Dbg_Toggle(void) {
    if (win == NULL) {
        if (!SDL_CreateWindowAndRenderer("Mvme147 Debugger", 1000, 880, SDL_WINDOW_RESIZABLE, &win, &ren)) {
            fprintf(stderr, "Debugger: window: %s\n", SDL_GetError());
            win = NULL;
            return;
        }
        Terminal_FontTextures(ren, &font, &fontI);
        SDL_SetTextureScaleMode(font, SDL_SCALEMODE_LINEAR);
        SDL_SetTextureScaleMode(fontI, SDL_SCALEMODE_LINEAR);
        SDL_StartTextInput(win);
        shown = true;
        return;
    }
    if (shown) {
        SDL_HideWindow(win);
        shown = false;
        if (SDL_GetAtomicInt(&dc.state) != DBG_RUNNING)
            dbg_go();                       // closing the window resumes (breakpoints kept)
    } else {
        SDL_ShowWindow(win);
        SDL_RaiseWindow(win);
        SDL_StartTextInput(win);
        shown = true;
    }
}

bool Dbg_IsWindow(void *window) {
    return (win != NULL) && (window == (void *)win);
}

bool Dbg_Event(void *ev) {
    SDL_Event *e = (SDL_Event *)ev;
    if (win == NULL || SDL_GetWindowFromEvent(e) != win)
        return false;
    switch (e->type) {
        case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
            if (shown) Dbg_Toggle();
            break;
        case SDL_EVENT_TEXT_INPUT:
            for (const char *p = e->text.text; *p; p++)
                if (*p >= 32 && *p < 127 && line_len < COLS - 4)
                    line[line_len++] = *p;
            break;
        case SDL_EVENT_KEY_DOWN:
            switch (e->key.key) {
                case SDLK_RETURN:
                case SDLK_KP_ENTER:
                    run_line();
                    break;
                case SDLK_BACKSPACE:
                    if (line_len > 0) line_len--;
                    break;
                case SDLK_ESCAPE:
                    line_len = 0;
                    show_help = false;
                    break;
                case SDLK_UP:
                    if (hist_pos > 0 && hist_pos > hist_n - 16) {
                        hist_pos--;
                        strcpy(line, hist[hist_pos % 16]);
                        line_len = (int)strlen(line);
                    }
                    break;
                case SDLK_DOWN:
                    if (hist_pos < hist_n) {
                        hist_pos++;
                        if (hist_pos == hist_n) line_len = 0;
                        else { strcpy(line, hist[hist_pos % 16]); line_len = (int)strlen(line); }
                    }
                    break;
                case SDLK_PAGEUP:
                    mem_addr = (mem_follow ? Dbg_Cpu->Cpu.R[15].l : mem_addr) - 16 * MEM_LINES;
                    mem_follow = false;
                    break;
                case SDLK_PAGEDOWN:
                    mem_addr = (mem_follow ? Dbg_Cpu->Cpu.R[15].l : mem_addr) + 16 * MEM_LINES;
                    mem_follow = false;
                    break;
                case SDLK_F5:
                    if (SDL_GetAtomicInt(&dc.state) == DBG_STOPPED) dbg_go(); else dbg_stop();
                    break;
                case SDLK_F6:                       // s96: next CPU
                    show_cpu((Smp_Index(Dbg_Cpu) + 1) % Smp.n);
                    dis_follow = true;
                    set_msg(C_DIM, "CPU %d of %d shown", Smp_Index(Dbg_Cpu), Smp.n);
                    break;
                case SDLK_F7:
                    strcpy(last_cmd, "t");
                    dbg_trace(1);
                    break;
                case SDLK_F8:
                    strcpy(last_cmd, "p");
                    dbg_proceed();
                    break;
                case SDLK_F10:
                    Dbg_Toggle();
                    break;
                default:
                    break;
            }
            break;
        default:
            break;
    }
    return true;
}
