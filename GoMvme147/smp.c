//
//  smp.c
//  Mvme147
//
//  s95 (SMP step 2): several 68030 on the board, for a NetBSD kernel with MULTIPROCESSOR.
//
//  No MVME147 has more than one CPU. The controller is the paravirtual "virt-smp" device,
//  version 1, specified by the virt68k-smp project for the QEMU virt machine
//  (https://github.com/MelkhiorVintageComputing/virt68k-smp, doc/virt-smp-spec.md): CPU
//  identification and start, inter-processor interrupts (IPI), one timer per CPU, a global
//  nanosecond counter. Differences here:
//  - the window is at $FFFEA000 and there is no bootinfo: the kernel probes the address (bus
//    error: one CPU);
//  - device interrupts always go to CPU 0 (DEVIRQ_ROUTE is stored, without effect);
//  - the default vectors $40 / $41 are those of the PCC on this board (vector base $40): the
//    kernel has to program others in IPI_CONFIG and TIMER_CONFIG.
//
//  NCPU 1 (default): the device does not exist and nothing here is executed. NCPU n: CPU 0
//  starts alone, the others are stopped until the guest starts them; until then CPU 0 executes
//  exactly what it executes when it is alone.
//
//  All the CPUs run in the emulation thread, in turn (deterministic: snapshots and TRACE_MODE
//  work). CPU 0 keeps the time of the board: it runs SMP_QUANTUM cycles and serves the
//  devices exactly as when it is alone, then each running secondary executes as many cycles as
//  CPU 0 has just used, the board time (System.cycles) standing still. An instruction is never
//  interleaved with one of another CPU: TAS, CAS, CAS2 and the U / M updates of the table walks
//  are atomic, and the memory is sequentially consistent.
//
//  s98: with SMP_THREADS 1 each CPU has its own host thread, see "one host thread per CPU" below.
//  The turns above stay the default, and are always used while the debugger traces or has
//  breakpoints, and by the TRACE_MODE builds (the threads are not reproducible).
//

#include "system.h"

#include <string.h>
#include <pthread.h>
#include <stddef.h>
#include <sched.h>

#define IPI_CONFIG_RESET    0x4006u                 // IPL 6, vector $40
#define TIMER_CONFIG_RESET  0x4106u                 // IPL 6, vector $41
#define CONFIG_MASK         0xFF07u
#define NEVER               (~(uint64_t)0)
#define PCC_TICK_NS         6250u                   // cycles160k cycles of guest time

SMP Smp = { .n = 1 };
_Thread_local CPU30 *Smp_Current = &System.cpu0;
// s98b: each one on its own cache lines (128 bytes on Apple silicon): the registers of a CPU must not
// share a line with the end of the page cache of the previous one
static struct { _Alignas(128) CPU30 c; } secondary[SMP_MAX - 1];
static bool start_pending[SMP_MAX];                 // s98: CPU_CTRL = 1, done at the next meeting of the threads

CPU30 *Smp_Cpu(int i) { return i ? &secondary[i - 1].c : CPU0; }
int Smp_Index(const CPU30 *c30) { return c30 == CPU0 ? 0 : (int)(((const char *)c30 - (const char *)secondary) / (ptrdiff_t)sizeof(secondary[0])) + 1; }
static inline int cpu_index(const CPU30 *c30) { return c30 == CPU0 ? 0 : (int)(((const char *)c30 - (const char *)secondary) / (ptrdiff_t)sizeof(secondary[0])) + 1; }
// (atomic: with threads, the CPU i may be running)
static inline void irq_changed(int i) { __atomic_store_n(&Smp_Cpu(i)->Cpu.irq.changed, true, __ATOMIC_RELEASE); }

static bool mt_defer_start(int i);
static void mt_cancel_start(int i);
static bool mt_start_pending(int i);

static void cpu_state_reset(SMP_CPU *c) {           // all but run and START_*
    c->ipi = 0;
    c->expired = false;
    c->ipi_config = IPI_CONFIG_RESET;
    c->timer_config = TIMER_CONFIG_RESET;
    c->timer_ctrl = 0;
    c->timer_interval = 0;
    c->deadline = NEVER;
    c->counter_hi = 0;
    c->work = 0;
}

static void next_deadline(void) {
    Smp.next = NEVER;
    for (int i = 0; i < Smp.n; i++)
        if (Smp.c[i].deadline < Smp.next) Smp.next = Smp.c[i].deadline;
}

void Smp_Reset(void) {
    int n = System.ncpu;
    if (n < 1) n = 1;
    if (n > SMP_MAX) n = SMP_MAX;
    memset(&Smp, 0, sizeof(Smp));
    Smp.n = n;
    Smp.next = NEVER;
    for (int i = 0; i < SMP_MAX; i++) cpu_state_reset(&Smp.c[i]);
    Smp.c[0].run = true;
    memset(start_pending, 0, sizeof(start_pending));
    Smp_Current = CPU0;
    if (n > 1) fprintf(stderr, "SMP: %d CPUs%s, controller at %08X, CPU 0 starts alone\n", n,
                       System.smpThreads ? ", one thread each" : " in turn", SMP_BASE);
}

//################
//  start and stop
//################

static void cpu_start(int i) {
    SMP_CPU *c = &Smp.c[i];
    CPU30 *c30 = Smp_Cpu(i);
    memset(c30, 0, sizeof(*c30));
    c30->Mmu.gen = 1;                               // the empty entries of the page cache never match
    Cpu30_Reset(c30);
    c30->Cpu.PC = c->start_pc;
    c30->Cpu.R[15].l = c->start_sp;                 // A7 = ISP
    Cpu30_UpdateSSP(c30);
    c30->Cpu.R[0].l = c30->Cpu.R[8].l = c->start_arg;
    cpu_state_reset(c);
    c->run = true;
    Smp.running++;
    next_deadline();
    fprintf(stderr, "SMP: CPU %d started, PC %08X SP %08X arg %08X\n", i, c->start_pc, c->start_sp, c->start_arg);
}

static void cpu_stop(int i) {
    SMP_CPU *c = &Smp.c[i];
    c->run = false;
    cpu_state_reset(c);
    Smp.running--;
    next_deadline();
    fprintf(stderr, "SMP: CPU %d stopped, PC %08X\n", i, Smp_Cpu(i)->Cpu.PC);
}

//################
//  time and interrupts
//################

// The counter follows the time base of the PCC timers (cycles160k cycles = 6.25 us), hence the
// clock of the guest, also in turbo where cycles160k changes from one slice to the next.
void Smp_Advance(uint64_t cycles) {
    uint64_t c160k = (uint64_t)System.Io.Pcc.cycles160k;
    Smp.rem += cycles * PCC_TICK_NS;
    Smp.ns += Smp.rem / c160k;
    Smp.rem %= c160k;
    if (Smp.ns < Smp.next) return;
    for (int i = 0; i < Smp.n; i++) {
        SMP_CPU *c = &Smp.c[i];
        if (c->deadline > Smp.ns) continue;
        c->expired = true;
        irq_changed(i);
        if ((c->timer_ctrl & 2) && c->timer_interval) {     // periodic: no drift, late periods are merged
            c->deadline += ((Smp.ns - c->deadline) / c->timer_interval + 1) * c->timer_interval;
        } else {
            c->timer_ctrl &= ~1u;
            c->deadline = NEVER;
        }
    }
    next_deadline();
}

uint64_t Smp_CyclesToEvent(void) {
    if (Smp.next == NEVER) return NEVER;
    if (Smp.next <= Smp.ns) return 0;
    uint64_t c160k = (uint64_t)System.Io.Pcc.cycles160k, d = Smp.next - Smp.ns;
    if (d > 1000000000u) d = 1000000000u;                   // no overflow; early is allowed
    uint64_t need = d * c160k;
    return need <= Smp.rem ? 0 : (need - Smp.rem + PCC_TICK_NS - 1) / PCC_TICK_NS;
}

BYTE Smp_Level(int cpu, BYTE *vector) {
    const SMP_CPU *c = &Smp.c[cpu];
    BYTE level = 0;
    if (c->ipi && (c->ipi_config & 7)) {
        level = c->ipi_config & 7;
        *vector = (BYTE)(c->ipi_config >> 8);
    }
    if (c->expired && (c->timer_config & 7) > level) {
        level = c->timer_config & 7;
        *vector = (BYTE)(c->timer_config >> 8);
    }
    return level;
}

BYTE Smp_Interrupt(CPU30 *c30) {
    CPU_IRQ *irq = &c30->Cpu.irq;
    if (irq->changed) {
        irq->changed = false;
        irq->vector = 0;
        irq->level = Smp_Level(cpu_index(c30), &irq->vector);
    }
    return irq->level;
}

//################
//  registers
//################

static DWORD reg_read(int me, DWORD off) {
    SMP_CPU *c = &Smp.c[me];
    if (off >= 0x200 && off < 0x200u + 16u * (DWORD)Smp.n) {
        const SMP_CPU *t = &Smp.c[(off - 0x200) >> 4];
        switch (off & 0xC) {
            case 0x0: return t->start_pc;
            case 0x4: return t->start_sp;
            case 0x8: return t->start_arg;
            default:  return (t->run || mt_start_pending((int)((off - 0x200) >> 4))) ? 1 : 0;
        }
    }
    switch (off) {
        case 0x000: return (DWORD)me;                       // ID
        case 0x004: return (DWORD)Smp.n;                    // NCPUS
        case 0x008: return 1;                               // VERSION
        case 0x010: return c->ipi;                          // IPI_PENDING
        case 0x018: return c->ipi_config;                   // IPI_CONFIG
        case 0x020: return c->timer_ctrl;                   // TIMER_CTRL
        case 0x024: return c->timer_interval;               // TIMER_INTERVAL
        case 0x028: return c->expired ? 1 : 0;              // TIMER_STATUS
        case 0x02C: return c->timer_config;                 // TIMER_CONFIG
        case 0x110: return Smp.devirq_route;                // DEVIRQ_ROUTE
        case 0x120: c->counter_hi = (DWORD)(Smp.ns >> 32);  // COUNTER_LO
                    return (DWORD)Smp.ns;
        case 0x124: return c->counter_hi;                   // COUNTER_HI
        default:    return 0;                               // reserved
    }
}

static void reg_write(int me, DWORD off, DWORD v) {
    SMP_CPU *c = &Smp.c[me];
    if (off >= 0x200 && off < 0x200u + 16u * (DWORD)Smp.n) {
        int i = (int)((off - 0x200) >> 4);
        SMP_CPU *t = &Smp.c[i];
        switch (off & 0xC) {
            case 0x0: t->start_pc = v; break;
            case 0x4: t->start_sp = v; break;
            case 0x8: t->start_arg = v; break;
            default:
                if (i == 0) break;                          // CPU 0 cannot be stopped
                if (v == 1 && !t->run) { if (!mt_defer_start(i)) cpu_start(i); }
                else if (v == 0 && t->run) cpu_stop(i);
                else if (v == 0) mt_cancel_start(i);
                break;
        }
        return;
    }
    switch (off) {
        case 0x014:                                         // IPI_CLEAR
            c->ipi &= (WORD)~v;
            break;
        case 0x018:                                         // IPI_CONFIG
            c->ipi_config = v & CONFIG_MASK;
            break;
        case 0x020:                                         // TIMER_CTRL: the countdown starts again
            c->timer_ctrl = v & 3;
            c->deadline = ((v & 1) && c->timer_interval) ? Smp.ns + c->timer_interval : NEVER;
            next_deadline();
            break;
        case 0x024:                                         // TIMER_INTERVAL: used at the next start or period
            c->timer_interval = v;
            if (v == 0) { c->deadline = NEVER; next_deadline(); }
            break;
        case 0x028:                                         // TIMER_STATUS
            if (v & 1) c->expired = false;
            break;
        case 0x02C:                                         // TIMER_CONFIG
            c->timer_config = v & CONFIG_MASK;
            break;
        case 0x100:                                         // IPI_SEND
            for (int i = 0; i < Smp.n; i++)
                if (((v >> i) & 1) && Smp.c[i].run) {       // lost if the target is stopped
                    Smp.c[i].ipi |= (WORD)(v >> 16);
                    irq_changed(i);
                }
            return;
        case 0x110:                                         // DEVIRQ_ROUTE
            Smp.devirq_route = v & 0x0FFFFFFF;
            return;
        default:
            return;
    }
    irq_changed(me);
}

// dataPtr[0] = byte at addr + s - 1 (value of the register in the order of the host). Accesses
// other than aligned longs: read as 0, ignored on write.
void Smp_IoRead(CPU30 *c30, BYTE *dataPtr, DWORD addr, BYTE s) {
    DWORD v = 0;
    Io_Sync();
    if (s == 4 && (addr & 3) == 0) v = reg_read(cpu_index(c30), addr - SMP_BASE);
    memcpy(dataPtr, &v, s);
    Io_Reschedule();
}

void Smp_IoWrite(CPU30 *c30, BYTE *dataPtr, DWORD addr, BYTE s) {
    DWORD v;
    if (s != 4 || (addr & 3)) return;
    memcpy(&v, dataPtr, 4);
    Io_Sync();
    reg_write(cpu_index(c30), addr - SMP_BASE, v);
    Io_Reschedule();                                        // a timer may have been started
}

//################
//  scheduling
//################

//################
//  one host thread per CPU (s98)
//################
//
// All the CPUs execute the same quantum of cycles at the same time, then wait for each other (a
// "meeting"). CPU 0 runs in the emulation thread, keeps the time of the board and serves the devices
// as when it is alone; each secondary has a worker thread. So no CPU is ahead of another one by more
// than a quantum, and between two meetings nothing runs: slices, UI, RESET and snapshots work as with
// the turns.
// - The devices, the interrupt levels and this controller are protected by one recursive lock.
// - A secondary in STOP with nothing pending is not woken. While CPU 0 is in STOP, its thread also
//   executes the quantum of one busy secondary: a single busy process costs no exchange of threads.
// - The core used is the copy of cpu30_mt.c (ordered accesses, atomic operations).
// - CAS2 (and a CAS across 8 bytes) stops the other CPUs: Smp_ExclusiveBegin takes the lock, makes
//   every CPU look at its interrupts, which needs the lock, and waits until they are all quiet.

#ifndef TRACE_HASH
void Cpu30_InitOps_mt(void);                        // cpu30_mt.c
void Cpu30_RunFor_mt(CPU30 *c30, int64_t cycles, SMP_MT *mt);
void Cpu30_RunSecondary_mt(CPU30 *c30, uint64_t cycles, const bool *run, SMP_MT *mt);
#endif

static pthread_mutex_t io_mutex;
_Alignas(128) static int exclusive;                 // s98b: != 0: a CPU stops, or has stopped, the others
static SMP_MT mt[SMP_MAX];
static struct WORKER {
    pthread_t   th;
    bool        created;
    int64_t     cycles;                             // of the quantum to execute
    _Alignas(128) unsigned go;                      // incremented: execute a quantum
    _Alignas(128) unsigned done;                    // = go when it is finished
} worker[SMP_MAX];
static bool             in_threads;                 // a slice is executed by the threads
static pthread_mutex_t  park_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t   park_cond = PTHREAD_COND_INITIALIZER;
static int              parked;                     // workers asleep

static inline void relax(void) {
#if defined(__aarch64__)
    __asm volatile("isb");
#elif defined(__x86_64__) || defined(__i386__)
    __asm volatile("pause");
#endif
}

void Smp_Lock(int me) {
    if (pthread_mutex_trylock(&io_mutex) == 0) return;
    __atomic_store_n(&mt[me].quiet, true, __ATOMIC_SEQ_CST);        // waiting: nothing executed
    pthread_mutex_lock(&io_mutex);
    __atomic_store_n(&mt[me].quiet, false, __ATOMIC_SEQ_CST);
}

void Smp_Unlock(void) { pthread_mutex_unlock(&io_mutex); }

// s98b: a quantum starts and ends without the lock. All the CPUs leave a meeting at the same time: taking
// the lock there made them queue on it at every quantum. Enter and ExclusiveBegin each write their own
// flag, then read the other one (sequentially consistent): at least one of them sees the other.
void Smp_Enter(SMP_MT *m) {
    __atomic_store_n(&m->quiet, false, __ATOMIC_SEQ_CST);
    if (__builtin_expect(__atomic_load_n(&exclusive, __ATOMIC_SEQ_CST) != 0, 0)) {
        __atomic_store_n(&m->quiet, true, __ATOMIC_SEQ_CST);
        pthread_mutex_lock(&io_mutex);                              // until the end of the exclusive access
        __atomic_store_n(&m->quiet, false, __ATOMIC_SEQ_CST);
        pthread_mutex_unlock(&io_mutex);
    }
}

void Smp_Leave(SMP_MT *m) { __atomic_store_n(&m->quiet, true, __ATOMIC_SEQ_CST); }

void Smp_ExclusiveBegin(int me) {
    Smp_Lock(me);
    __atomic_add_fetch(&exclusive, 1, __ATOMIC_SEQ_CST);
    for (int i = 0; i < Smp.n; i++)
        if (i != me) irq_changed(i);
    for (int i = 0; i < Smp.n; i++)
        while (i != me && !__atomic_load_n(&mt[i].quiet, __ATOMIC_SEQ_CST)) relax();
}

void Smp_ExclusiveEnd(int me) {
    (void)me;
    __atomic_sub_fetch(&exclusive, 1, __ATOMIC_SEQ_CST);
    Smp_Unlock();
}

// A CPU may be stopped and started again while its thread still ends its last instruction: with the
// threads, a start waits for the next meeting. CPU_CTRL reads 1 meanwhile.
static bool mt_defer_start(int i) {
    if (in_threads) start_pending[i] = true;
    return in_threads;
}
static void mt_cancel_start(int i) { start_pending[i] = false; }
static bool mt_start_pending(int i) { return start_pending[i]; }

#ifndef TRACE_HASH
static void *worker_main(void *arg) {
    const int i = (int)(intptr_t)arg;
    struct WORKER *w = &worker[i];
    unsigned seen = 0;
    Smp_Current = Smp_Cpu(i);
    for (;;) {
        for (int spin = 0; __atomic_load_n(&w->go, __ATOMIC_ACQUIRE) == seen; ) {
            if (++spin < 3000) { relax(); continue; }               // short wait, then sleep
            pthread_mutex_lock(&park_mutex);
            __atomic_add_fetch(&parked, 1, __ATOMIC_SEQ_CST);
            while (__atomic_load_n(&w->go, __ATOMIC_SEQ_CST) == seen) pthread_cond_wait(&park_cond, &park_mutex);
            __atomic_sub_fetch(&parked, 1, __ATOMIC_SEQ_CST);
            pthread_mutex_unlock(&park_mutex);
        }
        seen++;
        Cpu30_RunSecondary_mt(Smp_Cpu(i), (uint64_t)w->cycles, &Smp.c[i].run, &mt[i]);
        Smp.c[i].work += mt[i].local;
        __atomic_store_n(&w->done, seen, __ATOMIC_RELEASE);
    }
    return NULL;
}

static bool cpu_ready(int i) {                      // a quantum would execute something
    const MC680x0 *c = &Smp_Cpu(i)->Cpu;
    return Smp.c[i].run && !(c->state >= STOP && (c->state == HALT || c->irq.attention == 0));
}

static void run_threads(int64_t slice) {
    static bool init = false;
    if (!init) {
        init = true;
        pthread_mutexattr_t a;
        pthread_mutexattr_init(&a);
        pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE);
        pthread_mutex_init(&io_mutex, &a);
        for (int i = 0; i < SMP_MAX; i++) { mt[i].i = i; mt[i].quiet = true; }
        Cpu30_InitOps_mt();
    }
    for (int i = 1; i < Smp.n; i++)
        if (!worker[i].created)
            worker[i].created = pthread_create(&worker[i].th, NULL, worker_main, (void *)(intptr_t)i) == 0;
    Smp.turn = 0;                                   // (a turn stopped by the debugger is not finished)
    Smp.started = false;
    Smp.local = 0;
    const uint64_t end = System.cycles + (uint64_t)slice;
    for (int i = 1; i < Smp.n; i++) Smp.c[i].work = 0;
    in_threads = true;
    while ((int64_t)(end - System.cycles) >= 0) {
        int64_t left = (int64_t)(end - System.cycles);
        if (left > SMP_MT_QUANTUM) left = SMP_MT_QUANTUM;
        bool on[SMP_MAX] = { false }, any = false;
        int  own = 0;                               // secondary executed by this thread
        if (Smp.running) {
            const bool idle0 = CPU0->Cpu.state == STOP && CPU0->Cpu.irq.attention == 0;
            for (int i = 1; i < Smp.n; i++) {
                if (!cpu_ready(i)) continue;
                if ((idle0 && !own) || !worker[i].created) {
                    if (!own) own = i;              // (no thread: one of them per quantum)
                    continue;
                }
                on[i] = any = true;
                worker[i].cycles = left;
                __atomic_add_fetch(&worker[i].go, 1, __ATOMIC_SEQ_CST);
            }
            if (any && __atomic_load_n(&parked, __ATOMIC_SEQ_CST)) {
                pthread_mutex_lock(&park_mutex);
                pthread_cond_broadcast(&park_cond);
                pthread_mutex_unlock(&park_mutex);
            }
        }
        Cpu30_RunFor_mt(CPU0, left, &mt[0]);
        if (own) {
            CPU30 *c30 = Smp_Current = Smp_Cpu(own);
            Cpu30_RunSecondary_mt(c30, (uint64_t)left, &Smp.c[own].run, &mt[own]);
            Smp.c[own].work += mt[own].local;
            Smp_Current = CPU0;
        }
        for (int i = 1; i < Smp.n; i++)
            if (on[i])
                for (int spin = 0; __atomic_load_n(&worker[i].done, __ATOMIC_ACQUIRE) != worker[i].go; )
                    if (++spin > 20000) sched_yield(); else relax();
        for (int i = 1; i < Smp.n; i++)             // meeting: nothing runs
            if (start_pending[i]) { start_pending[i] = false; if (!Smp.c[i].run) cpu_start(i); }
    }
    in_threads = false;
}
#endif

// Called instead of Cpu30_RunFor(CPU0) when the board has several CPUs, secondaries started or not.
// s96: the turns (Smp.turn, start, elapsed, local) go on from one call to the next: they do not
// depend on the slices, and a stop of the debugger in the middle of a turn changes nothing to what
// the CPUs execute afterwards.
void Smp_Run(int64_t slice, bool debug) {
#ifndef TRACE_HASH
    if (System.smpThreads && !debug) { run_threads(slice); return; }     // s98
#endif
    const uint64_t end = System.cycles + (uint64_t)slice;
    for (int i = 1; i < Smp.n; i++) Smp.c[i].work = 0;
    while ((int64_t)(end - System.cycles) >= 0) {
        if (Smp.turn == 0) {                                    // CPU 0: SMP_QUANTUM cycles
            if (!Smp.started) { Smp.start = System.cycles; Smp.started = true; }
            // s96b: never beyond the end of the slice, as with one CPU: a board reset (SYSRESET),
            // done between two slices, comes at the same instruction whatever NCPU is
            const uint64_t turn_end = Smp.start + SMP_QUANTUM;
            int64_t left = (int64_t)(turn_end - System.cycles);
            if ((int64_t)(end - turn_end) < 0) left = (int64_t)(end - System.cycles);
            if (left >= 0) {
                if (!debug) Cpu30_RunFor(CPU0, left);
                else if (Cpu30_RunForDebug(CPU0, left)) return;
            }
            if ((int64_t)(turn_end - System.cycles) >= 0) return;   // the turn goes on in the next slice
            Smp.started = false;
            Smp.elapsed = System.cycles - Smp.start;
            if (!Smp.running) continue;
            Smp.turn = 1;
            Smp.local = 0;
        }
        for (; Smp.turn < Smp.n; Smp.turn++, Smp.local = 0) {   // the others: as many cycles as it used
            SMP_CPU *c = &Smp.c[Smp.turn];
            if (!c->run) continue;
            CPU30 *c30 = Smp_Current = Smp_Cpu(Smp.turn);
            uint64_t l0 = Smp.local;
            bool stopped = Cpu30_RunSecondary(c30, Smp.elapsed, &c->run, debug);
            c->work += Smp.local - l0;
            Smp_Current = CPU0;
            if (stopped) return;
#ifdef TRACE_HASH
            Trace_MixCpu(c30);
#endif
        }
        Smp.turn = 0;
    }
}

bool Smp_Busy(uint64_t cycles) {
    if (Smp.running)
        for (int i = 1; i < Smp.n; i++)
            if (Smp.c[i].run && Smp.c[i].work * 2 > cycles) return true;
    return false;
}
