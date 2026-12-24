//
//  scsi.h
//  Mvme147
//
//  Created by Olivier De Smet on 24/10/2026. & Claude
//

#ifndef SCSI_H
#define SCSI_H

// #define SCSI_DEBUG 1

#ifdef SCSI_DEBUG
// traces start at the first selection of SCSI_DEBUG_TARGET (scsi.c, do_debug)
#define SCSI_DBG(...)   do { if (do_debug) fprintf(stderr, __VA_ARGS__); } while (0)
#else
#define SCSI_DBG(...)   do { if (0) fprintf(stderr, __VA_ARGS__); } while (0)   // still type-checked, no code
#endif

#define SCSI_IRQ_FIFO_SIZE  16          // queue of pending SCSI Status values

typedef struct {
    BYTE    oid;
    BYTE    ctrl;
    BYTE    to;
    BYTE    sectors;
    BYTE    heads;
    WORD    cylinders;
    DWORD   address;
    BYTE    sector;
    BYTE    head;
    WORD    cylinder;
    BYTE    lun;
    BYTE    cmd_phase;
    BYTE    sync;
    DWORD   count;
    BYTE    dest;
    BYTE    source;
    BYTE    status;
    BYTE    cmd;
    BYTE    data;
    union {
        BYTE    B;
        struct {
            BYTE    dbr     : 1;    // data buffer ready
            BYTE    pe      : 1;    // parity error
            BYTE            : 2;    //
            BYTE    cip     : 1;    // command in progress
            BYTE    busy    : 1;    // busy (level II cmd exec)
            BYTE    lci     : 1;    // last command ignored
            BYTE    intp    : 1;    // interrupt pending
        };
    } aux_status;
} SCSI_REGS;

typedef struct {
//    SCSI_REGS   regs;
    BYTE        regs[0x20];
    BYTE        addr;                // address register
    BYTE        own_id;              // last value written in the Own ID / CDB size register
    BYTE        command_length;
    BYTE        last_message;
    WORD        scsi_state;
    BYTE        mode;
    BYTE        xfr_phase;
    BYTE        req_seen;            // REQ already reported to the host (service required interrupt)
    DWORD       transfer_count;
    BYTE        data_fifo[12];
    BYTE        data_fifo_pos;
    BYTE        data_fifo_size;
    BYTE        irq_fifo[SCSI_IRQ_FIFO_SIZE];
    BYTE        irq_fifo_pos;
    BYTE        irq_fifo_size;
    bool        irq_state;
    bool        drq_state;
    DWORD       timer;
    
    BYTE        id;
    BYTE        refid;

    DWORD       delay;
    DWORD       timeout;

    bool        active;         // a timer (delay, timeout, dev[].timer) may be armed:
                                // Io_Service() only calls Scsi_DoTimer() if true

    SCSI_BUS    bus;            // bus with devices included
} SCSI;

void Scsi_Write(int reg, BYTE data);
BYTE Scsi_Read(int reg);

void Scsi_DoTimer(void);

void Scsi_Init(SCSI *ptr);
void Scsi_Start(void);
void Scsi_Reset(void);          // hardware reset

BYTE Scsi_ReadDMA(void);
void Scsi_WriteDMA(BYTE data);

void Scsi_Connect(void);

bool Scsi_SetDevices(const char *param);
bool Scsi_LoadDevice(int lun, const char *name);
bool Scsi_SaveDevice(int lun);
bool Scsi_DeviceMmap(int lun);   // image mapped on its file (SCSIMODE 1), false: RAM copy, tape or none
const char *Scsi_SnapshotFile(int lun);             // s94b: disk of a loaded snapshot, or NULL
void Scsi_Close(void);            // end of the program: mapped disks written back and unmapped, tapes closed
char *Scsi_PathPtr(int lun, bool name);
int  Scsi_DeviceType(int lun);  // type of the attached device (SCSIBUS code): 0 none, 1 disk, 2 cdrom, 3 tape

// bus

void bus_scsi_ctrl_write(BYTE refid, WORD lines, WORD mask);
void bus_scsi_ctrl_wait(BYTE refid, WORD lines, WORD mask);
WORD bus_scsi_ctrl_read(void);
void bus_scsi_data_write(BYTE refid, WORD lines);
WORD bus_scsi_data_read(void);

#endif
