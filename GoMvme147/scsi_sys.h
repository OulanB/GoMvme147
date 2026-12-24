//
//  scsi.h
//  Mvme147
//
//  Created by Olivier De Smet on 12/03/2021. & Claude
//

#ifndef scsi_sys_h
#define scsi_sys_h

#define S_INP 0x0001
#define S_CTL 0x0002
#define S_MSG 0x0004
#define S_BSY 0x0008
#define S_SEL 0x0010
#define S_REQ 0x0020
#define S_ACK 0x0040
#define S_ATN 0x0080
#define S_RST 0x0100
#define S_ALL 0x01ff

#define S_PHASE_DATA_OUT 0
#define S_PHASE_DATA_IN  S_INP
#define S_PHASE_COMMAND  S_CTL
#define S_PHASE_STATUS   (S_CTL|S_INP)
#define S_PHASE_MSG_OUT  (S_MSG|S_CTL)
#define S_PHASE_MSG_IN   (S_MSG|S_CTL|S_INP)
#define S_PHASE_MASK     (S_MSG|S_CTL|S_INP)

//
// SCSI disk controller
//
typedef struct {
    
    BYTE        type;                           // kind of disk and unit ... not used anymore
    BYTE        ftype;                          // kind of disk and unit for format
    bool        mmapUsed;                       // image mapped on its file (disk: read / write, shared; CD-ROM: read only)
    size_t      hsize;                          // size of the image in memory (mapped or allocated), bytes
    DWORD       ncylinders;                     // number of usable cylinders (informational: MODE SENSE)
    BYTE        nsectors;                       // number of sectors per cylinder
    BYTE        nheads;                         // number of heads
//
    BYTE        block[2048];                    // data to send (for read and write too) ... :)
    WORD        bytes_per_sector;               // bytes per sector 256 for HD, 2048 for cdrom
    DWORD       cur_lba;
    DWORD       lba;
    WORD        blocks;                         // 0 is 256 blocs ;)
//
    WORD        bytes_per_block;                // for cdrom
    DWORD       cur_sector;                     // for cdrom
    BYTE        mode_data[12];                  // for cdrom
    BYTE        compliance;                     // for cdrom
//
    DWORD       totalsectors;                   // total number of blocks (READ CAPACITY); offsets in the image
                                                // are computed in size_t: (size_t)lba * bytes_per_sector
    BYTE        motor;                          // motor on ?
    BYTE        head;                           // current head
    WORD        cylinder;                       // current cylinder
    BYTE        sector;                         // current sector
    DWORD       addr;                           // current address in data
    BYTE        *disk;                          // pointer to data
    int         fd;                             // filedescriptor for mmaped disks
    BYTE        new_medium;                     // when a new medium is inserted
    BYTE        lifname[8];
    char        name[MAX_PATH];                 // name
    char        snapFile[MAX_PATH];             // s94: not empty: private mapping of this disk of a snapshot
                                                // (writes stay in memory), name is still the user's image
    char        inquiry_data[512];              // meta data of disc ?
} SCSI_DISC;

//
// SCSI tape drive : QIC cartridge (SCSI-2 sequential access device)
// the tape image is a file in the SIMH "standard format" (.tap)
//
#define TAPE_BUF_SIZE       65536                   // size of the data transfer buffer (maximum record size)
#define TAPE_BLOCK_LEN      512                     // fixed block length of the QIC drive

#define TAPE_UA_NONE        0                       // no unit attention pending
#define TAPE_UA_RESET       1                       // power on, bus reset
#define TAPE_UA_MEDIUM      2                       // not ready to ready transition (a tape has been loaded)

typedef struct {
    int         fd;                                 // image file descriptor, kept open while the tape is loaded (-1 : none)
    bool        loaded;                             // a tape is in the drive
    bool        write_protect;                      // the image can not be written
    char        name[MAX_PATH];                     // name of the image file
    long long   pos;                                // current position : offset in the image file
    long long   size;                               // logical end of data = size of the image file
    DWORD       sub_off;                            // inside a record split in blocks : bytes already passed (0 = not inside), pos is then the record start
    DWORD       block_no;                           // number of blocks and tape marks before the current position
//
    DWORD       block_len;                          // current block length : 512 fixed (0 = variable, see TAPE_ALLOW_VARIABLE)
    BYTE        density;                            // current density code
    BYTE        buffered;                           // buffered mode (mode parameter header)
    BYTE        speed;                              // speed (mode parameter header)
    BYTE        prevent;                            // prevent medium removal
    BYTE        unit_attention;                     // TAPE_UA_...
    BYTE        page01[12];                         // read-write error recovery page (current values)
    BYTE        page10[16];                         // device configuration page (current values)
//
    BYTE        op;                                 // operation continued after the data transfer (callback)
    bool        op_fixed;                           // fixed bit
    bool        op_reverse;                         // read reverse
    bool        op_verify;                          // verify (no transfer)
    bool        op_sili;                            // suppress incorrect length indicator
    DWORD       op_count;                           // requested transfer length (blocks or bytes)
    DWORD       op_done;                            // blocks done so far
    DWORD       op_chunk;                           // blocks of the data transfer in progress
    DWORD       op_bytes;                           // bytes of the data transfer in progress
//
    BYTE        *buffer;                            // data buffer (TAPE_BUF_SIZE bytes), selected by SBUF_TAPE
} SCSI_TAPE;

//
// component on scsi bus for controller
//

struct SCSI_BUS;
struct SCSI_DEV;

typedef void (*voidFunct)(void);
typedef void (*scsi_devFunct)(struct SCSI_DEV *);
typedef void (*scsi_dev_boolFunct)(struct SCSI_DEV *, bool);

typedef struct {
    int action;
    int param1, param2;
} scsi_control;

typedef struct SCSI_DEV {
    WORD  state;
    WORD  substate;
    
    SBYTE id;                       // id on bus
    SBYTE refid;                    // index on array
    
    WORD data;
    WORD ctrl;
    WORD wait_ctrl;

    SDWORD timer;
    
// for disc
    SWORD initiator_id;
    DWORD data_buffer_id;
    DWORD data_buffer_size;
    DWORD data_buffer_pos;

    scsi_control buf_control[32];
    int buf_control_rpos;
    int buf_control_wpos;

    BYTE cmd_buffer[4096];
    BYTE sense_buffer[48];
    DWORD cmd_size;
    
    BYTE identify;

    BYTE kind;                          // 0 HD, 1 CDROM, 2 TAPE

    SCSI_DISC  disc;               // disc target struct
    SCSI_TAPE  tape;               // tape target struct (kind 2)
    
    void  *load;                        // load disc
    void  *save;                        // save disc
    void  *eject;                       // eject disc
    bool  done;                         // data send with success
    
    struct SCSI_BUS *bus;
    scsi_devFunct scsi_ctrl_changed;
    scsi_dev_boolFunct scsi_dev_doFSA;
} SCSI_DEV;

typedef struct SCSI_BUS {
    SCSI_DEV dev[8];
    BYTE dev_count;
    
    WORD data;
    WORD ctrl;
    WORD wait_ctrl;
} SCSI_BUS;

// for scsi device hard disk

void scsi_disk_init_device(SCSI_BUS *scsibus, BYTE refid, BYTE id);
bool scsi_disk_load(SCSI_DISC *disc, const char *filename, bool use_mmap);  // RAM copy or mmap (read / write)
bool scsi_disk_save(SCSI_DISC *disc);           // RAM copy: file rewritten; mmap: msync
bool scsi_disk_eject(SCSI_DISC *disc);          // mmap: msync + munmap; RAM copy: freed (not saved)
// for scsi device cd rom

void scsi_cdrom_init_device(SCSI_BUS *scsibus, BYTE refid, BYTE id);
bool scsi_cdrom_load(SCSI_DISC *disc, const char *filename, bool use_mmap); // RAM copy or mmap (read only)
bool scsi_cdrom_eject(SCSI_DISC *disc);

// for scsi device tape

void scsi_tape_init_device(SCSI_BUS *scsibus, BYTE refid, BYTE id);
bool scsi_tape_load(SCSI_TAPE *tape, const char *filename, bool read_only);      // open the .tap image, kept open until tape_eject()
bool scsi_tape_eject(SCSI_TAPE *tape);                                           // truncate the image at the end of data and close it

#endif /* scsi_h */
