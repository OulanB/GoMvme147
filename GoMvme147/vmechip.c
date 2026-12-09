//
//  vme.c
//  Mmve147
//
//  Created by Olivier De Smet on 21/09/2026. & Claude
//

#include "system.h"

static VME *Vme;

void VmeChip_Init(VME *ptr) {
    Vme = ptr;
    Vme->r.sys_ctrl_cfg.scon = 1;   // master controller
    Vme->r.vmeb_req_cfg.rqlev = 3;  //
    Vme->r.vmeb_req_cfg.dhb = 1;    // 68030 always master ?
    Vme->r.global0.chipid = 1;
    Vme->r.gpcsr0.b = 0xFF;
    Vme->r.timer_cfg.b = 0x6F;
    Vme->slave_vect = 0x00;         // ???
    fprintf(stderr, "VME CHIP Initialized\n");
    VmeRajSlaveVect();
}

void VmeRajSlaveVect(void) {
    System.Io.int_vector[IO_VME_IRQ1] = System.Io.Vme.slave_vect;
    System.Io.int_vector[IO_VME_IRQ2] = System.Io.Vme.slave_vect;
    System.Io.int_vector[IO_VME_IRQ3] = System.Io.Vme.slave_vect;
    System.Io.int_vector[IO_VME_IRQ4] = System.Io.Vme.slave_vect;
    System.Io.int_vector[IO_VME_IRQ5] = System.Io.Vme.slave_vect;
    System.Io.int_vector[IO_VME_IRQ6] = System.Io.Vme.slave_vect;
    System.Io.int_vector[IO_VME_IRQ7] = System.Io.Vme.slave_vect;
    System.Io.irq_dirty = true;       // Io_Irq_Changed();
}

void VmeChip_Write(WORD reg, BYTE data) {
    switch (reg & 0x3F) {
        case 0x01:      // System Controller Configuration Register
            if (data & 2) {             // SRESET: SYSRESET on the VMEbus. The board is the system
                                        // controller (SCON = 1): it is reset as well, like the RESET
                                        // switch (no power-up: no confidence test). Done by the
                                        // emulation loop after the current slice (system.c).
                fprintf(stderr, "SYSRESET demanded\n");
                System.sysreset_req = true;
            }
            Vme->r.sys_ctrl_cfg.b = (data & 0x0C) | 1;  // auto reset sreset & SCON always 1
            VME_DBG("sys_ctrl_cfg Robin %d Brdfail %d Sreset %d Scon %d\n",
                    Vme->r.sys_ctrl_cfg.robin, Vme->r.sys_ctrl_cfg.brdfail, Vme->r.sys_ctrl_cfg.sreset, Vme->r.sys_ctrl_cfg.scon);
            break;
        case 0x03:      // VMEbus Requester Configuration Register
            Vme->r.vmeb_req_cfg.b = data & 0xBB;
            if (Vme->r.vmeb_req_cfg.dwb) { // give master when asked for
                Vme->r.vmeb_req_cfg.dhb = 1;
            } else if (!Vme->r.vmeb_req_cfg.rnever) {
                Vme->r.vmeb_req_cfg.dhb = 0; // release master ...
            }
            VME_DBG("vmeb_req_cfg Dwb %d Dhb %d Ronr %d Rwd %d Rnever %d Rqlev %d\n",
                    Vme->r.vmeb_req_cfg.dwb, Vme->r.vmeb_req_cfg.dhb, Vme->r.vmeb_req_cfg.ronr, Vme->r.vmeb_req_cfg.rwd, Vme->r.vmeb_req_cfg.rnever, Vme->r.vmeb_req_cfg.rqlev);
            break;
        case 0x05:      // Master Configuration Register
            Vme->r.master_cfg.b = data;
            VME_DBG("master_cfg ddtack %d maswp %d masuat %d masa16 %d masa24 %d masd16 %d\n",
                    Vme->r.master_cfg.ddtack, Vme->r.master_cfg.maswp, Vme->r.master_cfg.masuat, Vme->r.master_cfg.masa16, Vme->r.master_cfg.masa24, Vme->r.master_cfg.masd16);
            break;
        case 0x07:      // Slave Configuration Register
            Vme->r.slave_cfg.b = data & 0xA1;
            VME_DBG("slave_cfg Slven %d Slvwp %d Slvd16 %d\n",
                    Vme->r.slave_cfg.slven, Vme->r.slave_cfg.slvwp, Vme->r.slave_cfg.slvd16);
            break;
        case 0x09:      // Timer Configuration Register
            Vme->r.timer_cfg.b = data & 0x7F;
            VME_DBG("timer_cfg Arbto %d Vbto %d Acto %d Lbto %d\n",
                    Vme->r.timer_cfg.arbto, Vme->r.timer_cfg.vbto, Vme->r.timer_cfg.acto, Vme->r.timer_cfg.lbto);
            break;
        case 0x0B:      // Slave Address Modifier Register
            Vme->r.slave_addr_mod.b = data;
            VME_DBG("slave_addr_mod Super %d User %d Exted %d Stnd %d Short %d Block %d Prgm %d Data %d\n",
                    Vme->r.slave_addr_mod.sper, Vme->r.slave_addr_mod.user, Vme->r.slave_addr_mod.exted, Vme->r.slave_addr_mod.stnd, Vme->r.slave_addr_mod.shrt,
                    Vme->r.slave_addr_mod.block, Vme->r.slave_addr_mod.prgm, Vme->r.slave_addr_mod.data);
            break;
        case 0x0D:      // Master Address Modifier Register
            Vme->r.master_addr_mod.b = data & 0xBF;
            VME_DBG("master_addr_mod Amsel %d am %02X\n", Vme->r.master_addr_mod.amsel, Vme->r.master_addr_mod.am);
            break;
        case 0x0F:      // Interrupt Handler Mask Register
            Vme->r.int_hand_mask.b = data & 0xFE;
            VME_DBG("int_hand_mask Ien %02X\n", Vme->r.int_hand_mask.ien);
            System.Io.int_enable[IO_VME_IRQ1] = (Vme->r.int_hand_mask.b & 0x02);
            System.Io.int_enable[IO_VME_IRQ2] = (Vme->r.int_hand_mask.b & 0x04);
            System.Io.int_enable[IO_VME_IRQ3] = (Vme->r.int_hand_mask.b & 0x08);
            System.Io.int_enable[IO_VME_IRQ4] = (Vme->r.int_hand_mask.b & 0x10);
            System.Io.int_enable[IO_VME_IRQ5] = (Vme->r.int_hand_mask.b & 0x20);
            System.Io.int_enable[IO_VME_IRQ6] = (Vme->r.int_hand_mask.b & 0x40);
            System.Io.int_enable[IO_VME_IRQ7] = (Vme->r.int_hand_mask.b & 0x80);
            System.Io.irq_dirty = true;       // Io_Irq_Changed();
            break;
        case 0x11:      // Utility Interrupt Mask Register
            Vme->r.utl_int_mask.b = data & 0xF8;
            VME_DBG("utl_int_mask Wperren %d Sfien %d Sighen %d Lm1en %d Iacken %d Lm0en %d Siglen %d\n",
                    Vme->r.utl_int_mask.wperren, Vme->r.utl_int_mask.sfien, Vme->r.utl_int_mask.sighen, Vme->r.utl_int_mask.lm1en, Vme->r.utl_int_mask.iacken,
                    Vme->r.utl_int_mask.lm0en, Vme->r.utl_int_mask.siglen);
            System.Io.int_vector[IO_INT_SIGLP] = (Vme->r.utl_int_vect.b & 0xF8) |0x1;
            System.Io.int_vector[IO_INT_LM0] = (Vme->r.utl_int_vect.b & 0xF8) |0x2;
            System.Io.int_vector[IO_INT_IACK] = (Vme->r.utl_int_vect.b & 0xF8) |0x3;
            System.Io.int_vector[IO_INT_LM1] = (Vme->r.utl_int_vect.b & 0xF8) |0x4;
            System.Io.int_vector[IO_INT_SIGHP] = (Vme->r.utl_int_vect.b & 0xF8) |0x5;
            System.Io.int_vector[IO_INT_SYSFAIL] = (Vme->r.utl_int_vect.b & 0xF8) |0x6;
            System.Io.int_vector[IO_INT_WPBERR] = (Vme->r.utl_int_vect.b & 0xF8) |0x7;
            System.Io.irq_dirty = true;       // Io_Irq_Changed();
            break;
        case 0x13:      // Utility Interrupt Vector Register
            Vme->r.utl_int_vect.b &= 0x07;
            Vme->r.utl_int_vect.b |= data & 0xF8;
            VME_DBG("utl_int_vect Uvb %02X Uid %d\n", Vme->r.utl_int_vect.uvb, Vme->r.utl_int_vect.uid);
            break;
        case 0x15:      // Interrupt Request Register
            Vme->r.int_req.b = data & 0x07;
            VME_DBG("int_req Il %d\n", Vme->r.int_req.il);
            break;
        case 0x17:      // VMEbus Status/ID Register
            Vme->r.vmeb_stat_id.b = data;
            VME_DBG("vmeb_stat_id D0 %02X\n", Vme->r.vmeb_stat_id.d0);
            break;
        case 0x19:      // Bus Error Status Register    read only
            break;
        case 0x1B:      // GCSR Base Address Configuration Register
            Vme->r.gcsr_base_addr.b = data & 0x0F;
            VME_DBG("gcsr_base_addr gcsra %02X\n", Vme->r.gcsr_base_addr.gcsra);
            break;
        case 0x21:      // Global Register 0    read only
            break;
        case 0x23:      // Global Register 1
            Vme->r.global1.b &= 0x53;
            Vme->r.global1.b |= data & 0xA0;
            if (data & 1) Vme->r.global1.siglp = 0;
            if (data & 2) Vme->r.global1.sighp = 0;
            VME_DBG("global1 R&h %d Scon %d Isf %d BrdFail %d Sighp %d Siglp %d\n",
                    Vme->r.global1.r_h, Vme->r.global1.scon, Vme->r.global1.isf, Vme->r.global1.brdfail, Vme->r.global1.sighp, Vme->r.global1.siglp);
            break;
        case 0x25:      // Board ID
            Vme->r.brdid.b = data;
            VME_DBG("brdid BrdId %02X\n", Vme->r.brdid.b);
            break;
        case 0x27:      // General Purpose Control and Status Register 0
            Vme->r.gpcsr0.b = data;
            VME_DBG("gpcsr0 Gpcsr0 %02X\n", Vme->r.gpcsr0.b);
            break;
        case 0x29:      // General Purpose Control and Status Register 1
            Vme->r.gpcsr1.b = data;
            VME_DBG("gpcsr1 Gpcsr1 %02X\n", Vme->r.gpcsr1.b);
            break;
        case 0x2B:      // General Purpose Control and Status Register 2
            Vme->r.gpcsr2.b = data;
            VME_DBG("gpcsr2 Gpcsr2 %02X\n", Vme->r.gpcsr2.b);
            break;
        case 0x2D:      // General Purpose Control and Status Register 3
            Vme->r.gpcsr3.b = data;
            VME_DBG("gpcsr3 Gpcsr3 %02X\n", Vme->r.gpcsr3.b);
            break;
        case 0x2F:      // General Purpose Control and Status Register 4
            Vme->r.gpcsr4.b = data;
            VME_DBG("gpcsr4 Gpcsr4 %02X\n", Vme->r.gpcsr4.b);
            break;
        default:
            System.bus = BUS_ERROR;
            break;
    }
}

// value of a register, without the read side effects (bus error status cleared,
// bus error for an unknown register): VmeChip_Read and VmeChip_Peek (debugger)
static BYTE vme_reg_value(WORD reg, bool *known) {
    *known = true;
    BYTE data = 0xFF;
    switch (reg & 0x3F) {
        case 0x01:      // System Controller Configuration Register
            data = (Vme->r.sys_ctrl_cfg.b & 0x0C) | 1;  // auto reset sreset & SCAN always 1
            break;
        case 0x03:      // VMEbus Requester Configuration Register
            data = Vme->r.vmeb_req_cfg.b & 0xFB;
            break;
        case 0x05:      // Master Configuration Register
            data = Vme->r.master_cfg.b;
            break;
        case 0x07:      // Slave Configuration Register
            data = Vme->r.slave_cfg.b;;
            break;
        case 0x09:      // Timer Configuration Register
            data = Vme->r.timer_cfg.b;
            break;
        case 0x0B:      // Slave Address Modifier Register
            data = Vme->r.slave_addr_mod.b;
            break;
        case 0x0D:      // Master Address Modifier Register
            data = Vme->r.master_addr_mod.b;
            break;
        case 0x0F:      // Interrupt Handler Mask Register
            data = Vme->r.int_hand_mask.b;
            break;
        case 0x11:      // Utility Interrupt Mask Register
            data = Vme->r.utl_int_mask.b;
            break;
        case 0x13:      // Utility Interrupt Vector Register
            data = Vme->r.utl_int_vect.b;
            break;
        case 0x15:      // Interrupt Request Register
            data = Vme->r.int_req.b;
            break;
        case 0x17:      // VMEbus Status/ID Register
            data = Vme->r.vmeb_stat_id.b;
            break;
        case 0x19:      // Bus Error Status Register    read only
            data = Vme->r.bus_err_stat.b;
            break;
        case 0x1B:      // GCSR Base Address Configuration Register
            data = Vme->r.gcsr_base_addr.b;
            break;
        case 0x21:      // Global Register 0    read only
            data = Vme->r.global0.b;
            break;
        case 0x23:      // Global Register 1
            data = Vme->r.global1.b;
            break;
        case 0x25:      // Board ID
            data = Vme->r.brdid.b;
            break;
        case 0x27:      // General Purpose Control and Status Register 0
            data = Vme->r.gpcsr0.b;
            break;
        case 0x29:      // General Purpose Control and Status Register 1
            data = Vme->r.gpcsr1.b;
            break;
        case 0x2B:      // General Purpose Control and Status Register 2
            data = Vme->r.gpcsr2.b;
            break;
        case 0x2D:      // General Purpose Control and Status Register 3
            data = Vme->r.gpcsr3.b;
            break;
        case 0x2F:      // General Purpose Control and Status Register 4
            data = Vme->r.gpcsr4.b;
            break;
        default:
            *known = false;
            break;
    }
    return data;
}

BYTE VmeChip_Read(WORD reg) {
    bool known;
    BYTE data = vme_reg_value(reg, &known);
    if ((reg & 0x3F) == 0x19)           // Bus Error Status Register: cleared by the read
        Vme->r.bus_err_stat.b = 0x00;
    if (!known)
        System.bus = BUS_ERROR;
    VME_DBG("%02X\n", data);
    return data;
}

// debugger: register value without side effect
BYTE VmeChip_Peek(WORD reg) {
    bool known;
    return vme_reg_value(reg, &known);
}
