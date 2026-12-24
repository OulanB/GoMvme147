//
//  pcc.h
//  Mvme147
//
//  Created by Olivier De Smet on 26/10/2026. & Claude
//

#ifndef PCC_H
#define PCC_H

typedef struct {
    union {
        DWORD   table_l;
        WORD    table_w[2];
        BYTE    table_b[4];
    };
    union {
        DWORD   data_adr_l;
        WORD    data_adr_w[2];
        BYTE    data_adr_b[4];
    };
    union {
        DWORD   count_l;
        WORD    count_w[2];
        BYTE    count_b[4];
        struct {
            DWORD   count   : 24;
            BYTE    dfc     : 3;
            BYTE            : 4;
            BYTE    l       : 1;
        } count;
    };
    union {
        DWORD   data_hold_l;
        WORD    data_hold_w[2];
        BYTE    data_hold_b[4];
    };
    union {
        WORD    timer1_preload_w;
        BYTE    timer1_preload_b[2];
    };
    union {
        WORD    timer1_count_w;
        BYTE    timer1_count_b[2];
    };
    union {
        WORD    timer2_preload_w;
        BYTE    timer2_preload_b[2];
    };
    union {
        WORD    timer2_count_w;
        BYTE    timer2_count_b[2];
    };
    union {
        BYTE    b;
        struct {
            BYTE    il      : 3;
            BYTE    enable  : 1;
            BYTE            : 3;
            BYTE    intstat : 1;
        };
    } timer1_int_ctrl;
    union {
        BYTE    b;
        struct {
            BYTE    enable  : 1;
            BYTE    enacnt  : 1;
            BYTE    clrovf  : 1;
            BYTE            : 1;
            BYTE    ovf     : 4;
        };
    } timer1_ctrl;
    union {
        BYTE    b;
        struct {
            BYTE    il      : 3;
            BYTE    enable  : 1;
            BYTE            : 3;
            BYTE    intstat : 1;
        };
    } timer2_int_ctrl;
    union {
        BYTE    b;
        struct {
            BYTE    enable  : 1;
            BYTE    enacnt  : 1;
            BYTE    clrovf  : 1;
            BYTE            : 1;
            BYTE    ovf     : 4;
        };
    } timer2_ctrl;
    union {
        BYTE    b;
        struct {
            BYTE            : 3;
            BYTE    enable  : 1;
            BYTE            : 2;
            BYTE    acfail  : 1;
            BYTE    intstat : 1;
        };
    } ac_fail_int_ctrl;
    union {
        BYTE    b;
        struct {
            BYTE    enable  : 1;
            BYTE    wdclr   : 1;
            BYTE    wdrst   : 1;
            BYTE    wdto    : 1;
            BYTE    wdl     : 4;
        };
    } wdog_timer_ctrl;
    union {
        BYTE    b;
        struct {
            BYTE    il      : 3;
            BYTE    enable  : 1;
            BYTE    ackpol  : 1;
            BYTE    ackint  : 1;
            BYTE    fltint  : 1;
            BYTE    intstat : 1;
        };
    } prt_int_ctrl;
    union {
        BYTE    b;
        struct {
            BYTE    mode    : 1;
            BYTE    stbtim  : 1;
            BYTE    strobe  : 1;
            BYTE    inprim  : 1;
            BYTE            : 4;
        };
    } prt_ctrl;
    union {
        BYTE    b;
        struct {
            BYTE    il      : 3;
            BYTE    enable  : 1;
            BYTE            : 3;
            BYTE    intstat : 1;
        };
    } dma_int_ctrl;
    union {
        BYTE    b;
        struct {
            BYTE    enable  : 1;
            BYTE    tw      : 1;
            BYTE    mssm    : 1;
            BYTE    twberr  : 1;
            BYTE    dmaberr : 1;
            BYTE    tblsizer: 1;
            BYTE    biterr  : 1;
            BYTE    done    : 1;
        };
    } dma_ctrl_stat;
    union {
        BYTE    b;
        struct {
            BYTE            : 3;
            BYTE    enable  : 1;
            BYTE            : 3;
            BYTE    intstat : 1;
        };
    } bus_err_int_ctrl;
    union {
        BYTE    b;
        struct {
            union {
                BYTE hd     : 4;
                struct {
                    BYTE    ll      : 1;
                    BYTE    lm      : 1;
                    BYTE    um      : 1;
                    BYTE    uu      : 1;
                };
            };
            BYTE    inc     : 4;
        };
    } dma_status;
    union {
        BYTE    b;
        struct {
            BYTE            : 3;
            BYTE    enable  : 1;
            BYTE            : 2;
            BYTE    abort   : 1;
            BYTE    intstat : 1;
        };
    } abort_int_ctrl;
    union {
        BYTE    b;
        struct {
            BYTE    tblfc   : 3;
            BYTE            : 5;
        };
    } tbl_ad_fct_ctrl;
    union {
        BYTE    b;
        struct {
            BYTE    il      : 3;
            BYTE    enable  : 1;
            BYTE    intext  : 1;
            BYTE            : 2;
            BYTE    intstat : 1;
        };
    } serial_int_ctrl;
    union {
        BYTE    b;
        struct {
            BYTE    paren   : 2;
            BYTE    wwpar   : 1;
            BYTE    lbtoen  : 1;
            BYTE    minten  : 1;
            BYTE    rsdis   : 3;
        };
    } gen_p_ctrl;
    union {
        BYTE    b;
        struct {
            BYTE    il      : 3;
            BYTE    enable  : 1;
            BYTE            : 3;
            BYTE    intstat : 1;
        };
    } lan_int_ctrl;
    union {
        BYTE    b;
        struct {
            BYTE    parerr  : 1;
            BYTE    pureset : 1;
            BYTE            : 6;
        };
    } gen_p_stat;
    union {
        BYTE    b;
        struct {
            BYTE    il      : 3;
            BYTE    enable  : 1;
            BYTE    rstscsi : 1;
            BYTE    scsirst : 1;
            BYTE    rstint  : 1;
            BYTE    instat  : 1;
        };
    } scsi_int_ctrl;
    union {
        BYTE    b;
        struct {
            BYTE    rba     : 5;
            BYTE    waitrmc : 1;
            BYTE    lana245 : 2;
        };
    } slave_base_adr;
    union {
        BYTE    b;
        struct {
            BYTE    il      : 3;
            BYTE    enable  : 1;
            BYTE            : 3;
            BYTE    intstat : 1;
        };
    } sw_int1_ctrl;
    union {
        BYTE    b;
        struct {
            BYTE            : 4;
            BYTE    ivb     : 4;
        };
    } int_vect_base;
    union {
        BYTE    b;
        struct {
            BYTE    il      : 3;
            BYTE    enable  : 1;
            BYTE            : 3;
            BYTE    intstat : 1;
        };
    } sw_int2_ctrl;
    BYTE rev_level;
} PCC_REGS;

typedef struct {
    PCC_REGS    r;
    BYTE        wd_count;
    int tcycles;
    int cycles160k;
    bool drq;
} PCC;

void Pcc_Init(PCC *ptr);
void Pcc_PowerUp(bool test);            // PURESET bit: 147Bug confidence test at start-up
void Pcc_Abort(bool pressed);           // ABORT button pressed / released
void Pcc_AbortReset(void);              // reset: ABORT register = 0 (IEN, INT, ABS), NMI line dropped
bool Pcc_Freq_Change(int freq);

void Pcc_Write(int reg, BYTE data);
BYTE Pcc_Read(int reg);

void Pcc_DoTimers(int cycles);
uint64_t Pcc_CyclesToEvent(void);              // s88 (B1): cycles from now (tcycles) to the next timer overflow, ~0 if none

// vector supplied during the IACK of a serial interrupt:
// PCC_ZSEXTERN (bit 4 of register 0x26) = 1 -> the PCC supplies vecbase | 3, otherwise the SCC
BYTE Pcc_Serial_Vector(void);

void Pcc_Dma_Drq(bool level);
void Pcc_Dma_Done(bool stop);

#endif
