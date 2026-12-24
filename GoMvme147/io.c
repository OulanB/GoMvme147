//
//  io.c
//  Mvme147
//
//  Created by Olivier De Smet on 21/09/2026. & Claude
//

#include "system.h"
#include "snapshot.h"

#include <time.h>
#include <string.h>

// #define DEBUG_INT
// #define DEBUG_REGS

// #define DEBUG_BRAM
#define DEBUG_PCC
// #define DEBUG_CLOCK
// #define DEBUG_SERIAL
// #define DEBUG_PRINTER
#define DEBUG_VME
// #define DEBUG_SCSI
// #define DEBUG_LANCE

static IO *Io;

static const char *source_name[] = {
    // PCC
    "IO_INT_NONE",
    "IO_INT_ACFAIL",    // level 7    vector xxxx0000
    "IO_INT_BERR",      // level 7    vector xxxx0001
    "IO_INT_ABORT",     // level 7    vector xxxx0010
    "IO_INT_SERIAL",    // PCC level prog vector xxxx0011 or Z83C50 level ?    vector ??? see bit intext in serial_prt_int_ctrl
    "IO_INT_LANCE",     // level prog vector xxxx0100
    "IO_INT_SCSI",      // level prog vector xxxx0101
    "IO_INT_SCSI_DMA",  // level prog vector xxxx0110
    "IO_INT_PRINTER",   // level prog vector xxxx0111
    "IO_INT_TIMER1",    // level prog vector xxxx1000
    "IO_INT_TIMER2",    // level prog vector xxxx1001
    "IO_SOFT_1",        // level prog vector xxxx1010
    "IO_SOFT_2",        // level prog vector xxxx1011
    // VME
    "IO_INT_WPBERR",  // level 7    vector yyyyy111
    "IO_INT_SYSFAIL", // level 6    vector yyyyy110
    "IO_INT_SIGHP",   // level 5    vector yyyyy101
    "IO_INT_LM1",     // level 4    vector yyyyy100
    "IO_INT_IACK",    // level 3    vector yyyyy011
    "IO_INT_LM0",     // level 2    vector yyyyy010
    "IO_INT_SIGLP",   // level 1    vector yyyyy001
    "IO_VME_IRQ7",    // level 7    vector from slave
    "IO_VME_IRQ6",    // level 6    vector from slave
    "IO_VME_IRQ5",    // level 5    vector from slave
    "IO_VME_IRQ4",    // level 4    vector from slave
    "IO_VME_IRQ3",    // level 3    vector from slave
    "IO_VME_IRQ2",    // level 2    vector from slave
    "IO_VME_IRQ1",    // level 1    vector from slave
};

enum {
    CLK_CTRL = 0x7F8,
    CLK_SECONDS,
    CLK_MINUTES,
    CLK_HOURS,
    CLK_DAY,
    CLK_DATE,
    CLK_MONTH,
    CLK_YEAR
};

//
// RTC_FIXED (reproducible tests): the clock always starts at the same date
// (RTC_FIXED = seconds since 1970, UTC) and advances with emulated time
// (cycles / freq_eff) instead of host time. Use it in normal mode
// (TURBO 0): the time base is fixed there, so the result is deterministic.
//
// RTC_FIXED is set in build_options.h (directly or through TRACE_MODE). s84: the
// RTC_FIXED_DATE line of the configuration file replaces that date (e.g. a Linux
// reference whose disk has files dated after RTC_FIXED).

// clock reference time, in ms
#ifdef RTC_FIXED
static uint64_t c_last = 0;                     // System.cycles at the last call
static uint64_t ms = 0, rem = 0;                // accumulated emulated time (ms + remainder in cycles*1000)
#endif
static uint64_t rtc_now_ms(void) {
#ifdef RTC_FIXED
    uint64_t c = System.cycles;
    uint64_t f = System.freq_eff ? System.freq_eff : 1;
    if (c > c_last) {                           // monotonic even if freq_eff changes
        rem += (c - c_last) * 1000u;
        ms  += rem / f;
        rem %= f;
    }
    c_last = c;
    return ms;
#else
    return SDL_GetTicks();
#endif
}

// Year register of the MK48T02 (two BCD digits), base chosen by the RTC_BASE line of the
// configuration (System.rtcBase, any year, 0 = default 1968):
//  - 1968 (default, NetBSD/mvme68k): register = year - 1968 (0..99 -> 1968..2067); 147Bug
//    displays these two digits as is (2026 -> "58");
//  - 1970 (Linux rtc-m48t59 on MVME147): register = year - 1970 (2026 -> "56");
//  - 1900 (OS-9, usual convention): register = year % 100 (2026 -> "26"), 00-69 read as 20xx;
//  - any other base B: register = year - B, clamped to 0..99.
static int rtc_base(void) { return System.rtcBase ? System.rtcBase : 1968; }
static int rtc_reg_year(int year) {                 // real year -> register value 0..99
    int y = (rtc_base() == 1900) ? year % 100 : year - rtc_base();
    return (y < 0) ? 0 : ((y > 99) ? 99 : y);
}
static int rtc_real_year(int reg) {                 // register value -> real year
    if (rtc_base() == 1900) return (reg < 70) ? 2000 + reg : 1900 + reg;
    return rtc_base() + reg;
}

static BYTE toBCD(int v) { return (BYTE)(((v / 10) << 4) | (v % 10)); }
static int  fromBCD(BYTE v) { return (v >> 4) * 10 + (v & 0x0F); }

static void clock_sync(void) {
    time_t raw_time;
    struct tm local_time;
#ifdef RTC_FIXED
    raw_time = System.rtcFixedDate ? (time_t)System.rtcFixedDate : (time_t)RTC_FIXED;
    gmtime_r(&raw_time, &local_time);           // independent of the host time zone
#else
    time(&raw_time);
    gmtime_r(&raw_time, &local_time);
#endif
    int year = rtc_reg_year(local_time.tm_year + 1900);
    Io->bram[CLK_CTRL] = 0x00;
    Io->clk_stop    = false;
    Io->clk_seconds = toBCD(local_time.tm_sec);
    Io->clk_minutes = toBCD(local_time.tm_min);
    Io->clk_hours   = toBCD(local_time.tm_hour);
    Io->clk_day     = (BYTE)(local_time.tm_wday + 1);      // 1..7
    Io->clk_date    = toBCD(local_time.tm_mday);
    Io->clk_month   = toBCD(local_time.tm_mon + 1);        // 1..12
    Io->clk_year    = toBCD(year);
    Io->clk_update  = true;
    Io->clk_last    = rtc_now_ms();
    // registers visible immediately
    Io->bram[CLK_SECONDS] = Io->clk_seconds;
    Io->bram[CLK_MINUTES] = Io->clk_minutes;
    Io->bram[CLK_HOURS]   = Io->clk_hours;
    Io->bram[CLK_DAY]     = Io->clk_day;
    Io->bram[CLK_DATE]    = Io->clk_date;
    Io->bram[CLK_MONTH]   = Io->clk_month;
    Io->bram[CLK_YEAR]    = Io->clk_year;
    fprintf(stderr, "RTC synchronized %02x:%02x:%02x %02x/%02x/%02x (year base %d)\n",
            Io->clk_hours, Io->clk_minutes, Io->clk_seconds,
            Io->clk_date, Io->clk_month, Io->clk_year, rtc_base());
}

static int days_in_month(int month, int year) {     // month 1..12, real year
    static const BYTE dim[12] = { 31,28,31,30,31,30,31,31,30,31,30,31 };
    if (month == 2 && ((year % 4 == 0 && year % 100 != 0) || year % 400 == 0)) return 29;
    return dim[(month - 1) % 12];
}

static void incBCD(BYTE *n) {
    *n += 1;
    if ((*n & 0xF) == 0xA) {
        *n += 6;
    }
}
static void updateRTC(uint64_t now) {
    if (!Io->clk_stop) {
        while (now - Io->clk_last >= 1000L) {
            Io->clk_last += 1000L;
            incBCD(&Io->clk_seconds);
            if (Io->clk_seconds < 0x60) continue;
            Io->clk_seconds = 0x00;
            incBCD(&Io->clk_minutes);
            if (Io->clk_minutes < 0x60) continue;
            Io->clk_minutes = 0x00;
            incBCD(&Io->clk_hours);
            if (Io->clk_hours < 0x24) continue;
            Io->clk_hours = 0x00;
            if (++Io->clk_day > 7) Io->clk_day = 1;
            int year = rtc_real_year(fromBCD(Io->clk_year));
            if (fromBCD(Io->clk_date) < days_in_month(fromBCD(Io->clk_month), year)) {
                incBCD(&Io->clk_date);
                continue;
            }
            Io->clk_date = 0x01;
            incBCD(&Io->clk_month);
            if (Io->clk_month <= 0x12) continue;
            Io->clk_month = 0x01;
            incBCD(&Io->clk_year);
            if (Io->clk_year == 0xA0) Io->clk_year = 0x00;
        }
        if (Io->clk_update) {
            Io->bram[CLK_SECONDS] = Io->clk_seconds;
            Io->bram[CLK_MINUTES] = Io->clk_minutes;
            Io->bram[CLK_HOURS]   = Io->clk_hours;
            Io->bram[CLK_DAY]     = Io->clk_day;
            Io->bram[CLK_DATE]    = Io->clk_date;
            Io->bram[CLK_MONTH]   = Io->clk_month;
            Io->bram[CLK_YEAR]    = Io->clk_year;
        }
    }
}

static void clock_write(WORD reg, BYTE data) {
    switch (reg & 0xF) {
        case 0x08:  // calibration & other
#ifdef DEBUG_CLOCK
            fprintf(stderr, "CLK ctrl <- %02X\n", data);
#endif
            Io->bram[CLK_CTRL] = data;
            // R bit rising edge: the MK48T02 latches the current time into the
            // visible registers, then freezes them while R stays set. The visible
            // registers are only refreshed lazily (on reads), so refresh them now:
            // otherwise a driver that always sets R before reading (OS-9 rtclock)
            // keeps reading the time of the last read done without R.
            if (Io->clk_update && (data & 0x40))
                updateRTC(rtc_now_ms());
            Io->clk_update = ((data & 0x40) == 0);
            if (Io->clk_write && ((data & 0x80) == 0)) {
                Io->clk_seconds = Io->bram[CLK_SECONDS] & 0x7F;
                Io->clk_minutes = Io->bram[CLK_MINUTES] & 0x7F;
                Io->clk_hours = Io->bram[CLK_HOURS] & 0x3F;
                Io->clk_day = Io->bram[CLK_DAY] & 0x07;
                Io->clk_date = Io->bram[CLK_DATE] & 0x3F;
                Io->clk_month = Io->bram[CLK_MONTH] & 0x1F;
                Io->clk_year = Io->bram[CLK_YEAR];
                Io->clk_last = rtc_now_ms();
#ifdef DEBUG_CLOCK
                fprintf(stderr, "load clock %x:%x:%x %x/%x/%x\n", Io->clk_hours, Io->clk_minutes, Io->clk_seconds,
                        Io->clk_date, Io->clk_month, Io->clk_year);
#endif
            }
            Io->clk_write = ((data & 0x80) != 0);
            break;
        case 0x09:  // seconds & STOP bit
#ifdef DEBUG_CLOCK
            fprintf(stderr, "CLK secs <- %02X\n", data);
#endif
            if (Io->clk_stop && ((data & 0x80) == 0)) {
                Io->clk_last = rtc_now_ms();
            }
            Io->clk_stop = ((data & 0x80) != 0);
            Io->bram[CLK_SECONDS] = data;
            break;
        case 0x0A:  // minutes
#ifdef DEBUG_CLOCK
            fprintf(stderr, "CLK mins <- %02X\n", data);
#endif
            Io->bram[CLK_MINUTES] = data;
            break;
        case 0x0B:  // hours
#ifdef DEBUG_CLOCK
            fprintf(stderr, "CLK hrs <- %02X\n", data);
#endif
            Io->bram[CLK_HOURS] = data;
            break;
        case 0x0C:  // day & Frequency Test
#ifdef DEBUG_CLOCK
            fprintf(stderr, "CLK day <- %02X\n", data);
#endif
            Io->clk_ft = ((data & 0x40) != 0);
            Io->bram[CLK_DAY] = data;
            break;
        case 0x0D:  // date
#ifdef DEBUG_CLOCK
            fprintf(stderr, "CLK date <- %02X\n", data);
#endif
            Io->bram[CLK_DATE] = data;
            break;
        case 0x0E:  // month
#ifdef DEBUG_CLOCK
            fprintf(stderr, "CLK month <- %02X\n", data);
#endif
            Io->bram[CLK_MONTH] = data;
            break;
        case 0x0F:  // year
#ifdef DEBUG_CLOCK
            fprintf(stderr, "CLK year <- %02X\n", data);
#endif
            Io->bram[CLK_YEAR] = data;
            break;
    }
}

static BYTE clock_read(WORD reg) {
    if ((reg & 0xF) != 0x8)
        updateRTC(rtc_now_ms());
    BYTE data = 0xFF;
    switch (reg & 0xF) {
        case 0x08:  // calibration & other
            data = Io->bram[CLK_CTRL];
#ifdef DEBUG_CLOCK
            fprintf(stderr, "CLK ctrl -> %02X\n", data);
#endif
            break;
        case 0x09:  // seconds & STOP bit
            data = Io->bram[CLK_SECONDS] | (Io->clk_stop ? 0x80 : 0);
#ifdef DEBUG_CLOCK
            fprintf(stderr, "CLK secs -> %02X\n", data);
#endif
            break;
        case 0x0A:  // minutes
            data = Io->bram[CLK_MINUTES];
#ifdef DEBUG_CLOCK
            fprintf(stderr, "CLK mins -> %02X\n", data);
#endif
            break;
        case 0x0B:  // hours
            data = Io->bram[CLK_HOURS];
#ifdef DEBUG_CLOCK
            fprintf(stderr, "CLK hrs -> %02X\n", data);
#endif
            break;
        case 0x0C:  // day & Frequency Test
            data = Io->bram[CLK_DAY] | (Io->clk_ft ? 0x40 : 0);
#ifdef DEBUG_CLOCK
            fprintf(stderr, "CLK day -> %02X\n", data);
#endif
            break;
        case 0x0D:  // date
            data = Io->bram[CLK_DATE];
#ifdef DEBUG_CLOCK
            fprintf(stderr, "CLK date -> %02X\n", data);
#endif
            break;
        case 0x0E:  // month
            data = Io->bram[CLK_MONTH];
#ifdef DEBUG_CLOCK
            fprintf(stderr, "CLK month -> %02X\n", data);
#endif
            break;
        case 0x0F:  // year
            data = Io->bram[CLK_YEAR];
#ifdef DEBUG_CLOCK
            fprintf(stderr, "CLK year -> %02X\n", data);
#endif
            break;
    }
    return data;
}

void Io_Patch(void) {
    Io->bram[0x774] = (System.size_ramIN >> 24) & 0xFF; // end of onboard ram + 1
    Io->bram[0x775] = (System.size_ramIN >> 16) & 0xFF;
    Io->bram[0x776] = (System.size_ramIN >>  8) & 0xFF;
    Io->bram[0x777] = (System.size_ramIN >>  0) & 0xFF;
    DWORD addr = (System.size_ramVMEL) ? System.size_ramIN : 0;
    Io->bram[0x764] = (addr >> 24) & 0xFF; // start of offboard ram
    Io->bram[0x765] = (addr >> 16) & 0xFF;
    Io->bram[0x766] = (addr >>  8) & 0xFF;
    Io->bram[0x767] = (addr >>  0) & 0xFF;
    addr = (System.size_ramVMEL) ? System.ramMax-1 : 0;
    Io->bram[0x768] = (addr >> 24) & 0xFF; // end of offboard ram
    Io->bram[0x769] = (addr >> 16) & 0xFF;
    Io->bram[0x76A] = (addr >>  8) & 0xFF;
    Io->bram[0x76B] = (addr >>  0) & 0xFF;
}
void Io_Init(IO *ptr) {
    Io = ptr;
    Pcc_Init(&Io->Pcc);
    Lance_Init(&Io->Lance);                         // Net_Init: main.c, after the configuration
    Scsi_Init(&Io->Scsi);
    VmeChip_Init(&Io->Vme);
    Serial_Init(&Io->Serial1, &System.TermA, &System.TermB, "SCC1");
    Serial_Init(&Io->Serial2, &System.TermC, &System.TermD, "SCC2");
    clock_sync();
    Io->Prt_status.B = 0x01;  // +12V power always ok see VME147A_IH1_MVME147_Installation_and_Use_May96.pdf p.85

    Io->int_il[IO_INT_NONE]   = 0;
    Io->int_il[IO_INT_ACFAIL] = 7;
    Io->int_il[IO_INT_BERR]   = 7;
    Io->int_il[IO_INT_ABORT]  = 7;
    Io->int_il[IO_VME_IRQ1]   = 1;
    Io->int_il[IO_VME_IRQ2]   = 2;
    Io->int_il[IO_VME_IRQ3]   = 3;
    Io->int_il[IO_VME_IRQ4]   = 4;
    Io->int_il[IO_VME_IRQ5]   = 5;
    Io->int_il[IO_VME_IRQ6]   = 6;
    Io->int_il[IO_VME_IRQ7]   = 7;
    Io->int_il[IO_INT_SIGLP]  = 1;
    Io->int_il[IO_INT_LM0]    = 2;
    Io->int_il[IO_INT_IACK]   = 3;
    Io->int_il[IO_INT_LM1]    = 4;
    Io->int_il[IO_INT_SIGHP]  = 5;
    Io->int_il[IO_INT_SYSFAIL]= 6;
    Io->int_il[IO_INT_WPBERR] = 7;
    Io_IrqChanged();
    if ((Io->bram[0x778] & 0xF0) != 0x20) {
        Io->bram[0x778] = 0x21;
        Io->bram[0x779] = 0x47;
        Io->bram[0x77A] = 0x01;                  // 08:00:3E:21:47:01
    }
}

//
// Board RESET (UI): the RESET line puts the PCC, the VMEchip and the SCCs back into their
// power-up state. Otherwise the state left by NetBSD (PCC timers and interrupts armed, vectors,
// VME access, SCC) triggers interrupts or bus errors during 147Bug initialisation.
// LANCE and WD33C93: System_Reset. MK48T02 clock and BRAM: kept.
//
void Io_Reset(void) {
    int tcycles = Io->Pcc.tcycles;                  // time base kept
    int c160k = Io->Pcc.cycles160k;
    memset(&Io->Pcc.r, 0, sizeof(Io->Pcc.r));      // interrupts, timers, DMA, vectors: set to 0
    Io->Pcc.wd_count = 0;
    Io->Pcc.drq = false;
    Io->Pcc.tcycles = tcycles;
    Io->Pcc.cycles160k = c160k;
    Pcc_Init(&Io->Pcc);
    memset(&Io->Vme.r, 0, sizeof(Io->Vme.r));
    VmeChip_Init(&Io->Vme);
    Io->Serial1.r[0].w[SCC_WR9] = Io->Serial1.r[1].w[SCC_WR9] = 0x00;    // MIE = 0 (hardware RESET)
    Io->Serial2.r[0].w[SCC_WR9] = Io->Serial2.r[1].w[SCC_WR9] = 0x00;
    Serial_Reset(&Io->Serial1, 0, true);
    Serial_Reset(&Io->Serial1, 1, true);
    Serial_Reset(&Io->Serial2, 0, true);
    Serial_Reset(&Io->Serial2, 1, true);
    for (int i = 0; i < (int)(sizeof(Io->int_level) / sizeof(Io->int_level[0])); i++) {
        Io->int_level[i] = false;                   // the devices re-assert their lines
        Io->int_prev_level[i] = false;
        Io->int_enable[i] = false;                  // PCC / VMEchip masks set to 0
    }
    Io_raj_Vect_Base();                             // and Io_IrqChanged()
}

void Io_raj_Vect_Base(void) {
    Io->int_vector[IO_INT_ACFAIL]   = Io->Pcc.r.int_vect_base.b | 0x0;
    Io->int_vector[IO_INT_BERR]     = Io->Pcc.r.int_vect_base.b | 0x1;
    Io->int_vector[IO_INT_ABORT]    = Io->Pcc.r.int_vect_base.b | 0x2;
    Io->int_vector[IO_INT_SERIAL]   = Io->Pcc.r.int_vect_base.b | 0x3;
    Io->int_vector[IO_INT_LANCE]    = Io->Pcc.r.int_vect_base.b | 0x4;
    Io->int_vector[IO_INT_SCSI]     = Io->Pcc.r.int_vect_base.b | 0x5;
    Io->int_vector[IO_INT_SCSI_DMA] = Io->Pcc.r.int_vect_base.b | 0x6;
    Io->int_vector[IO_INT_PRINTER]  = Io->Pcc.r.int_vect_base.b | 0x7;
    Io->int_vector[IO_INT_TIMER1]   = Io->Pcc.r.int_vect_base.b | 0x8;
    Io->int_vector[IO_INT_TIMER2]   = Io->Pcc.r.int_vect_base.b | 0x9;
    Io->int_vector[IO_SOFT_1]       = Io->Pcc.r.int_vect_base.b | 0xA;
    Io->int_vector[IO_SOFT_2]       = Io->Pcc.r.int_vect_base.b | 0xB;
    Io_IrqChanged();
}

void Io_Clock_Sync(void) {
    clock_sync();
}

// s94: snapshot. The registers of the MK48T02 are in the IO structure: the clock goes on from the
// date of the snapshot. With RTC_FIXED the emulated time counters are saved too.
void Io_Snapshot(SNAP *s) {
#ifdef RTC_FIXED
    uint64_t v[3] = { c_last, ms, rem };
    if (Snapshot_Optional(s, "RTCFIX", v, sizeof(v)) && Snapshot_Mode(s) == SNAP_LOAD) {
        c_last = v[0]; ms = v[1]; rem = v[2];
        return;
    }
#endif
    if (Snapshot_Mode(s) == SNAP_LOAD)
        Io->clk_last = rtc_now_ms();            // time base of this process
}

static bool serial1change = false;
static bool serial2change = false;

//################
// s88 (B1): device time. Before s88 the loop added the cycles of each instruction to the
// PCC (tcycles) and LANCE (acc) counters and compared three deadlines after every
// instruction. Now it compares System.cycles with one deadline, next_event; the PCC and
// LANCE counters are brought up to date here, at the same points as before for everything
// the guest can observe:
// - after an instruction that reaches next_event (Io_Service: same order PCC, LANCE,
//   serial, SCSI as the old per-instruction code);
// - before a device register access (Io_Sync from Io_Read / Io_Write): System.cycles is
//   still the cycle count at the start of the instruction, i.e. the state the old code had
//   after the previous instruction;
// - at the start and the end of a slice (Cpu30_RunFor), for the turbo servo and the UI.
// Between two of these points no event is due, so the ticks counted late only change
// counters, exactly as the old per-tick processing did.
// This is the single door between the CPU and the devices (future SMP I/O lock).

void Io_Sync(void) {
    uint64_t d = System.cycles - Io->synced;
    if (!d) return;
    Io->synced = System.cycles;
    Io->Pcc.tcycles += (int)d;
    if (Io->Pcc.tcycles >= Io->Pcc.cycles160k)
        Pcc_DoTimers(0);                        // counts only: no overflow before next_event
    Io->Lance.acc += (SDWORD)d;
    if (Smp.n > 1) Smp_Advance(d);
}

void Io_Reschedule(void) {
    uint64_t base = Io->synced;
    uint64_t ne = Io->Serials_next;
    if (Io->Scsi.active)                        // the WD33C93 advances once per instruction
        ne = 0;
    uint64_t p = Pcc_CyclesToEvent();
    if (p != ~(uint64_t)0 && base + p < ne)
        ne = base + p;
    SDWORD l = Io->Lance.budget - Io->Lance.acc;
    uint64_t lt = base + (uint64_t)(l > 0 ? l : 0);
    if (lt < ne)
        ne = lt;
    if (Smp.n > 1) {                            // s95: timers of the SMP controller
        uint64_t t = Smp_CyclesToEvent();
        if (t != ~(uint64_t)0 && base + t < ne)
            ne = base + t;
    }
    Io->next_event = ne;
}

void Io_Service(void) {
    uint64_t now = System.cycles;
    uint64_t d = now - Io->synced;
    Io->synced = now;
    PCC *pcc = &Io->Pcc;
    pcc->tcycles += (int)d;
    if (pcc->tcycles >= pcc->cycles160k)
        Pcc_DoTimers(0);
    AM7990 *ln = &Io->Lance;
    ln->acc += (SDWORD)d;
    if (ln->acc >= ln->budget)
        Lance_DoTimers();
    if (now >= Io->Serials_next)
        Serials_Do();
    if (Io->Scsi.active)
        Scsi_DoTimer();
    if (Smp.n > 1)
        Smp_Advance(d);
    Io_Reschedule();
}

static void io_write(BYTE *dataPtr, WORD addr, BYTE s);
static void io_read(BYTE *dataPtr, WORD addr, BYTE s);

void Io_Write(BYTE *dataPtr, WORD addr, BYTE s) {
    if (addr < 0x1000) {                        // BRAM / RTC: no device time involved
        io_write(dataPtr, addr, s);
        return;
    }
    Io_Sync();
    io_write(dataPtr, addr, s);
    Io_Reschedule();
}

void Io_Read(BYTE *dataPtr, WORD addr, BYTE s) {
    if (addr + s <= 0x1000) {
        io_read(dataPtr, addr, s);
        return;
    }
    Io_Sync();
    io_read(dataPtr, addr, s);
    Io_Reschedule();
}

static void io_write(BYTE *dataPtr, WORD addr, BYTE s) {
    if (addr < 0x1000) {                                 // bram
#ifdef DEBUG_BRAM
        fprintf(stderr, "IO Bram Write %04X:%d\n", addr, s);
#endif
        addr += s - 1;
        while (s--) {
            if ((addr & 0xFF8) == 0x7F8) {
                clock_write(addr, *dataPtr);
            } else {
                Io->bram[addr] = *dataPtr;
            }
            addr--;
            dataPtr++;
        }
        return;
    }
#ifdef DEBUG_IO
    fprintf(stderr, "IO Write %04X:%d\n", addr, s);
#endif
    if ((addr & 0x7800) == 0x1800) {            // LANCE (whole 16-bit accesses)
#ifdef DEBUG_LANCE
        fprintf(stderr, "Lance write 0x%04X <- %02X %02X\n", addr, *dataPtr, *(dataPtr+1));
#endif
        Lance_Write(dataPtr, addr, s);
        return;
    }
    addr += s - 1;
    while (s--) {
        if ((addr & 0x7800) == 0x1000) {            // pcc
            Pcc_Write(addr & 0x3F, *dataPtr);
        } else if ((addr & 0x7800) == 0x2000) {     // vme bus
            VME_DBG("Vme Chip write 0x%04X <- %02X ", addr, *dataPtr);
            VmeChip_Write(addr & 0x3F, *dataPtr);
            return;
        } else if ((addr & 0x7800) == 0x2800) {     // printer
            Io->Prt_data = *dataPtr;
#ifdef DEBUG_PRINTER
            fprintf(stderr, "Printer data 0x%04X <- %02X\n", addr, Io->Prt_data);
#endif
            if (Io->Pcc.r.prt_int_ctrl.enable) {
                Io->Pcc.r.prt_int_ctrl.ackint = 1;
            }
            return;
        } else if ((addr & 0x7800) == 0x3000) {         // serial 1
#ifdef DEBUG_SERIAL
            fprintf(stderr, "Serial1 write 0x%04X <- %02X ", addr, *dataPtr);
#endif
            Serial_Write(&Io->Serial1, addr & 0x03, *dataPtr);
            serial1change = true;
        } else if ((addr & 0x7800) == 0x3800) {         // serial 2
#ifdef DEBUG_SERIAL
            fprintf(stderr, "Serial2 write 0x%04X <- %02X ", addr, *dataPtr);
#endif
            Serial_Write(&Io->Serial2, addr & 0x03, *dataPtr);
            serial2change = true;
        } else if ((addr & 0x7000) == 0x4000) {         // SCSI
            // fprintf(stderr, "Scsi write 0x%04X <- %02X\n", addr, *dataPtr);
            Scsi_Write(addr & 0x1F, *dataPtr);
        }
        dataPtr++;
        --addr;
    }
//    CPU0->Cpu.bus = BUS_ERROR;
    return;
}

static void io_read(BYTE *dataPtr, WORD addr, BYTE s) {
    if (addr + s <= 0x1000) {                                 // bram
#ifdef DEBUG_BRAM
        fprintf(stderr, "Bram read %04X:%d\n", addr, s);
#endif
        addr += s - 1;
        while (s--) {
            if ((addr & 0xFF8) == 0x7F8) {
                *dataPtr = clock_read(addr);
            } else {
                *dataPtr = Io->bram[addr];
            }
            addr--;
            dataPtr++;
        }
        return;
    }
//    fprintf(stderr, "IO Read %04X:%d\n", addr, s);
     if ((addr & 0x7800) == 0x1800) {            // LANCE
         Lance_Read(dataPtr, addr, s);
#ifdef DEBUG_LANCE
         fprintf(stderr, "Lance read 0x%04X -> %02X %02X\n", addr, *dataPtr, *(dataPtr+1));
#endif
         return;
     }
    addr += s - 1;
    while (s--) {
        if ((addr & 0x7800) == 0x1000) {            // pcc
            *dataPtr = Pcc_Read(addr & 0x3F);
        } else if ((addr & 0x7800) == 0x2000) {     // vme bus
            VME_DBG("Vme Chip read 0x%04X -> ", addr);
            *dataPtr = VmeChip_Read(addr & 0x3F);
            return;
        } else if ((addr & 0x7800) == 0x2800) {     // printer
            *dataPtr = Io->Prt_status.B;
#ifdef DEBUG_PRINTER
            fprintf(stderr, "Printer status 0x%04X -> %02X\n", addr, Io->Prt_status.B);
#endif
            return;
        } else if ((addr & 0x7800) == 0x3000) {         // serial 1
#ifdef DEBUG_SERIAL
            fprintf(stderr, "Serial1 read 0x%04X -> ", addr);
#endif
            *dataPtr = Serial_Read(&Io->Serial1, addr & 0x03);
        } else if ((addr & 0x7800) == 0x3800) {         // serial 2
#ifdef DEBUG_SERIAL
            fprintf(stderr, "Serial2 read 0x%04X -> ", addr);
#endif
            *dataPtr = Serial_Read(&Io->Serial2, addr & 0x03);
        } else if ((addr & 0x7000) == 0x4000) {         // SCSI
            // fprintf(stderr, "Scsi read 0x%04X -> ", addr);
            *dataPtr = Scsi_Read(addr & 0x1F);
        }
        dataPtr++;
        --addr;
    }
//    fprintf(stderr, "\n");
    return;
}

void Io_Write_Short(BYTE *dataPtr, WORD addr, BYTE s) {
    if (Io->Vme.r.gcsr_base_addr.gcsra == 0xF) {
        Smp_Current->Cpu.bus = BUS_ERROR;
    } else {
        fprintf(stderr, "Short I/O write at %04X GCSR at %04X\n", addr, Io->Vme.r.gcsr_base_addr.b);
        while (s--) *dataPtr++ = 0xFF;
    }
}
void Io_Read_Short(BYTE *dataPtr, WORD addr, BYTE s) {
    if (Io->Vme.r.gcsr_base_addr.gcsra == 0xF) {
        Smp_Current->Cpu.bus = BUS_ERROR;
    } else {
        fprintf(stderr, "Short I/O read at %04X GCSR at %04X\n", addr, Io->Vme.r.gcsr_base_addr.b);
    }
}

void Io_Int(INT_SOURCE inte, bool level) {
    if (inte == IO_INT_SERIAL) {     // special case ... ask for vector in serial ??
        Io->int_vector[IO_INT_SERIAL] = Pcc_Serial_Vector();
    }
    if (Io->int_level[inte] != level) {
        Io->int_prev_level[inte] = Io->int_level[inte];
        Io->int_level[inte] = level;
        Io_IrqChanged();
    }
    if (inte == IO_INT_SCSI) {
        if (level && Io->Pcc.r.scsi_int_ctrl.rstscsi) Io->Pcc.r.scsi_int_ctrl.rstint = 1;
        Io->Pcc.r.scsi_int_ctrl.instat = level ? 1 : 0;
    }
    if (inte == IO_INT_LANCE) {
        Io->Pcc.r.lan_int_ctrl.intstat = level ? 1 : 0;   // image of the INTR pin
   }
 }

//
// Interrupt input of the CPU (s89: cpu->irq). Called by the CPU loop before an instruction
// when the input changed or a level is present. The sources are only rescanned if a level,
// a mask, an IL or a vector changed since the last call (irq.changed, see Io_IrqChanged);
// otherwise the stored level is returned as is.
// Only exception: the serial vector can change without a level change
// (SCC vector modified by its state, PCC_ZSEXTERN), so it is reread every time.
//
BYTE Io_Interrupt(void) {
    CPU_IRQ *irq = &CPU0->Cpu.irq;
    if (irq->changed) {
        irq->changed = false;
        BYTE il = 0;
        INT_SOURCE src = IO_INT_NONE;
        for (INT_SOURCE i = IO_INT_ACFAIL; i <= IO_VME_IRQ1 ; i++) {
            if (Io->int_level[i] && Io->int_enable[i] && (Io->int_il[i] > il)) {
                il = Io->int_il[i];
                src = i;
                if (il == 7) break;
            }
        }
        irq->vector = (src == IO_INT_NONE) ? 0 : Io->int_vector[src];
        if (Smp.n > 1) {                        // s95: IPI and timer of CPU 0, before a device of the same level
            BYTE v = 0, l = Smp_Level(0, &v);
            if (l && l >= il) {
                il = l;
                src = IO_INT_NONE;
                irq->vector = v;
            }
        }
        irq->level = il;
        Io->irq_src = src;
    }
    if (Io->irq_src == IO_INT_SERIAL)
        irq->vector = Pcc_Serial_Vector();
    return irq->level;
}
