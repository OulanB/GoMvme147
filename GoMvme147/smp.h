//
//  smp.h
//  Mvme147
//
//  s95 (SMP step 2): virt-smp controller (version 1, specification of virt68k-smp) and
//  secondary CPUs, see smp.c.
//

#ifndef SMP_H
#define SMP_H

#include "types.h"

#define SMP_MAX         16                      // CPUs, limit of the controller
#define SMP_BASE        0xFFFEA000u             // register window, right after EMKM (fb.h: FB_IO_END)
#define SMP_SIZE        0x1000u
#define SMP_QUANTUM     1000                    // cycles given in turn to each CPU
#define SMP_MT_QUANTUM  100000                  // s98: with threads, cycles between two meetings of the CPUs

struct CPU30;

// one CPU, seen from the controller
typedef struct {
    bool        run;                            // CPU_CTRL: started (always true for CPU 0)
    bool        expired;                        // TIMER_STATUS
    WORD        ipi;                            // IPI_PENDING
    DWORD       ipi_config;                     // IPL bits 2..0, vector bits 15..8
    DWORD       timer_config;
    DWORD       timer_ctrl;                     // bit 0 enable, bit 1 periodic
    DWORD       timer_interval;                 // ns
    uint64_t    deadline;                       // counter value of the next expiry, ~0: none
    DWORD       counter_hi;                     // latched by a read of COUNTER_LO
    DWORD       start_pc, start_sp, start_arg;
    uint64_t    work;                           // cycles outside STOP in the current slice
} SMP_CPU;

typedef struct {
    int         n;                              // CPUs present; 1: no controller (bus error, as before s95)
    int         running;                        // secondaries started; 0: only CPU 0 executes
    DWORD       devirq_route;                   // stored only: device interrupts stay on CPU 0
    uint64_t    ns;                             // COUNTER: guest time, from the PCC time base
    uint64_t    rem;                            // remainder of the conversion
    uint64_t    next;                           // earliest deadline, ~0: none
    uint64_t    local;                          // cycles executed by the secondary in its turn (doOp30)
    // s96: turn in progress (kept between two slices)
    int         turn;                           // CPU whose turn it is
    bool        started;                        // turn of CPU 0 begun, at `start`
    uint64_t    start;
    uint64_t    elapsed;                        // cycles used by CPU 0, given to each secondary
    SMP_CPU     c[SMP_MAX];
} SMP;

extern SMP Smp;
extern _Thread_local struct CPU30 *Smp_Current; // CPU being emulated by this thread (CPU0 by default)

// s98: one host thread per CPU (SMP_THREADS 1), see smp.c. Used by the second core, cpu30_mt.c.
typedef struct SMP_MT {
    _Alignas(128) uint64_t local;               // cycles executed in the quantum (secondary)
    int         i;                              // CPU number
    _Alignas(128) bool quiet;                   // executes nothing: idle, or waits for the I/O lock
} SMP_MT;

void Smp_Lock(int me);                          // devices, interrupt levels, controller (recursive)
void Smp_Unlock(void);
void Smp_Enter(SMP_MT *mt);                     // start of a quantum (without the lock)
void Smp_Leave(SMP_MT *mt);                     // end of a quantum (without the lock)
void Smp_ExclusiveBegin(int me);                // every other CPU is stopped between two instructions,
void Smp_ExclusiveEnd(int me);                  // or waits for the I/O lock (CAS2)
// bus.c, normal core: called by cpu30_mt.c with the lock
void Bus_ReadNoMmu(struct CPU30 *c30, BYTE *dataPtr, DWORD addr, BYTE s);
void Bus_WriteNoMmu(struct CPU30 *c30, BYTE *dataPtr, DWORD addr, BYTE s);

struct CPU30 *Smp_Cpu(int i);                   // CPU 0..SMP_MAX - 1
int Smp_Index(const struct CPU30 *c30);
void Smp_Reset(void);                           // board reset: NCPU taken into account, secondaries stopped
void Smp_Run(int64_t slice, bool debug);        // slice of all the CPUs (Smp.n > 1)
bool Smp_Busy(uint64_t cycles);                 // a secondary worked for more than half of the slice

// controller side (io.c, bus.c, cpu30_exec.c), called with Smp.n > 1 only
void Smp_IoRead(struct CPU30 *c30, BYTE *dataPtr, DWORD addr, BYTE s);
void Smp_IoWrite(struct CPU30 *c30, BYTE *dataPtr, DWORD addr, BYTE s);
void Smp_Advance(uint64_t cycles);              // board time goes on: counter and timers
uint64_t Smp_CyclesToEvent(void);               // cycles to the next timer expiry, ~0: none
BYTE Smp_Level(int cpu, BYTE *vector);          // highest level asserted by the controller
BYTE Smp_Interrupt(struct CPU30 *c30);          // interrupt input of a secondary (Io_Interrupt for CPU 0)

#endif /* SMP_H */
