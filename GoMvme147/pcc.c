//
//  pcc.c
//  Mvme147
//
//  Created by Olivier De Smet on 26/10/2026. & Claude
//

#include "system.h"

static PCC *Pcc;

// #define DEBUG_TIMERS
// #define DEBUG_PRINTER
// #define DEBUG_DMA
// #define DEBUG_DMA_RW
// #define DEBUG_SCSI
// #define DEBUG_SWI
// #define DEBUG_LANCE

bool Pcc_Freq_Change(int freq) {
    bool res = false;
    if (freq) {
        Pcc->cycles160k = freq/160000;
        res = true;
    } else {
        Pcc->cycles160k = 100;
    }
    fprintf(stderr, "Timers 160Khz = %d\n", Pcc->cycles160k);
    return res;
}

void Pcc_Init(PCC *ptr) {
    Pcc = ptr;
    
    Pcc->r.gen_p_stat.pureset = 1;      // confidence hardware test at power up (Pcc_PowerUp, ligne PUTEST)
    Pcc->r.rev_level = 0x00;
}

// PURESET (register 0x29, bit 1): set to 1 at power-up; 147Bug then runs its
// confidence test (CPU, FPU, MMU) before the prompt, then clears it by writing 1.
void Pcc_PowerUp(bool test) {
    Pcc->r.gen_p_stat.pureset = test ? 1 : 0;
    fprintf(stderr, "PCC power up %s confidence hardware test\n", test ? "WITH" : "WITHOUT");
}

// ABORT button (register 0x24): bit 6 ABS = current button state; bit 7 INT = interrupt
// active, set on press (edge), cleared by software writing 1 (NetBSD: IEN | ACK);
// level 7 (NMI) if IEN (bit 3). Release only affects ABS.
void Pcc_Abort(bool pressed) {
    if (pressed && !Pcc->r.abort_int_ctrl.abort) {
        Pcc->r.abort_int_ctrl.intstat = 1;
        Io_Int(IO_INT_ABORT, true);             // filtered by IEN (int_enable)
    }
    Pcc->r.abort_int_ctrl.abort = pressed ? 1 : 0;
}

void Pcc_AbortReset(void) {
    Pcc->r.abort_int_ctrl.b = 0;
    System.Io.int_enable[IO_INT_ABORT] = false;
    Io_Int(IO_INT_ABORT, false);
    Io_IrqChanged();
}


// static DWORD dma_addr = 0;
// static DWORD dma_count = 0;

static bool dma_walk(void) {    // Table Address Function Code Register ??
    BYTE *ptr = GetPtrMEM30NOMMU(Pcc->r.table_l);
    if (ptr) {
        Pcc->r.data_adr_b[3] = *ptr++;
        Pcc->r.data_adr_b[2] = *ptr++;
        Pcc->r.data_adr_b[1] = *ptr++;
        Pcc->r.data_adr_b[0] = *ptr++;
        Pcc->r.count_b[3] = *ptr++;
        Pcc->r.count_b[2] = *ptr++;
        Pcc->r.count_b[1] = *ptr++;
        Pcc->r.count_b[0] = *ptr;
    } else {
        fprintf(stderr, "DMA Table addr out of RAM/ROM\n");
        Pcc->r.dma_ctrl_stat.twberr = 1;
        return false;
    }
#ifdef DEBUG_DMA
    fprintf(stderr, "DMA walk at %08X %08X for (%08X) %d\n", Pcc->r.table_l, Pcc->r.data_adr_l, Pcc->r.count_l, Pcc->r.count.count);
#endif
    Pcc->r.table_l += 8;
    return true;
}

void Pcc_Dma_Done(bool stop) {
    if (!stop) {
        if (Pcc->r.dma_ctrl_stat.tw) {  // table mode
            if (Pcc->r.count.l) {
                if (dma_walk()) return;
            }
        }
    }
    Pcc->r.dma_ctrl_stat.done = 1;
#ifdef DEBUG_DMA
    fprintf(stderr, "DMA INT enable %d (Io: enable %d, il %d vector 0x%02X, level %d)\n", Pcc->r.dma_int_ctrl.enable, System.Io.int_enable[IO_INT_SCSI_DMA] ? 1 : 0, System.Io.int_il[IO_INT_SCSI_DMA], System.Io.int_vector[IO_INT_SCSI_DMA], System.Io.int_level[IO_INT_SCSI_DMA] ? 1 : 0);
#endif
    if (Pcc->r.dma_int_ctrl.enable) {
        Pcc->r.dma_int_ctrl.intstat = 1;
        Io_Int(IO_INT_SCSI_DMA, true);
    }
}

static void dma_init(void) {
    if (Pcc->r.dma_ctrl_stat.tw) {  // table mode
        dma_walk();
    } else {
    }
    Pcc->r.dma_status.hd = 0;       // fake it, transfert complete at the end ...
    Pcc->r.dma_status.inc = 1;
#ifdef DEBUG_DMA
    fprintf(stderr, "DMA Init %08X for (%08X) %d\n", Pcc->r.data_adr_l, Pcc->r.count_l, Pcc->r.count.count);
#endif
}

static void Pcc_Dma_Do(void) {
    if (Pcc->r.dma_ctrl_stat.enable == 0) return;
    if (Pcc->r.dma_ctrl_stat.done == 1) return;

    if (System.Io.Scsi.drq_state) {         // want something ?
        BYTE *ptr = GetPtrMEM30NOMMU(Pcc->r.data_adr_l);
        if (Pcc->r.dma_ctrl_stat.mssm) {        // mem -> SCSI bus
            if (ptr) {
                Scsi_WriteDMA(*ptr);
#ifdef DEBUG_DMA_RW
                fprintf(stderr, "SCSI DMA read %08X -> %02X (%d)\n", Pcc->r.data_adr_l, *ptr, Pcc->r.count.count);
#endif
            } else {
#ifdef DEBUG_DMA
                fprintf(stderr, "DMA read to %08X out of RAM/ROM\n", Pcc->r.data_adr_l);
#endif
                Pcc->r.dma_ctrl_stat.twberr = 1;
                Pcc_Dma_Done(true);
            }
        } else {                                // SCSI bus -> ram
            if (RomPtrMEM30NOMMU(Pcc->r.data_adr_l)) {
#ifdef DEBUG_DMA
                fprintf(stderr, "DMA write to %08X out of RAM\n", Pcc->r.data_adr_l);
#endif
                Pcc->r.dma_ctrl_stat.dmaberr = 1;
                Pcc_Dma_Done(true);
            } else {
                *ptr = Scsi_ReadDMA();
#ifdef DEBUG_DMA_RW
                fprintf(stderr, "SCSI DMA write %08X <- %02X (%d)\n", Pcc->r.data_adr_l, *ptr, Pcc->r.count.count);
#endif
            }
        }
        Pcc->r.data_adr_l++;
        Pcc->r.count.count--;
        if (Pcc->r.count.count == 0) {
            Pcc_Dma_Done(false);
        }
    }

}

void Pcc_Write(int reg, BYTE data) {
    switch (reg & 0x3F) {
        case 0x00:      //  DMA Table address
            Pcc->r.table_b[3] = data;
#ifdef DEBUG_DMA
            fprintf(stderr, "DMA Table address0 <- %02X (%08X)\n", data, Pcc->r.table_l);
#endif
            break;
        case 0x01:      //  DMA Table address
            Pcc->r.table_b[2] = data;
#ifdef DEBUG_DMA
            fprintf(stderr, "DMA Table address1 <- %02X (%08X)\n", data, Pcc->r.table_l);
#endif
            break;
        case 0x02:      //  DMA Table address
            Pcc->r.table_b[1] = data;
#ifdef DEBUG_DMA
            fprintf(stderr, "DMA Table address2 <- %02X (%08X)\n", data, Pcc->r.table_l);
#endif
            break;
        case 0x03:      //  DMA Table address
            Pcc->r.table_b[0] = data & 0xFC;
#ifdef DEBUG_DMA
            fprintf(stderr, "DMA Table address3 <- %02X (%08X)\n", data, Pcc->r.table_l);
#endif
            break;
        case 0x04:      //  Data address
            Pcc->r.data_adr_b[3] = data;
#ifdef DEBUG_DMA
            fprintf(stderr, "DMA Data address0 <- %02X (%08X)\n", data, Pcc->r.data_adr_l);
#endif
            break;
        case 0x05:      //  Data address
            Pcc->r.data_adr_b[2] = data;
#ifdef DEBUG_DMA
            fprintf(stderr, "DMA Data address1 <- %02X (%08X)\n", data, Pcc->r.data_adr_l);
#endif
            break;
        case 0x06:      //  Data address
            Pcc->r.data_adr_b[1] = data;
#ifdef DEBUG_DMA
            fprintf(stderr, "DMA Data address2 <- %02X (%08X)\n", data, Pcc->r.data_adr_l);
#endif
            break;
        case 0x07:      //  Data address
            Pcc->r.data_adr_b[0] = data;
#ifdef DEBUG_DMA
            fprintf(stderr, "DMA Data address3 <- %02X (%08X)\n", data, Pcc->r.data_adr_l);
#endif
            break;
        case 0x08:      //  Link & DFC
            Pcc->r.count_b[3] = data & 0x87;
#ifdef DEBUG_DMA
            fprintf(stderr, "DMA DFC <- %02X (%08X)\n", data, Pcc->r.count_l);
#endif
            break;
        case 0x09:      //  Byte count
            Pcc->r.count_b[2] = data;
#ifdef DEBUG_DMA
            fprintf(stderr, "DMA Byte count0 <- %02X (%08X)\n", data, Pcc->r.count.count);
#endif
            break;
        case 0x0A:      //  Byte count
            Pcc->r.count_b[1] = data;
#ifdef DEBUG_DMA
            fprintf(stderr, "DMA Byte count1 <- %02X (%08X)\n", data, Pcc->r.count.count);
#endif
            break;
        case 0x0B:      //  Byte count
            Pcc->r.count_b[0] = data;
#ifdef DEBUG_DMA
            fprintf(stderr, "DMA Byte count2 <- %02X (%08X)\n", data, Pcc->r.count.count);
#endif
            break;
        case 0x0C:      //  Data holding register
            Pcc->r.data_hold_b[3] = data;
#ifdef DEBUG_DMA
            fprintf(stderr, "DMA Data holding reg0 <- %02X (%08X)\n", data, Pcc->r.data_hold_l);
#endif
            break;
        case 0x0D:      //  Data holding register
            Pcc->r.data_hold_b[2] = data;
#ifdef DEBUG_DMA
            fprintf(stderr, "DMA Data holding reg1 <- %02X (%08X)\n", data, Pcc->r.data_hold_l);
#endif
            break;
        case 0x0E:      //  Data holding register
            Pcc->r.data_hold_b[1] = data;
#ifdef DEBUG_DMA
            fprintf(stderr, "DMA Data holding reg2 <- %02X (%08X)\n", data, Pcc->r.data_hold_l);
#endif
            break;
        case 0x0F:      //  Data holding register
            Pcc->r.data_hold_b[0] = data;
#ifdef DEBUG_DMA
            fprintf(stderr, "DMA Data holding reg3 <- %02X (%08X)\n", data, Pcc->r.data_hold_l);
#endif
            break;
        case 0x10:      //  Timer 1 preload
            Pcc->r.timer1_preload_b[1] = data;
            if (Pcc->r.timer1_ctrl.enable == 0) Pcc->r.timer1_count_w = Pcc->r.timer1_preload_w;
#ifdef DEBUG_TIMERS
            fprintf(stderr, "Timer 1 preload <- %04X\n", Pcc->r.timer1_preload_w);
#endif
            break;
        case 0x11:      //  Timer 1 preload
            Pcc->r.timer1_preload_b[0] = data;
            break;
        case 0x12:      //  Timer 1 count
            Pcc->r.timer1_count_b[1] = data;
#ifdef DEBUG_TIMERS
            fprintf(stderr, "Timer 1 count <- %04X\n", Pcc->r.timer1_count_w);
#endif
            break;
        case 0x13:      //  Timer 1 count
            Pcc->r.timer1_count_b[0] = data;
            break;
        case 0x14:      //  Timer 2 preload
            Pcc->r.timer2_preload_b[1] = data;
            if (Pcc->r.timer2_ctrl.enable == 0) Pcc->r.timer2_count_w = Pcc->r.timer2_preload_w;
#ifdef DEBUG_TIMERS
            fprintf(stderr, "Timer 2 preload <- %04X\n", Pcc->r.timer2_preload_w);
#endif
            break;
        case 0x15:      //  Timer 2 preload
            Pcc->r.timer2_preload_b[0] = data;
            break;
        case 0x16:      //  Timer 2 count
            Pcc->r.timer2_count_b[1] = data;
#ifdef DEBUG_TIMERS
            fprintf(stderr, "Timer 2 count <- %04X\n", Pcc->r.timer2_count_w);
#endif
            break;
        case 0x17:      //  Timer 2 count
            Pcc->r.timer2_count_b[0] = data;
            break;
        case 0x18:      //  Timer 1 interrupt control
            Pcc->r.timer1_int_ctrl.b &= 0x80;
            Pcc->r.timer1_int_ctrl.b |= data & 0x0F;
            if (data & 0x80) {
                Pcc->r.timer1_int_ctrl.intstat = 0;
                Io_Int(IO_INT_TIMER1, false);
            }
            if (!Pcc->r.timer1_int_ctrl.enable) Pcc->r.timer1_int_ctrl.intstat = 0;
#ifdef DEBUG_TIMERS
            fprintf(stderr, "Timer 1 interrupt control <- %02X\n", Pcc->r.timer1_int_ctrl.b);
#endif
            System.Io.int_enable[IO_INT_TIMER1] = Pcc->r.timer1_int_ctrl.enable;
            System.Io.int_il[IO_INT_TIMER1] = Pcc->r.timer1_int_ctrl.il;
            break;
        case 0x19:      //  Timer 1 control
            if (data & 0x04) {
                Pcc->r.timer1_ctrl.clrovf = 0;
                Pcc->r.timer1_ctrl.ovf = 0;
            }
            Pcc->r.timer1_ctrl.b &= 0xF0;
            Pcc->r.timer1_ctrl.b |= data & 0x03;
            if (Pcc->r.timer1_ctrl.enable == 0) Pcc->r.timer1_count_w = Pcc->r.timer1_preload_w;
#ifdef DEBUG_TIMERS
            fprintf(stderr, "Timer 1 control <- %02X\n", Pcc->r.timer1_ctrl.b);
#endif
            break;
        case 0x1A:      //  Timer 2 interrupt control
            Pcc->r.timer2_int_ctrl.b &= 0x80;
            Pcc->r.timer2_int_ctrl.b |= data & 0x0F;
            if (data & 0x80) {
                Pcc->r.timer2_int_ctrl.intstat = 0;
                Io_Int(IO_INT_TIMER2, false);
            }
#ifdef DEBUG_TIMERS
            fprintf(stderr, "Timer 2 interrupt control <- %02X\n", Pcc->r.timer2_int_ctrl.b);
#endif
            System.Io.int_enable[IO_INT_TIMER2] = Pcc->r.timer2_int_ctrl.enable;
            System.Io.int_il[IO_INT_TIMER2] = Pcc->r.timer2_int_ctrl.il;
            break;
        case 0x1B:      //  Timer 2 control
            if (data & 0x04) {
                Pcc->r.timer2_ctrl.clrovf = 0;
                Pcc->r.timer2_ctrl.ovf = 0;
            }
            Pcc->r.timer2_ctrl.b &= 0xF0;
            Pcc->r.timer2_ctrl.b |= data & 0x03;
            if (Pcc->r.timer2_ctrl.enable == 0) Pcc->r.timer2_count_w = Pcc->r.timer2_preload_w;
#ifdef DEBUG_TIMERS
            fprintf(stderr, "Timer 2 control <- %02X\n", Pcc->r.timer2_ctrl.b);
#endif
            break;
        case 0x1C:      //  AC Fail interrupt control
            Pcc->r.ac_fail_int_ctrl.enable = (data & 0x08) ? 1 : 0;
            if (data & 0x80) Pcc->r.ac_fail_int_ctrl.intstat = 0;
            fprintf(stderr, "AC Fail interrupt control <- %02X\n", Pcc->r.ac_fail_int_ctrl.b);
            System.Io.int_enable[IO_INT_ACFAIL] = Pcc->r.ac_fail_int_ctrl.enable;
            break;
        case 0x1D:      //  Watchdog interrupt control todo
            Pcc->r.wdog_timer_ctrl.b &= data & 0x08;
            Pcc->r.wdog_timer_ctrl.b |= data & 0xF5;
            if (data & 2) { // clear watchdog
                Pcc->r.wdog_timer_ctrl.wdclr = 0;
                Pcc->wd_count = 0;
            }
            if (data & 8) { // clear time-out
                Pcc->r.wdog_timer_ctrl.wdto = 0;
            }
            fprintf(stderr, "Watchdog interrupt control <- %02X\n", Pcc->r.wdog_timer_ctrl.b);
            break;
        case 0x1E:      //  Printer interrupt control
            if (data & 0x20) Pcc->r.prt_int_ctrl.ackint = 0;            // clear when writing 1 to it
            if ((data & 0x08) == 0) Pcc->r.prt_int_ctrl.ackint = 0;     // clear when Int disable
            if (data & 0x40) Pcc->r.prt_int_ctrl.fltint = 0;
            if ((data & 0x08) == 0) Pcc->r.prt_int_ctrl.fltint = 0;
            if ((data & 0x08) && !Pcc->r.prt_int_ctrl.enable) Pcc->r.prt_int_ctrl.ackint = 1;   // to pass bugrom test
            Pcc->r.prt_int_ctrl.b &= 0xE0;
            Pcc->r.prt_int_ctrl.b |= data & 0x1F;
            System.Io.int_enable[IO_INT_PRINTER] = Pcc->r.prt_int_ctrl.enable;
            System.Io.int_il[IO_INT_PRINTER] = Pcc->r.prt_int_ctrl.il;
#ifdef DEBUG_PRINTER
            fprintf(stderr, "Printer interrupt control <- %02X : %02X\n", data, Pcc->r.prt_int_ctrl.b);
#endif
            break;
        case 0x1F:      //  Printer control
            Pcc->r.prt_ctrl.b = data & 0x0F;
#ifdef DEBUG_PRINTER
            fprintf(stderr, "Printer control <- %02X\n", Pcc->r.prt_ctrl.b);
#endif
            break;
        case 0x20:      //  DMA interrupt control
            Pcc->r.dma_int_ctrl.b &= 0x80;
            Pcc->r.dma_int_ctrl.b |= data & 0x0F;
            System.Io.int_enable[IO_INT_SCSI_DMA] = Pcc->r.dma_int_ctrl.enable;
            System.Io.int_il[IO_INT_SCSI_DMA] = Pcc->r.dma_int_ctrl.il;
            if ((data & 0x80) || ((data & 0x08) == 0)) {
                Pcc->r.dma_int_ctrl.intstat = 0;
                Io_Int(IO_INT_SCSI_DMA, false);
            }
#ifdef DEBUG_DMA
            fprintf(stderr, "DMA interrupt control <- %02X\n", Pcc->r.dma_int_ctrl.b);
#endif
            
            break;
        case 0x21:      //  DMA control & status
            if ((data & 0x01) == 0) {                       // DMA disable
                Pcc->r.dma_ctrl_stat.b = 0x00;
                Pcc->r.dma_ctrl_stat.b |= data & 0x07;
                Pcc->r.dma_status.b = 0x00;                 // clear
            } else {
                if (Pcc->r.dma_ctrl_stat.enable == 0) {  // raising edge DMA enable
                    Pcc->r.dma_ctrl_stat.b = data & 0x07;
                    dma_init();
                } else {
                    Pcc->r.dma_ctrl_stat.b &= 0xF8;
                    Pcc->r.dma_ctrl_stat.b |= data & 0x07;
                }
            }
#ifdef DEBUG_DMA
            fprintf(stderr, "DMA control & status <- %02X\n", Pcc->r.dma_ctrl_stat.b);
#endif
            break;
        case 0x22:      //  Bus error interrupt control
            if (data & 0x80) Pcc->r.bus_err_int_ctrl.intstat = 0;
            Pcc->r.bus_err_int_ctrl.enable = (data & 8) ? 1 : 0;
            System.Io.int_enable[IO_INT_BERR] = Pcc->r.bus_err_int_ctrl.enable;
            fprintf(stderr, "Bus error interrupt control <- %02X\n", Pcc->r.bus_err_int_ctrl.b);
            break;
        case 0x23:      //  DMA status  read only
            break;
        case 0x24:      //  Abort interrupt control
            System.Io.int_enable[IO_INT_ABORT] = (data & 0x08) != 0;
            if (data & 0x80) {                  // acknowledge: the line drops (otherwise no edge on the next press)
                Pcc->r.abort_int_ctrl.intstat = 0;
                Io_Int(IO_INT_ABORT, false);
            }
            Pcc->r.abort_int_ctrl.enable = (data & 8) ? 1 : 0;
            System.Io.int_enable[IO_INT_ABORT] = Pcc->r.abort_int_ctrl.enable;
            fprintf(stderr, "Abort interrupt control <- %02X\n", Pcc->r.abort_int_ctrl.b);
            break;
        case 0x25:      //  Table address function control
            Pcc->r.tbl_ad_fct_ctrl.b = data & 0x7;
            fprintf(stderr, "Table address function control <- %02X\n", Pcc->r.tbl_ad_fct_ctrl.b);
            break;
        case 0x26:      //  Serial interrupt control
            Pcc->r.serial_int_ctrl.b &= 0x80;
            Pcc->r.serial_int_ctrl.b |= data & 0x1F;
//            fprintf(stderr, "Serial interrupt control <- %02X\n", Pcc->r.serial_int_ctrl.b);
            System.Io.int_enable[IO_INT_SERIAL] = Pcc->r.serial_int_ctrl.enable;
            System.Io.int_il[IO_INT_SERIAL] = Pcc->r.serial_int_ctrl.il;
            break;
        case 0x27:      //  General purpose control
            Pcc->r.gen_p_ctrl.b = data;
//            fprintf(stderr, "General purpose control <- %02X\n", Pcc->r.gen_p_ctrl.b);
            break;
        case 0x28:      //  Lan interrupt control
            Pcc->r.lan_int_ctrl.b &= 0x80;
            Pcc->r.lan_int_ctrl.b |= data & 0x0F;
//            fprintf(stderr, "Lan interrupt control <- %02X\n", Pcc->r.lan_int_ctrl.b);
            System.Io.int_enable[IO_INT_LANCE] = Pcc->r.lan_int_ctrl.enable;
            System.Io.int_il[IO_INT_LANCE] = Pcc->r.lan_int_ctrl.il;
            break;
        case 0x29:      //  General purpose status
            if (data & 1) Pcc->r.gen_p_stat.parerr = 0;
            if (data & 2) Pcc->r.gen_p_stat.pureset = 0;
//            fprintf(stderr, "General purpose status <- %02X\n", Pcc->r.gen_p_stat.b);
            break;
        case 0x2A:      //  Scsi interrupt control
            if (data & 0x40) Pcc->r.scsi_int_ctrl.rstint = 0;
            if ((data & 0x08) == 0) Pcc->r.scsi_int_ctrl.rstint = 0;
            Pcc->r.scsi_int_ctrl.b &= 0xE0;
            Pcc->r.scsi_int_ctrl.b |= data & 0x1F;
            if (Pcc->r.scsi_int_ctrl.enable && Pcc->r.scsi_int_ctrl.rstscsi)
                Pcc->r.scsi_int_ctrl.rstint = 1;
            // bit 7 = image of the WD33C93 IRQ line (read-only, cannot be cleared)
            Pcc->r.scsi_int_ctrl.instat = System.Io.int_level[IO_INT_SCSI] ? 1 : 0;
            Pcc->r.scsi_int_ctrl.scsirst = Pcc->r.scsi_int_ctrl.rstscsi;
            System.Io.int_enable[IO_INT_SCSI] = Pcc->r.scsi_int_ctrl.enable;
            System.Io.int_il[IO_INT_SCSI] = Pcc->r.scsi_int_ctrl.il;
#ifdef DEBUG_SCSI
            fprintf(stderr, "Scsi interrupt control <- %02X\n", Pcc->r.scsi_int_ctrl.b);
#endif
//            if (Pcc->r.scsi_int_ctrl.b == 0x08) CPU0->Cpu.desassOk = true;
            break;
        case 0x2B:      //  Slave base address
            Pcc->r.slave_base_adr.b = data;
//            fprintf(stderr, "Slave base address <- %02X\n", Pcc->r.slave_base_adr.b);
            break;
        case 0x2C:      //  SW interrupt 1 control
            Pcc->r.sw_int1_ctrl.b &= 0x80;
            Pcc->r.sw_int1_ctrl.b |= data & 0x0F;
            System.Io.int_enable[IO_SOFT_1] = Pcc->r.sw_int1_ctrl.enable;
            System.Io.int_il[IO_SOFT_1] = Pcc->r.sw_int1_ctrl.il;
            if (data & 0x80) {
                Pcc->r.sw_int1_ctrl.intstat = 0;
                Io_Int(IO_SOFT_1, false);
            }
            if (data & 0x08) {
                Pcc->r.sw_int1_ctrl.intstat = 1;
                Io_Int(IO_SOFT_1, true);
            }
#ifdef DEBUG_SWI
            fprintf(stderr, "SW interrupt 1 control <- %02X\n", Pcc->r.sw_int1_ctrl.b);
#endif
            break;
        case 0x2D:      //  Interrupt vector base
            Pcc->r.int_vect_base.b = data & 0xF0;
            // fprintf(stderr, "Interrupt vector base <- %02X\n", Pcc->r.int_vect_base.b);
            Io_raj_Vect_Base();
            break;
        case 0x2E:      //  SW interrupt 2 control
            Pcc->r.sw_int2_ctrl.b &= 0x80;
            Pcc->r.sw_int2_ctrl.b |= data & 0x0F;
            System.Io.int_enable[IO_SOFT_2] = Pcc->r.sw_int2_ctrl.enable;
            System.Io.int_il[IO_SOFT_2] = Pcc->r.sw_int2_ctrl.il;
            if (data & 0x80) {
                Pcc->r.sw_int2_ctrl.intstat = 0;
                Io_Int(IO_SOFT_2, false);
            }
            if (data & 0x08) {
                Pcc->r.sw_int2_ctrl.intstat = 1;
                Io_Int(IO_SOFT_2, true);
            }
#ifdef DEBUG_SWI
            fprintf(stderr, "SW interrupt 2 control <- %02X\n", Pcc->r.sw_int2_ctrl.b);
#endif
            break;
        case 0x2F:      //  revision level Read only
            break;
    }
    Io_IrqChanged();       // masks / IL / vectors may have changed
}

BYTE Pcc_Read(int reg) {
    BYTE data = 0xFF;
    switch (reg & 0x3F) {
        case 0x00:      //  DMA Table address
            data = Pcc->r.table_b[3];
#ifdef DEBUG_DMA
            fprintf(stderr, "DMA table address0 -> %02X (%08X)\n", data, Pcc->r.table_l);
#endif
            break;
        case 0x01:      //  DMA Table address
            data = Pcc->r.table_b[2];
#ifdef DEBUG_DMA
            fprintf(stderr, "DMA table address1 -> %02X (%08X)\n", data, Pcc->r.table_l);
#endif
            break;
        case 0x02:      //  DMA Table address
            data = Pcc->r.table_b[1];
#ifdef DEBUG_DMA
            fprintf(stderr, "DMA table address2 -> %02X (%08X)\n", data, Pcc->r.table_l);
#endif
            break;
        case 0x03:      //  DMA Table address
            data = Pcc->r.table_b[0];
#ifdef DEBUG_DMA
            fprintf(stderr, "DMA table address3 -> %02X (%08X)\n", data, Pcc->r.table_l);
#endif
            break;
        case 0x04:      //  Data address
            data = Pcc->r.data_adr_b[3];
#ifdef DEBUG_DMA
            fprintf(stderr, "DMA Data address0 -> %02X (%08X)\n", data, Pcc->r.data_adr_l);
#endif
            break;
        case 0x05:      //  Data address
            data = Pcc->r.data_adr_b[2];
#ifdef DEBUG_DMA
            fprintf(stderr, "DMA Data address1 -> %02X (%08X)\n", data, Pcc->r.data_adr_l);
#endif
            break;
        case 0x06:      //  Data address
            data = Pcc->r.data_adr_b[1];
#ifdef DEBUG_DMA
            fprintf(stderr, "DMA Data address2 -> %02X (%08X)\n", data, Pcc->r.data_adr_l);
#endif
            break;
        case 0x07:      //  Data address
            data = Pcc->r.data_adr_b[0];
#ifdef DEBUG_DMA
            fprintf(stderr, "DMA Data address3 -> %02X (%08X)\n", data, Pcc->r.data_adr_l);
#endif
            break;
        case 0x08:      //  Link & DFC
            data = Pcc->r.count_b[3];
#ifdef DEBUG_DMA
            fprintf(stderr, "DMA Link & DFC -> %02X\n", data);
#endif
            break;
        case 0x09:      //  Byte count
            data = Pcc->r.count_b[2];
#ifdef DEBUG_DMA
            fprintf(stderr, "DMA Byte count0 -> %02X (%06X)\n", data, Pcc->r.count.count);
#endif
            break;
        case 0x0A:      //  Byte count
            data = Pcc->r.count_b[1];
#ifdef DEBUG_DMA
            fprintf(stderr, "DMA Byte count1 -> %02X (%06X)\n", data, Pcc->r.count.count);
#endif
            break;
        case 0x0B:      //  Byte count
            data = Pcc->r.count_b[0];
#ifdef DEBUG_DMA
            fprintf(stderr, "DMA Byte count2 -> %02X (%06X)\n", data, Pcc->r.count.count);
#endif
            break;
        case 0x0C:      //  Data holding register
            data = Pcc->r.data_hold_b[3];
#ifdef DEBUG_DMA
            fprintf(stderr, "DMA Data Hold0 -> %02X\n", data);
#endif
            break;
        case 0x0D:      //  Data holding register
            data = Pcc->r.data_hold_b[2];
#ifdef DEBUG_DMA
            fprintf(stderr, "DMA Data Hold1 -> %02X\n", data);
#endif
            break;
        case 0x0E:      //  Data holding register
            data = Pcc->r.data_hold_b[1];
#ifdef DEBUG_DMA
            fprintf(stderr, "DMA Data Hold2 -> %02X\n", data);
#endif
            break;
        case 0x0F:      //  Data holding register
            data = Pcc->r.data_hold_b[0];
#ifdef DEBUG_DMA
            fprintf(stderr, "DMA Data Hold3 -> %02X\n", data);
#endif
            break;
        case 0x10:      //  Timer 1 preload
            data = Pcc->r.timer1_preload_b[1];
            break;
        case 0x11:      //  Timer 1 preload
            data = Pcc->r.timer1_preload_b[0];
#ifdef DEBUG_TIMERS
            fprintf(stderr, "Timer 1 preload -> %04X\n", Pcc->r.timer1_preload_w);
#endif
            break;
        case 0x12:      //  Timer 1 count
            data = Pcc->r.timer1_count_b[1];
            break;
        case 0x13:      //  Timer 1 count
            data = Pcc->r.timer1_count_b[0];
#ifdef DEBUG_TIMERS
            fprintf(stderr, "Timer 1 count -> %04X\n", Pcc->r.timer1_count_w);
#endif
            break;
        case 0x14:      //  Timer 2 preload
            data = Pcc->r.timer2_preload_b[1];
            break;
        case 0x15:      //  Timer 2 preload
            data = Pcc->r.timer2_preload_b[0];
#ifdef DEBUG_TIMERS
            fprintf(stderr, "Timer 2 preload -> %04X\n", Pcc->r.timer2_preload_w);
#endif
            break;
        case 0x16:      //  Timer 2 count
            data = Pcc->r.timer2_count_b[1];
            break;
        case 0x17:      //  Timer 2 count
            data = Pcc->r.timer2_count_b[0];
#ifdef DEBUG_TIMERS
            fprintf(stderr, "Timer 2 count -> %04X\n", Pcc->r.timer2_count_w);
#endif
            break;
        case 0x18:      //  Timer 1 interrupt control
            data = Pcc->r.timer1_int_ctrl.b;
#ifdef DEBUG_TIMERS
            fprintf(stderr, "Timer 1 interrupt control -> %02X\n", data);
#endif
            break;
        case 0x19:      //  Timer 1 control
            data = Pcc->r.timer1_ctrl.b;
#ifdef DEBUG_TIMERS
            fprintf(stderr, "Timer 1 control -> %02X\n", data);
#endif
            break;
        case 0x1A:      //  Timer 2 interrupt control
            data = Pcc->r.timer2_int_ctrl.b;
#ifdef DEBUG_TIMERS
            fprintf(stderr, "Timer 2 interrupt control -> %02X\n", data);
#endif
            break;
        case 0x1B:      //  Timer 2 control
            data = Pcc->r.timer2_ctrl.b;
#ifdef DEBUG_TIMERS
            fprintf(stderr, "Timer 2 control -> %02X\n", data);
#endif
            break;
        case 0x1C:      //  AC Fail interrupt control
            data = Pcc->r.ac_fail_int_ctrl.b;
            fprintf(stderr, "AC Fail interrupt control -> %02X\n", data);
            break;
        case 0x1D:      //  Watchdog interrupt control
            data = Pcc->r.wdog_timer_ctrl.b;
            fprintf(stderr, "Watchdog interrupt control -> %02X\n", data);
            break;
        case 0x1E:      //  Printer interrupt control
            data = Pcc->r.prt_int_ctrl.b;
            if (data & 0x60) {
                data |= 0x80;
            } else {
                data &= 0x7F;
            }
#ifdef DEBUG_PRINTER
            fprintf(stderr, "Printer interrupt control -> %02X\n", data);
#endif
            break;
        case 0x1F:      //  Printer control
            data = Pcc->r.prt_ctrl.b;
#ifdef DEBUG_PRINTER
            fprintf(stderr, "Printer control -> %02X\n", data);
#endif
            break;
        case 0x20:      //  DMA interrupt control
            data = Pcc->r.dma_int_ctrl.b;
#ifdef DEBUG_DMA
            fprintf(stderr, "DMA interrupt control -> %02X\n", data);
#endif
            break;
        case 0x21:      //  DMA control & status
            data = Pcc->r.dma_ctrl_stat.b;
#ifdef DEBUG_DMA
            fprintf(stderr, "DMA control & status -> %02X\n", data);
#endif
            break;
        case 0x22:      //  Bus error interrupt control
            data = Pcc->r.bus_err_int_ctrl.b;
            fprintf(stderr, "Bus error interrupt control -> %02X\n", data);
            break;
        case 0x23:      //  DMA status
            data = Pcc->r.dma_status.b;
#ifdef DEBUG_DMA
            fprintf(stderr, "DMA status -> %02X\n", data);
#endif
            break;
        case 0x24:      //  Abort interrupt control
            data = Pcc->r.abort_int_ctrl.b;
            fprintf(stderr, "Abort interrupt control -> %02X\n", data);
            break;
        case 0x25:      //  Table address function control
            data = Pcc->r.tbl_ad_fct_ctrl.b;
            fprintf(stderr, "Table address function control -> %02X\n", data);
            break;
        case 0x26:      //  Serial interrupt control
            Pcc->r.serial_int_ctrl.intstat =
                (System.Io.Serial1.irq_line || System.Io.Serial2.irq_line) ? 1 : 0;
            data = Pcc->r.serial_int_ctrl.b;
//            fprintf(stderr, "Serial interrupt control -> %02X\n", data);
            break;
        case 0x27:      //  General purpose control
            data = Pcc->r.gen_p_ctrl.b;
//            fprintf(stderr, "General purpose control -> %02X\n", data);
            break;
        case 0x28:      //  Lan interrupt control
            Pcc->r.lan_int_ctrl.intstat = System.Io.int_level[IO_INT_LANCE] ? 1 : 0;
            data = Pcc->r.lan_int_ctrl.b;
//            fprintf(stderr, "Lan interrupt control -> %02X\n", data);
            break;
        case 0x29:      //  General purpose status
            data = Pcc->r.gen_p_stat.b;
//            fprintf(stderr, "General purpose status -> %02X\n", data);
            break;
        case 0x2A:      //  Scsi interrupt control
            Pcc->r.scsi_int_ctrl.instat = System.Io.int_level[IO_INT_SCSI] ? 1 : 0;     // to be sure
            data = Pcc->r.scsi_int_ctrl.b;
#ifdef DEBUG_SCSI
            fprintf(stderr, "Scsi interrupt control -> %02X\n", data);
#endif
            break;
        case 0x2B:      //  Slave base address
            data = Pcc->r.slave_base_adr.b | (CPU0->Cpu.irq.vector & 0xF);
//            fprintf(stderr, "Slave base address -> %02X\n", data);
            break;
        case 0x2C:      //  S/W interrupt 1 control
            data = Pcc->r.sw_int1_ctrl.b;
#ifdef DEBUG_SWI
            fprintf(stderr, "SW interrupt 1 control -> %02X\n", data);
#endif
            break;
        case 0x2D:      //  Interrupt vector base
            data = Pcc->r.int_vect_base.b;
//            fprintf(stderr, "Interrupt vector base -> %02X\n", data);
            break;
        case 0x2E:      //  S/W interrupt 2 control
            data = Pcc->r.sw_int2_ctrl.b;
#ifdef DEBUG_SWI
            fprintf(stderr, "SW interrupt 2 control -> %02X\n", data);
#endif
            break;
        case 0x2F:      //  revision level
            data = Pcc->r.rev_level;
//            fprintf(stderr, "Revision level -> %02X\n", data);
            break;
    }
    return data;
}

BYTE Pcc_Serial_Vector(void) {
    if (Pcc->r.serial_int_ctrl.intext)                  // PCC_ZSEXTERN: vector supplied by the PCC
        return (BYTE)((Pcc->r.int_vect_base.b & 0xF0) | 0x03);
    return System.Io.Serials_vector;                    // otherwise SCC vector (WR2, modified if VIS)
}

void Pcc_Dma_Drq(bool level) {      // called from SCSI ...
    if (Pcc->drq != level) {
        Pcc->drq = level;
        if (Pcc->drq) {     // Do dma stuff
            Pcc_Dma_Do();
        }
    }
}


// s88 (B1): CPU cycles until the next PCC event, the 160 kHz tick on which a counting
// timer overflows (count 0xFFFF before the tick: ovf++, reload, interrupt, watchdog).
// The other ticks only increment the counts (or reload a disabled timer): they are done
// late, in a row, by Pcc_DoTimers. ~0 if no timer counts. tcycles must be up to date.
uint64_t Pcc_CyclesToEvent(void) {
    uint64_t ticks = ~(uint64_t)0;
    if (Pcc->r.timer1_ctrl.enable && Pcc->r.timer1_ctrl.enacnt) {
        uint64_t t = (uint64_t)(0xFFFFu - (Pcc->r.timer1_count_w & 0xFFFFu)) + 1u;
        if (t < ticks) ticks = t;
    }
    if (Pcc->r.timer2_ctrl.enable && Pcc->r.timer2_ctrl.enacnt) {
        uint64_t t = (uint64_t)(0xFFFFu - (Pcc->r.timer2_count_w & 0xFFFFu)) + 1u;
        if (t < ticks) ticks = t;
    }
    if (ticks == ~(uint64_t)0)
        return ticks;
    uint64_t c = ticks * (uint64_t)Pcc->cycles160k;
    uint64_t done = (uint64_t)(Pcc->tcycles > 0 ? Pcc->tcycles : 0);
    return (c > done) ? c - done : 0;
}

void Pcc_DoTimers(int cycles) {
    Pcc->tcycles += cycles;
    while (Pcc->tcycles >= Pcc->cycles160k) {
        Pcc->tcycles -= Pcc->cycles160k;
        if (Pcc->r.timer1_ctrl.enable) {
            if (Pcc->r.timer1_ctrl.enacnt) {
                if (Pcc->r.timer1_count_w >= 0xFFFF) {
                    Pcc->r.timer1_ctrl.ovf++;
                    Pcc->r.timer1_count_w = Pcc->r.timer1_preload_w;
                    if (Pcc->r.timer1_int_ctrl.enable) {
                        Pcc->r.timer1_int_ctrl.intstat = 1;
                        Io_Int(IO_INT_TIMER1, true);
#ifdef DEBUG_TIMERS
                        fprintf(stderr, "TIMER1 INT launch\n");
#endif
                    }
                    // TODO watchdog timer
                    if (Pcc->r.wdog_timer_ctrl.enable) {
                        Pcc->wd_count++;
                        if (Pcc->wd_count == Pcc->r.wdog_timer_ctrl.wdl) {
                            Pcc->r.wdog_timer_ctrl.wdto = 1;
                            if (Pcc->r.wdog_timer_ctrl.wdrst) {
                                fprintf(stderr, "WATCHDOG TIMER ELAPSED -> RESET\n");
                            }
                        }
                    }
                } else {
                    Pcc->r.timer1_count_w++;
                }
            }
        } else {
            Pcc->r.timer1_count_w = Pcc->r.timer1_preload_w;
        }
        if (Pcc->r.timer2_ctrl.enable) {
            if (Pcc->r.timer2_ctrl.enacnt) {
                if (Pcc->r.timer2_count_w >= 0xFFFF) {
                    Pcc->r.timer2_ctrl.ovf++;
                    Pcc->r.timer2_count_w = Pcc->r.timer2_preload_w;
                    if (Pcc->r.timer2_int_ctrl.enable) {
                        Pcc->r.timer2_int_ctrl.intstat = 1;
                        Io_Int(IO_INT_TIMER2, true);
#ifdef DEBUG_TIMERS
                        fprintf(stderr, "TIMER2 INT launch\n");
#endif
                    }
                } else {
                    Pcc->r.timer2_count_w++;
                }
            }
        } else {
            Pcc->r.timer2_count_w = Pcc->r.timer2_preload_w;
        }
    }
}
