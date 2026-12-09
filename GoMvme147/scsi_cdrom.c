//
//  scsi_cdrom.c
//  Mvme147
//
//  Created by Olivier De Smet on 16/03/2021. & Claude
//  based on the MAME model
//

#include <stdio.h>
#include <unistd.h>
#include <string.h>

#include <sys/file.h>
#include <sys/stat.h>
#include <sys/mman.h>

#include "system.h"

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>

// #define DEBUG_DEV
// #define DEBUG_CMD
// #define DEBUG_DATA
// #define DEBUG_FSA

//
// an scsi device ...
//

#define CD_TRACK_MODE1 1

// static SCSI_BUS *bus;
// static SCSI_DEV *dev;

#define STATE_MASK 0x00ff
#define SUB_SHIFT  8
#define SUB_MASK   0xff00

static enum {
    IDLE = 0,
    TARGET_SELECT_WAIT_BUS_SETTLE,
    TARGET_SELECT_WAIT_SEL_0,

    TARGET_NEXT_CONTROL,
    TARGET_WAIT_MSG_BYTE,
    TARGET_WAIT_CMD_BYTE,
    TARGET_WAIT_DATA_IN_BYTE,
    TARGET_WAIT_DATA_OUT_BYTE
} FSA_state;

static char *FSA_state_name[] = {
  "Idle", "Select_wait_bus_settle", "Select_wait_sel_0", "Target_next_control", "Target_wait_msg_byte", "Target_wait_cmd_byte", "Target_wait_data_in_byte", "Target_wait_data_out_byte"
};

static enum {
    RECV_BYTE_T_WAIT_ACK_0 = 1,
    RECV_BYTE_T_WAIT_ACK_1,
    SEND_BYTE_T_WAIT_ACK_0,
    SEND_BYTE_T_WAIT_ACK_1
} FSA_substate;

static char *FSA_substate_name[] = {
  " ", "recv_wait_ack_0", "recv_wait_ack_1", "send_wait_ack_0", "send_wait_ack_1"
};

static enum {
    SBUF_MAIN = 0,
    SBUF_SENSE
} BUF_id;

static enum {
    BC_MSG_OR_COMMAND = 0,
    BC_STATUS,
    BC_MESSAGE_1,
    BC_MESSAGE_2,
    BC_DATA_IN,
    BC_DATA_OUT,
    BC_BUS_FREE
} BC_state;

//
// scsi commands
//
static enum {
    SC_TEST_UNIT_READY               = 0x00,
    SC_REZERO                        = 0x01,
    SC_REQUEST_SENSE                 = 0x03,
    SC_FORMAT_UNIT                   = 0x04,
    SC_REASSIGN_BLOCKS               = 0x07,
    SC_READ_6                        = 0x08,
    SC_RECIEVE                       = 0x08,
    SC_WRITE_6                       = 0x0a,
    SC_SEND                          = 0x0a,
    SC_SEEK                          = 0x0b,
    SC_INQUIRY                       = 0x12,
    SC_MODE_SELECT_6                 = 0x15,
    SC_RESERVE_6                     = 0x16,
    SC_RELEASE_6                     = 0x17,
    SC_MODE_SENSE_6                  = 0x1a,
    SC_START_STOP_UNIT               = 0x1b,
    SC_RECIEVE_DIAG_RES              = 0x1c,
    SC_SEND_DIAGNOSTICS              = 0x1d,
    SC_PREVENT_ALLOW_MEDIUM_REMOVAL  = 0x1e,
    SC_READ_FORMAT_CAPACITIES        = 0x23,
    SC_READ_CAPACITY                 = 0x25,
    SC_READ_10                       = 0x28,
    SC_READ_GENERATION               = 0x29,
    SC_WRITE_10                      = 0x2a,
    SC_SEEK_10                       = 0x2b,
    SC_ERASE_10                      = 0x2c,
    SC_READ_UPDATED_BLOCK_10         = 0x2d,
    SC_WRITE_VERIFY                  = 0x2e,
    SC_VERIFY                        = 0x2f,
    SC_SEARCH_DATA_HIGH_10           = 0x30,
    SC_SEARCH_DATA_EQUAL_10          = 0x31,
    SC_SEARCH_DATA_LOW_10            = 0x32,
    SC_SET_LIMITS_10                 = 0x33,
    SC_PREFETCH                      = 0x34,
    SC_SYNC_CACHE                    = 0x35,
    SC_LOCK_UNLOCK_CACHE             = 0x36,
    SC_READ_DEFECT_DATA              = 0x37,
    SC_MEDIUM_SCAN                   = 0x38,
    SC_COMPARE                       = 0x39,
    SC_COPY_AND_VERIFY               = 0x3a,
    SC_WRITE_BUFFER                  = 0x3b,
    SC_READ_DATA_BUFFER              = 0x3c,
    SC_UPDATE_BLOCK                  = 0x3d,
    SC_READ_LONG                     = 0x3e,
    SC_WRITE_LONG                    = 0x3f,
    SC_CHANGE_DEFINITION             = 0x40,
    SC_WRITE_SAME                    = 0x41,
    SC_READ_SUB_CHANNEL              = 0x42,
    SC_READ_TOC_PMA_ATIP             = 0x43,
    SC_READ_HEADER                   = 0x44,
    SC_PLAY_AUDIO_10                 = 0x45,
    SC_GET_CONFIGURATION             = 0x46,
    SC_PLAY_AUDIO_MSF                = 0x47,
    SC_PLAY_AUDIO_TRACK_INDEX        = 0x48,
    SC_PLAY_RELATIVE_10              = 0x49,
    SC_GET_EVENT_STATUS_NOTIFICATION = 0x4a,
    SC_PAUSE_RESUME                  = 0x4b,
    SC_LOG_SELECT                    = 0x4c,
    SC_LOG_SENSE                     = 0x4d,
    SC_STOP_PLAY_SCAN                = 0x4e,
    SC_XDWRITE                       = 0x50,
    SC_XPWRITE                       = 0x51,
    SC_READ_DISC_INFORMATION         = 0x51,
    SC_READ_TRACK_INFORMATION        = 0x52,
    SC_XDREAD                        = 0x52,
    SC_RESERVE_TRACK                 = 0x53,
    SC_SEND_OPC_INFORMATION          = 0x54,
    SC_MODE_SELECT_10                = 0x55,
    SC_RESERVE_10                    = 0x56,
    SC_RELEASE_10                    = 0x57,
    SC_REPAIR_TRACK                  = 0x58,
    SC_READ_MASTER_CUE               = 0x59,
    SC_MODE_SENSE_10                 = 0x5a,
    SC_CLOSE_TRACK_SESSION           = 0x5b,
    SC_READ_BUFFER_CAPACITY          = 0x5c,
    SC_SEND_CUE_SHEET                = 0x5d,
    SC_PERSISTENT_RESERVE_IN         = 0x5e,
    SC_PERSISTENT_RESERVE_OUT        = 0x5f,
    SC_XDWRITE_EXTENDED              = 0x80,
    SC_REBUILD                       = 0x81,
    SC_REGENERATE                    = 0x82,
    SC_EXTENDED_COPY                 = 0x83,
    SC_RECEIVE_COPY_RESULTS          = 0x84,
    SC_REPORT_LUNS                   = 0xa0,
    SC_BLANK                         = 0xa1,
    SC_SEND_EVENT                    = 0xa2,
    SC_REPORT_DEVICE_IDENTIFIER      = 0xa3,
    SC_SEND_KEY                      = 0xa3,
    SC_REPORT_KEY                    = 0xa4,
    SC_SET_DEVICE_IDENTIFIER         = 0xa4,
    SC_PLAY_AUDIO_12                 = 0xa5,
    SC_LOAD_UNLOAD_MEDIUM            = 0xa6,
    SC_MOVE_MEDIUM_ATTACHED          = 0xa7,
    SC_SET_READ_AHEAD                = 0xa7,
    SC_READ_12                       = 0xa8,
    SC_PLAY_RELATIVE_12              = 0xa9,
    SC_WRITE_12                      = 0xaa,
    SC_ERASE_12                      = 0xac,
    SC_GET_PERFORMANCE               = 0xac,
    SC_READ_DVD_STRUCTURE            = 0xad,
    SC_WRITE_AND_VERIFY_12           = 0xae,
    SC_VERIFY_12                     = 0xaf,
    SC_SEARCH_DATA_HIGH_12           = 0xb0,
    SC_SEARCH_DATA_EQUAL_12          = 0xb1,
    SC_SEARCH_DATA_LOW_12            = 0xb2,
    SC_SET_LIMITS_12                 = 0xb3,
    SC_READ_ELEMENT_STATUS_ATTACHED  = 0xb4,
    SC_SET_STREAMING                 = 0xb6,
    SC_READ_DEFECT_DATA_12           = 0xb7,
    SC_READ_CD_MSF                   = 0xb9,
    SC_SCAN_MMC                      = 0xba,
    SC_SET_CD_SPEED                  = 0xbb,
    SC_PLAY_CD                       = 0xbc,
    SC_MECHANISM_STATUS              = 0xbd,
    SC_READ_CD                       = 0xbe,
    SC_SEND_DVD_STRUCTURE            = 0xbf
} SCSI_cmd;

//
// scsi message
//
static enum {
    SM_COMMAND_COMPLETE              = 0x00,
    SM_EXTENDED_MSG                  = 0x01,
    SM_SAVE_DATA_PTR                 = 0x02,
    SM_RESTORE_PTR                   = 0x03,
    SM_DISCONNECT                    = 0x04,
    SM_INITIATOR_ERROR               = 0x05,
    SM_ABORT                         = 0x06,
    SM_MSG_REJECT                    = 0x07,
    SM_NOP                           = 0x08,
    SM_MSG_PARITY                    = 0x09,
    SM_LCMD_COMPLETE                 = 0x0a,
    SM_LCMD_COMPLETE_F               = 0x0b,
    SM_BUS_DEVICE_RESET              = 0x0c,
    SM_ABORT_TAG                     = 0x0d,
    SM_CLEAR_QUEUE                   = 0x0e,
    SM_INIT_RECOVERY                 = 0x0f,
    SM_RELEASE_RECOVERY              = 0x10,
    SM_TERMINATE_IO                  = 0x11,
    SM_SIMPLE_QUEUE                  = 0x20,
    SM_HEAD_QUEUE                    = 0x21,
    SM_ORDERED_QUEUE                 = 0x22,
    SM_IGNORE_WIDE_RES               = 0x23
} SCSI_message;

//
// scsi status return
//
static enum {
    SS_GOOD                          = 0x00,
    SS_CHECK_CONDITION               = 0x02,
    SS_CONDITION_MET                 = 0x04,
    SS_BUSY                          = 0x08,
    SS_INT_GOOD                      = 0x10,
    SS_INT_CONDITION_MET             = 0x14,
    SS_RESV_CONFLICT                 = 0x18,
    SS_TERMINATED                    = 0x22,
    SS_QUEUE_FULL                    = 0x28
} SCSI_status;

//
// scsi sense keys
//
static enum {
    SK_NO_SENSE                      = 0x00,
    SK_RECOVERED_ERROR               = 0x01,
    SK_NOT_READY                     = 0x02,
    SK_MEDIUM_ERROR                  = 0x03,
    SK_HARDWARE_ERROR                = 0x04,
    SK_ILLEGAL_REQUEST               = 0x05,
    SK_UNIT_ATTENTION                = 0x06,
    SK_DATA_PROTECT                  = 0x07,
    SK_BLANK_CHECK                   = 0x08,
    SK_VENDOR_SPECIFIC               = 0x09,
    SK_COPY_ABORTED                  = 0x0a,
    SK_ABORTED_COMMAND               = 0x0b,
    SK_VOLUME_OVERFLOW               = 0x0d,
    SK_MISCOMPARE                    = 0x0e,
    SK_COMPLETED                     = 0x0f
} SCSI_sense_keys;

//
// scsi addtional sense code qualifiers
//
static enum {
    SK_ASC_INVALID_COMMAND            = 0x20,
    SK_ASC_LBA_OUT_OF_RANGE           = 0x21,
    SK_ASC_INVALID_FIELD_IN_CDB       = 0x24,
    SK_ASC_LOGICAL_UNIT_NOT_SUPPORTED = 0x25,
    SK_ASC_SAVING_NOT_SUPPORTED       = 0x39,
    SK_ASC_MEDIUM_NOT_PRESENT         = 0x3a,
    SK_ASC_ILLEGAL_MODE_FOR_TRACK     = 0x64
} SCSI_sense_code_qualifiers;

static char *command_names[256] = {
    /* 00 */ "TEST_UNIT_READY", "REZERO", "?", "REQUEST_SENSE", "FORMAT_UNIT", "?", "?", "REASSIGN_BLOCKS",
    /* 08 */ "READ_6/RECIEVE", "?", "WRITE_6/SEND", "SEEK", "?", "?", "?", "?",
    /* 10 */ "?", "?", "INQUIRY", "?", "?", "MODE_SELECT_6", "RESERVE_6", "RELEASE_6",
    /* 18 */ "?", "?", "MODE_SENSE_6", "START_STOP_UNIT", "RECIEVE_DIAG_RES", "SEND_DIAGNOSTICS", "PREVENT_ALLOW_MEDIUM_REMOVAL", "?",
    /* 20 */ "?", "?", "?", "READ_FORMAT_CAPACITIES", "?", "READ_CAPACITY", "?", "?",

    /* 28 */ "READ_10", "READ_GENERATION", "WRITE_10", "SEEK_10", "ERASE_10", "READ_UPDATED_BLOCK_10", "WRITE_VERIFY", "VERIFY",
    /* 30 */ "SEARCH_DATA_HIGH_10", "SEARCH_DATA_EQUAL_10", "SEARCH_DATA_LOW_10", "SET_LIMITS_10", "PREFETCH", "SYNC_CACHE", "LOCK_UNLOCK_CACHE", "READ_DEFECT_DATA",
    /* 38 */ "MEDIUM_SCAN", "COMPARE", "COPY_AND_VERIFY", "WRITE_BUFFER", "READ_DATA_BUFFER", "UPDATE_BLOCK", "READ_LONG", "WRITE_LONG",
    /* 40 */ "CHANGE_DEFINITION", "WRITE_SAME", "READ_SUB_CHANNEL", "READ_TOC_PMA_ATIP", "READ_HEADER", "PLAY_AUDIO_10", "GET_CONFIGURATION", "PLAY_AUDIO_MSF",
    /* 48 */ "PLAY_AUDIO_TRACK_INDEX", "PLAY_RELATIVE_10", "GET_EVENT_STATUS_NOTIFICATION", "PAUSE_RESUME", "LOG_SELECT", "LOG_SENSE", "STOP_PLAY_SCAN", "?",
    /* 50 */ "XDWRITE", "READ_DISC_INFORMATION/XPWRITE", "READ_TRACK_INFORMATION/XDREAD", "RESERVE_TRACK", "SEND_OPC_INFORMATION", "MODE_SELECT_10", "RESERVE_10", "RELEASE_10",
    /* 58 */ "REPAIR_TRACK", "READ_MASTER_CUE", "MODE_SENSE_10", "CLOSE_TRACK_SESSION", "READ_BUFFER_CAPACITY", "SEND_CUE_SHEET", "PERSISTENT_RESERVE_IN", "PERSISTENT_RESERVE_OUT",
    /* 60 */ "?", "?", "?", "?", "?", "?", "?", "?",
    /* 68 */ "?", "?", "?", "?", "?", "?", "?", "?",
    /* 70 */ "?", "?", "?", "?", "?", "?", "?", "?",
    /* 78 */ "?", "?", "?", "?", "?", "?", "?", "?",
    /* 80 */ "XDWRITE_EXTENDED", "REBUILD", "REGENERATE", "EXTENDED_COPY", "RECEIVE_COPY_RESULTS", "?", "?", "?",
    /* 88 */ "?", "?", "?", "?", "?", "?", "?", "?",
    /* 90 */ "?", "?", "?", "?", "?", "?", "?", "?",
    /* 98 */ "?", "?", "?", "?", "?", "?", "?", "?",
    /* a0 */ "REPORT_LUNS", "BLANK", "SEND_EVENT", "REPORT_DEVICE_IDENTIFIER/SEND_KEY", "SET_DEVICE_IDENTIFIER/REPORT_KEY", "PLAY_AUDIO_12", "LOAD_UNLOAD_MEDIUM", "MOVE_MEDIUM_ATTACHED/SET_READ_AHEAD",
    /* a8 */ "READ_12", "PLAY_RELATIVE_12", "WRITE_12", "?", "ERASE_12/GET_PERFORMANCE", "READ_DVD_STRUCTURE", "WRITE_AND_VERIFY_12", "VERIFY_12",
    /* b0 */ "SEARCH_DATA_HIGH_12", "SEARCH_DATA_EQUAL_12", "SEARCH_DATA_LOW_12", "SET_LIMITS_12", "READ_ELEMENT_STATUS_ATTACHED", "?", "SET_STREAMING", "READ_DEFECT_DATA_12",
    /* b8 */ "?", "READ_CD_MSF", "SCAN_MMC", "SET_CD_SPEED", "PLAY_CD", "MECHANISM_STATUS", "READ_CD", "SEND_DVD_STRUCTURE",
    /* c0 */ "?", "?", "?", "?", "?", "?", "?", "?",
    /* c8 */ "?", "?", "?", "?", "?", "?", "?", "?",
    /* d0 */ "?", "?", "?", "?", "?", "?", "?", "?",
    /* d8 */ "?", "?", "?", "?", "?", "?", "?", "?",
    /* e0 */ "?", "?", "?", "?", "?", "?", "?", "?",
    /* e8 */ "?", "?", "?", "?", "?", "?", "?", "?",
    /* f0 */ "?", "?", "?", "?", "?", "?", "?", "?",
    /* f8 */ "?", "?", "?", "?", "?", "?", "?", "?",
};

//
// SCSI cdrom models
//

struct cdrom_desc {
    char *manufacturer;
    char *product;
    char *revision;
    BYTE inquiry_data;
    BYTE compliance;
};

static const struct cdrom_desc _cdrom_desc[] = {
    {"Sony", "CDU-76S", "1.0", 0x00, 0x02},                 // apple cdrom
    {"DEC     ", "RRD45   (C) DEC ", "0436", 0x98, 0x02},   //
    {"TOSHIBA ", "XM5701TASUN12XCD", "0997", 0x98, 0x02},   // SUN model
    {"TOSHIBA ", "CD-ROM XM-3301TA", "0272", 0x88, 0x02}
};

#define CDMODEL 0

//
// controll
//

static void _doFSA(SCSI_DEV *dev, bool timeout);

static scsi_control *buf_control_push(SCSI_DEV *dev) {
    if(dev->buf_control_wpos == sizeof(dev->buf_control)/sizeof(scsi_control))
        fprintf(stderr, "  [CD] dev%d buf_control overflow\n", dev->id);

    scsi_control *c = dev->buf_control + dev->buf_control_wpos;
    dev->buf_control_wpos++;
    return c;
}

static scsi_control *buf_control_pop(SCSI_DEV *dev) {
    if(dev->buf_control_rpos == dev->buf_control_wpos)
        fprintf(stderr, "  [CD] dev%d buf_control underflow\n", dev->id);

    scsi_control *c = dev->buf_control + dev->buf_control_rpos;
    dev->buf_control_rpos++;
    if(dev->buf_control_rpos == dev->buf_control_wpos)
        dev->buf_control_rpos = dev->buf_control_wpos = 0;
    return c;
}

static void scsi_status_complete(SCSI_DEV *dev, BYTE st) {
    scsi_control *c;
    c = buf_control_push(dev);
    c->action = BC_STATUS;
    c->param1 = st;
    c = buf_control_push(dev);
    c->action = BC_MESSAGE_1;
    c->param1 = SM_COMMAND_COMPLETE;
    c = buf_control_push(dev);
    c->action = BC_BUS_FREE;
}

static bool scsi_command_done(BYTE command, BYTE length) {
    if(!length)
        return false;
    switch(command >> 5) {
    case 0: return length == 6;
    case 1: return length == 10;
    case 2: return length == 10;
    case 3: return true;
    case 4: return true;
    case 5: return length == 12;
    case 6: return true;
    case 7: return true;
    }
    return true;
}

static void scsi_data_in(SCSI_DEV *dev, int buf, int size) {
/*    if((VERBOSE & LOG_DATA_SENT) && buf == 0) {
        std::string dt = "";
        int sz = size;
        if(sz > 50)
            sz = 50;
        for(int i=0; i<sz; i++)
            dt += util::string_format(" %02x", dev->cmd_buffer[i]);
        if(size > sz)
            dt += " ...";
        LOGMASKED(LOG_DATA_SENT, "Sending data (%d)%s\n", size, dt);
    } */
    scsi_control *c;
    c = buf_control_push(dev);
    c->action = BC_DATA_IN;
    c->param1 = buf;
    c->param2 = size;
}

static void scsi_data_out(SCSI_DEV *dev, int buf, int size) {
    scsi_control *c;
    c = buf_control_push(dev);
    c->action = BC_DATA_OUT;
    c->param1 = buf;
    c->param2 = size;
}

static void sense(SCSI_DEV *dev, bool deferred, BYTE key, BYTE asc, BYTE ascq) {
    memset(dev->sense_buffer, 0, sizeof(dev->sense_buffer));
    dev->sense_buffer[0] = deferred ? 0x71 : 0x70;
    dev->sense_buffer[2] = key;
    dev->sense_buffer[7] = sizeof(dev->sense_buffer) - 8;
    dev->sense_buffer[12] = asc;
    dev->sense_buffer[13] = ascq;
}

static void scsi_unknown_command(SCSI_DEV *dev) {
    char txt[160];
    int c = sprintf(txt, "  [CD] dev%d unhandled command %02x %s (%d):", dev->id, dev->cmd_buffer[0],
                    command_names[dev->cmd_buffer[0]], dev->cmd_size);
    for (int i = 0; i < (int)dev->cmd_size && i < 16; i++)
        c += sprintf(txt + c, " %02x", dev->cmd_buffer[i]);
    fprintf(stderr, "%s\n", txt);
    scsi_status_complete(dev, SS_CHECK_CONDITION);
    sense(dev, false, SK_ILLEGAL_REQUEST, SK_ASC_INVALID_COMMAND, 0);
}

// CHECK CONDITION, ILLEGAL REQUEST with the given additional sense code
static void scsi_illegal(SCSI_DEV *dev, BYTE asc) {
    scsi_status_complete(dev, SS_CHECK_CONDITION);
    sense(dev, false, SK_ILLEGAL_REQUEST, asc, 0);
}

#define MIN(a,b) (((a)<(b))?(a):(b))

//
// SCSI command minimal, not used
//
static void scsi_command_base(SCSI_DEV *dev) {
    switch(dev->cmd_buffer[0]) {
        case SC_REZERO:
            fprintf(stderr, "  [CD] dev%d command REZERO\n", dev->id);
            scsi_status_complete(dev, SS_GOOD);
            break;
        case SC_REQUEST_SENSE: {
#ifdef DEBUG_CMD
            fprintf(stderr, "  [CD] dev%d command REQUEST SENSE alloc=%d key=%x asc=%02x\n", dev->id, dev->cmd_buffer[4],
                    dev->sense_buffer[2] & 0x0f, dev->sense_buffer[12]);
#endif
            int size = dev->cmd_buffer[4] ? MIN(dev->cmd_buffer[4], sizeof(dev->sense_buffer)) : 4;
            // the sense data are reported once : copy them (the transfer uses the copy), then clear them
            memcpy(dev->cmd_buffer, dev->sense_buffer, size);
            sense(dev, false, SK_NO_SENSE, 0, 0);
            scsi_data_in(dev, SBUF_MAIN, size);
            scsi_status_complete(dev, SS_GOOD);
            break;
        }
        default:
            scsi_unknown_command(dev);
            break;
    }
}

//
// image disk
//

static bool cdrom_read_data(SCSI_DISC *disc, DWORD sector, BYTE *buffer, BYTE mode) {
    if (disc->disk == NULL || sector >= disc->totalsectors)
        return false;
    memcpy(buffer, disc->disk + (size_t)sector * disc->bytes_per_sector, disc->bytes_per_sector);    // size_t: > 4 GB
    return true;
}
static bool cdrom_write_data(SCSI_DISC *disc, DWORD sector, BYTE *buffer, BYTE mode) {
    fprintf(stderr, "  devX write on a cdrom ??\n");
//    memcpy(disc->disk + lba * disc->bytes_per_sector, block, disc->bytes_per_sector);
    return false;
}

//
// SCSI command for a disk
//

static char __buff[512];

static void scsi_message(SCSI_DEV *dev) {
    if(dev->cmd_buffer[0] & 0x80) {
        dev->identify = dev->cmd_buffer[0];
        return;
    }
    int c = sprintf(__buff, "  [CD] dev%d Unknown message ", dev->id);
    for (int i=0; i != dev->cmd_size; i++)
        c += sprintf(__buff+c, "%02x", dev->cmd_buffer[i]);
    __buff[c] = 0x00;
    fprintf(stderr, "%s\n", __buff);
}

static BYTE get_lun(SCSI_DEV *dev, BYTE def) {
    if(dev->identify & 0x80)
        // lower 3 bits contain LUNTRN
        return dev->identify & 0x07;
    return def;
}

static void bad_lun(SCSI_DEV *dev) {
    scsi_status_complete(dev, SS_CHECK_CONDITION);
    sense(dev, false, SK_ILLEGAL_REQUEST, SK_ASC_LOGICAL_UNIT_NOT_SUPPORTED, 0);
}

// specific cdrom

static void scsi_set_blocksize(SCSI_DEV *dev, int block_size) {
    if (block_size == 0 || dev->disc.bytes_per_sector == 0 || dev->disc.bytes_per_sector % block_size) {
        // the status (GOOD) has already been queued with the data out phase : the value is ignored
        fprintf(stderr, "  [CD] dev%d block size %d ignored : must be a factor of the sector size\n", dev->id, block_size);
        return;
    }
    dev->disc.bytes_per_block = block_size;
}
static BYTE scsi_get_data(SCSI_DEV *dev, BYTE id, DWORD pos) {
    BYTE data = 0;
    switch(id) {
        case SBUF_MAIN:
#ifdef DEBUG_DATA
            fprintf(stderr, "  [CD] dev%d scsi_get_data MAIN, id:%d pos:%d data:%02x %c\n", dev->id, id, pos, dev->cmd_buffer[pos], dev->cmd_buffer[pos] >= 0x20 && dev->cmd_buffer[pos] < 0x7f ? (char)dev->cmd_buffer[pos] : ' ');
#endif
            data = dev->cmd_buffer[pos];
            break;
        case SBUF_SENSE:
            data = dev->sense_buffer[pos];
            break;
        case 2:
            {
                DWORD sector = (DWORD)(((uint64_t)dev->disc.lba * dev->disc.bytes_per_block + pos) / dev->disc.bytes_per_sector);
                DWORD extra_pos = (DWORD)(((uint64_t)dev->disc.lba * dev->disc.bytes_per_block) % dev->disc.bytes_per_sector);
                if (sector != dev->disc.cur_sector) {
                    dev->disc.cur_sector = sector;
//                    memcpy(dev->disc.data, dev->disc.disk+dev->disc.cur_lba, dev->disc.bytes_per_sector);
                    if(!cdrom_read_data(&dev->disc, sector, dev->disc.block, CD_TRACK_MODE1)) {
                        fprintf(stderr, "CD READ ERROR !\n");
                        memset(dev->disc.block, 0, sizeof(dev->disc.block));
                    }
                }
                data = dev->disc.block[(pos + extra_pos) & (dev->disc.bytes_per_sector-1)];
            }
            break;
        default:
            fprintf(stderr, "  [CD] dev%d scsi_get_data - unknown id\n", dev->id);
            break;
    }
#ifdef DEBUG_DATA
    fprintf(stderr, "  [CD] dev%d scsi_get_data, id:%d pos:%d data:%02x %c\n", dev->id, id, pos, data, data >= 0x20 && data < 0x7f ? (char)data : ' ');
#endif
    return data;
}

//
// specific cdrom
//
static void scsi_put_data(SCSI_DEV *dev, BYTE id, DWORD pos, BYTE data) {
#ifdef DEBUG_DATA
    fprintf(stderr, "  [CD] dev%d scsi_put_data, id:%d pos:%d data:%02x %c\n", dev->id, id, pos, data, data >= 0x20 && data < 0x7f ? (char)data : ' ');
#endif
    switch(id) {
        case SBUF_MAIN:
#ifdef DEBUG_DATA
            fprintf(stderr, "  [CD] dev%d scsi_put_data MAIN, id:%d pos:%d data:%02x %c\n", dev->id, id, pos, data, data >= 0x20 && data < 0x7f ? (char)data : ' ');
#endif
            dev->cmd_buffer[pos] = data;
            break;
        case SBUF_SENSE:
            dev->sense_buffer[pos] = data;
            break;
        case 2:
            if (pos < sizeof(dev->disc.mode_data)) {
                dev->disc.mode_data[pos] = data;
                if(pos == sizeof(dev->disc.mode_data) - 1) {
                    if (dev->disc.mode_data[3] == 8)
                        scsi_set_blocksize(dev, (dev->disc.mode_data[9] << 16) | (dev->disc.mode_data[10] << 8) | (dev->disc.mode_data[11] << 0));
                }
            }
            break;
        default:
            fprintf(stderr, "  [CD] dev%d scsi_put_data - unknown id\n", dev->id);
    }
}

static void return_no_cd(SCSI_DEV *dev) {
    sense(dev, false, SK_NOT_READY, SK_ASC_MEDIUM_NOT_PRESENT, 0);
    scsi_status_complete(dev, SS_CHECK_CONDITION);
}

static void device_reset_bus(SCSI_DEV *dev) {
    dev->state = dev->substate = IDLE;
    dev->buf_control_rpos = dev->buf_control_wpos = 0;
    dev->identify = 0;
    dev->data_buffer_size = 0;
    dev->data_buffer_pos = 0;
    bus_scsi_data_write(dev->refid, 0);
    bus_scsi_ctrl_write(dev->refid, 0, S_ALL);
    bus_scsi_ctrl_wait(dev->refid, S_SEL|S_BSY|S_RST, S_ALL);
}



// specific disk
static void device_reset(SCSI_DEV *dev) {
    device_reset_bus(dev);
    
//    harddisk = image->get_hard_disk_file();
    if(dev->disc.disk == NULL) {
//        dev->id = -1;
        dev->disc.bytes_per_sector = 0;
    } else {
/*        const hard_disk_info *hdinfo = hard_disk_get_info(harddisk);
        dev->disc.bytes_per_sector = hdinfo->sectorbytes;

        chd_file *chd = image->get_chd_file();
        if(chd != nullptr)
            chd->read_metadata(HARD_DISK_IDENT_METADATA_TAG, 0, m_inquiry_data); */
    }
    dev->disc.cur_lba = -1;
}

//
// helpers : capacity, addresses, TOC
//

// number of logical blocks (of bytes_per_block bytes) on the disc
static DWORD cd_capacity(SCSI_DEV *dev) {
    if (dev->disc.disk == NULL || dev->disc.bytes_per_block == 0)
        return 0;
    return dev->disc.totalsectors * (dev->disc.bytes_per_sector / dev->disc.bytes_per_block);
}

// a READ must stay on the disc : the image would be read past its end otherwise
static bool cd_check_read(SCSI_DEV *dev) {
    if (dev->disc.disk == NULL) {
        return_no_cd(dev);
        return false;
    }
    if ((uint64_t)dev->disc.lba + dev->disc.blocks > cd_capacity(dev)) {
        scsi_illegal(dev, SK_ASC_LBA_OUT_OF_RANGE);
        return false;
    }
    return true;
}

// address field of the TOC / sub-channel data : LBA (logical blocks) or MSF (2 seconds pre-gap)
// sector is in 2048 bytes CD sectors
static void cd_put_addr(SCSI_DEV *dev, BYTE *p, DWORD sector, bool msf) {
    if (msf) {
        DWORD f = sector + 150;
        p[0] = 0;
        p[1] = (BYTE)(f / (75 * 60));
        p[2] = (BYTE)((f / 75) % 60);
        p[3] = (BYTE)(f % 75);
    } else {
        DWORD lba = sector * (dev->disc.bytes_per_sector / dev->disc.bytes_per_block);
        p[0] = (lba >> 24) & 0xff;
        p[1] = (lba >> 16) & 0xff;
        p[2] = (lba >> 8) & 0xff;
        p[3] = lba & 0xff;
    }
}

//
// READ DISC INFORMATION (0x51, MMC) : finalized single session CD-ROM, one data track.
// NetBSD's cd(4) calls it after READ CAPACITY (read_cd_capacity) and then reads the
// last track with READ TRACK INFORMATION : when it fails, the disc size is wrong
// (seen : 131073 sectors for a 160753 sectors image, mount_cd9660 "bread error 22").
//
static void scsi_read_disc_info(SCSI_DEV *dev) {
    if (dev->disc.disk == NULL) {
        return_no_cd(dev);
        return;
    }
    if (dev->cmd_buffer[1] & 0x07) {                // data type other than 000 (standard disc information)
        scsi_illegal(dev, SK_ASC_INVALID_FIELD_IN_CDB);
        return;
    }
    int alloc = (dev->cmd_buffer[7] << 8) | dev->cmd_buffer[8];
    BYTE *d = dev->cmd_buffer;
    memset(d, 0, 34);
    d[1]  = 32;                                     // disc information length (34 - 2)
    d[2]  = 0x0E;                                   // not erasable, last session complete, disc finalized
    d[3]  = 1;                                      // first track on the disc
    d[4]  = 1;                                      // number of sessions (LSB)
    d[5]  = 1;                                      // first track in the last session (LSB)
    d[6]  = 1;                                      // last track in the last session (LSB)
    d[7]  = 0x00;                                   // no disc id, no bar code, no application code
    d[8]  = 0x00;                                   // disc type : CD-DA or CD-ROM
    d[16] = d[17] = d[18] = d[19] = 0xFF;           // last session lead-in start : none (finalized)
    d[20] = d[21] = d[22] = d[23] = 0xFF;           // last possible lead-out start : none
    int n = alloc < 34 ? alloc : 34;
    if (n > 0)
        scsi_data_in(dev, SBUF_MAIN, n);
    scsi_status_complete(dev, SS_GOOD);
}

//
// READ TRACK INFORMATION (0x52, MMC) : track 1 = the whole image, mode 1 data, complete.
//   address type 0 : LBA (any LBA on the disc is in track 1), 1 : track number, 2 : session number
//
static void scsi_read_track_info(SCSI_DEV *dev) {
    if (dev->disc.disk == NULL) {
        return_no_cd(dev);
        return;
    }
    DWORD addr = ((DWORD)dev->cmd_buffer[2] << 24) | (dev->cmd_buffer[3] << 16) | (dev->cmd_buffer[4] << 8) | dev->cmd_buffer[5];
    DWORD blocks = cd_capacity(dev);
    bool ok;
    switch (dev->cmd_buffer[1] & 0x03) {
        case 0:  ok = (addr < blocks); break;       // LBA
        case 1:  ok = (addr == 1);     break;       // track number
        case 2:  ok = (addr == 1);     break;       // session number
        default: ok = false;           break;
    }
    if (!ok) {
        scsi_illegal(dev, SK_ASC_INVALID_FIELD_IN_CDB);
        return;
    }
    int alloc = (dev->cmd_buffer[7] << 8) | dev->cmd_buffer[8];
    BYTE *d = dev->cmd_buffer;
    memset(d, 0, 36);
    d[1]  = 34;                                     // track information length (36 - 2)
    d[2]  = 1;                                      // track number (LSB)
    d[3]  = 1;                                      // session number (LSB)
    d[5]  = 0x04;                                   // track mode : data, recorded uninterrupted
    d[6]  = 0x01;                                   // not blank, not reserved, data mode 1
    d[7]  = 0x00;                                   // no next writable / last recorded address valid flag
    // 8-11 : track start address = 0
    d[24] = (blocks >> 24) & 0xff;                  // track size, in logical blocks
    d[25] = (blocks >> 16) & 0xff;
    d[26] = (blocks >> 8) & 0xff;
    d[27] = blocks & 0xff;
    DWORD last = blocks ? blocks - 1 : 0;           // last recorded address
    d[28] = (last >> 24) & 0xff;
    d[29] = (last >> 16) & 0xff;
    d[30] = (last >> 8) & 0xff;
    d[31] = last & 0xff;
    int n = alloc < 36 ? alloc : 36;
    if (n > 0)
        scsi_data_in(dev, SBUF_MAIN, n);
    scsi_status_complete(dev, SS_GOOD);
}

//
// READ TOC/PMA/ATIP (0x43) : the image is a single session disc with one data track (mode 1)
// starting at sector 0, the lead-out is after the last sector.
//   format 0 : TOC, format 1 : session information, format 2 : full TOC (raw Q sub-channel, always MSF)
//   format 3 (PMA), 4 (ATIP) : only on recordable media -> ILLEGAL REQUEST
//
#define CD_CTL_DATA     0x14            // ADR 1 (Q mode 1 : position), control 4 (data track, copy not permitted)

static void scsi_read_toc(SCSI_DEV *dev) {
    BYTE *d = dev->cmd_buffer;
    const bool msf = (d[1] & 0x02) != 0;
    BYTE format = d[2] & 0x0f;
    const BYTE start = d[6];                    // starting track / session number
    const int size = (d[7] << 8) | d[8];        // allocation length
    const DWORD leadout = dev->disc.totalsectors;
    int pos;

    if (format == 0)                            // SFF-8020 : the format is in the control byte (bits 7-6)
        format = (d[9] >> 6) & 3;
#ifdef DEBUG_CMD
    fprintf(stderr, "  [CD] dev%d command READ TOC format=%d msf=%d start=%d alloc=%d\n", dev->id, format, msf, start, size);
#endif
    if (dev->disc.disk == NULL) {
        return_no_cd(dev);
        return;
    }
    switch (format) {
    case 0:                                     // TOC : track descriptors from "start", then the lead-out
        if (start > 1 && start != 0xAA) {
            scsi_illegal(dev, SK_ASC_INVALID_FIELD_IN_CDB);
            return;
        }
        memset(d, 0, 4 + 2 * 8);
        pos = 4;
        if (start <= 1) {
            d[pos + 1] = CD_CTL_DATA;
            d[pos + 2] = 1;                     // track 1
            cd_put_addr(dev, &d[pos + 4], 0, msf);
            pos += 8;
        }
        d[pos + 1] = CD_CTL_DATA;
        d[pos + 2] = 0xAA;                      // lead-out
        cd_put_addr(dev, &d[pos + 4], leadout, msf);
        pos += 8;
        d[2] = 1;                               // first track
        d[3] = 1;                               // last track
        break;

    case 1:                                     // session information : first track of the last session
        memset(d, 0, 12);
        d[2] = 1;                               // first session
        d[3] = 1;                               // last session
        d[5] = CD_CTL_DATA;
        d[6] = 1;                               // first track in the last session
        cd_put_addr(dev, &d[8], 0, msf);
        pos = 12;
        break;

    case 2: {                                   // full TOC : points A0, A1, A2 and track 1, session 1
        static const BYTE points[4] = { 0xA0, 0xA1, 0xA2, 0x01 };
        memset(d, 0, 4 + 4 * 11);
        d[2] = 1;                               // first session
        d[3] = 1;                               // last session
        pos = 4;
        for (int i = 0; i < 4; i++) {
            BYTE *e = &d[pos];
            e[0] = 1;                           // session
            e[1] = CD_CTL_DATA;
            e[2] = 0;                           // TNO : lead-in
            e[3] = points[i];                   // POINT
            // e[4..6] : ATIME (min, sec, frame) in the lead-in, e[7] zero
            switch (points[i]) {
            case 0xA0: e[8] = 1; e[9] = 0x00; break;    // first track, disc type CD-DA / CD-ROM
            case 0xA1: e[8] = 1; break;                 // last track
            case 0xA2: {                                 // start of the lead-out
                BYTE a[4];
                cd_put_addr(dev, a, leadout, true);
                e[8] = a[1]; e[9] = a[2]; e[10] = a[3];
                break;
            }
            default:  e[8] = 0; e[9] = 2; e[10] = 0; break;  // track 1 at 00:02:00
            }
            pos += 11;
        }
        break;
    }

    default:                                    // PMA, ATIP, reserved : not on a pressed CD-ROM
        scsi_illegal(dev, SK_ASC_INVALID_FIELD_IN_CDB);
        return;
    }
    d[0] = ((pos - 2) >> 8) & 0xff;             // TOC data length (without itself)
    d[1] = (pos - 2) & 0xff;
    if (pos > size)
        pos = size;
    if (pos > 0)
        scsi_data_in(dev, SBUF_MAIN, pos);
    scsi_status_complete(dev, SS_GOOD);
}

//
// READ SUB-CHANNEL (0x42) : no audio play, the head is at the start of track 1
//
static void scsi_read_sub_channel(SCSI_DEV *dev) {
    BYTE *d = dev->cmd_buffer;
    const bool msf = (d[1] & 0x02) != 0;
    const bool subq = (d[2] & 0x40) != 0;
    const BYTE format = d[3];
    const int size = (d[7] << 8) | d[8];
    int pos = 4;

#ifdef DEBUG_CMD
    fprintf(stderr, "  [CD] dev%d command READ SUB-CHANNEL subq=%d format=%d msf=%d alloc=%d\n", dev->id, subq, format, msf, size);
#endif
    if (dev->disc.disk == NULL) {
        return_no_cd(dev);
        return;
    }
    if (subq && (format < 1 || format > 3)) {
        scsi_illegal(dev, SK_ASC_INVALID_FIELD_IN_CDB);
        return;
    }
    memset(d, 0, 24);
    d[1] = 0x15;                                // audio status : no current audio status to return
    if (subq) {
        d[4] = format;
        if (format == 1) {                      // current position
            d[5] = CD_CTL_DATA;
            d[6] = 1;                           // track
            d[7] = 1;                           // index
            cd_put_addr(dev, &d[8], 0, msf);    // absolute address
            cd_put_addr(dev, &d[12], 0, msf);   // track relative address
            if (msf) {                          // relative MSF has no pre-gap
                d[12] = d[13] = d[14] = d[15] = 0;
            }
            pos = 16;
        } else {                                // media catalog number, ISRC : not valid (MCVal/TCVal = 0)
            if (format == 3)
                d[6] = 1;                       // track number for ISRC
            pos = 24;
        }
    }
    d[3] = pos - 4;                             // sub-channel data length
    if (pos > size)
        pos = size;
    if (pos > 0)
        scsi_data_in(dev, SBUF_MAIN, pos);
    scsi_status_complete(dev, SS_GOOD);
}

// specific cdrom
static void scsi_command(SCSI_DEV *dev) {
    // int blocks;
    if(dev->cmd_buffer[0] != SC_READ_6) {
#ifdef DEBUG_CMD
        fprintf(stderr, "  [CD] dev%d command %02x %02x %02x %02x %02x %02x\n", dev->id,
            dev->cmd_buffer[0], dev->cmd_buffer[1], dev->cmd_buffer[2],
            dev->cmd_buffer[3], dev->cmd_buffer[4], dev->cmd_buffer[5]);
#endif
    }

/*    // check for media change
    if((cdrom != image->get_cdrom_file()) && (dev->cmd_buffer[0] != SC_INQUIRY)) {
        // clear media change condition
        // cdrom = image->get_cdrom_file();
        dev->disc.cur_sector = -1;

        // report unit attention condition
        sense(dev, false, SK_UNIT_ATTENTION, 0, 0);
        scsi_status_complete(dev, SS_CHECK_CONDITION);
        return;
    } */

    // only LUN 0 exists (INQUIRY answers 0x7F itself for the other LUNs)
    {
        const BYTE cmd = dev->cmd_buffer[0];
        if (cmd != SC_INQUIRY && get_lun(dev, dev->cmd_buffer[1] >> 5) != 0) {
            if (cmd == SC_REQUEST_SENSE) {
                int size = dev->cmd_buffer[4] ? MIN(dev->cmd_buffer[4], sizeof(dev->sense_buffer)) : 4;
                sense(dev, false, SK_ILLEGAL_REQUEST, SK_ASC_LOGICAL_UNIT_NOT_SUPPORTED, 0);
                memcpy(dev->cmd_buffer, dev->sense_buffer, size);
                scsi_data_in(dev, SBUF_MAIN, size);
                scsi_status_complete(dev, SS_GOOD);
            } else {
                bad_lun(dev);
            }
            return;
        }
        // a new command clears the sense data of the previous one (REQUEST SENSE and INQUIRY keep them)
        if (cmd != SC_REQUEST_SENSE && cmd != SC_INQUIRY)
            sense(dev, false, SK_NO_SENSE, 0, 0);
    }

    switch (dev->cmd_buffer[0]) {
        case SC_TEST_UNIT_READY:
#ifdef DEBUG_CMD
            fprintf(stderr, "  [CD] dev%d command TEST UNIT READY\n", dev->id);
#endif
            if (dev->disc.disk != NULL) {
                scsi_status_complete(dev, SS_GOOD);
            } else {
                return_no_cd(dev);
            }
            break;

        case SC_READ_6:
            dev->disc.lba = ((dev->cmd_buffer[1] & 0x1f)<<16) | (dev->cmd_buffer[2]<<8) | dev->cmd_buffer[3];
            dev->disc.blocks = dev->cmd_buffer[4];
            if(!dev->disc.blocks)
                dev->disc.blocks = 256;
#ifdef DEBUG_CMD
            fprintf(stderr, "  [CD] dev%d command READ start=%08x blocks=%04x\n", dev->id, dev->disc.lba, dev->disc.blocks);
#endif
            if (!cd_check_read(dev))
                break;
            scsi_data_in(dev, 2, dev->disc.blocks * dev->disc.bytes_per_block);
            scsi_status_complete(dev, SS_GOOD);
            break;
/*
        case SC_WRITE_6:
            dev->disc.lba = ((dev->cmd_buffer[1] & 0x1f)<<16) | (dev->cmd_buffer[2]<<8) | dev->cmd_buffer[3];
            dev->disc.blocks = dev->cmd_buffer[4];
            if(!dev->disc.blocks)
                dev->disc.blocks = 256;
#ifdef DEBUG_CMD
            fprintf(stderr, "  [CD] dev%d command WRITE start=%08x blocks=%04x\n", dev->id, dev->disc.lba, dev->disc.blocks);
#endif
            scsi_data_out(dev, 2, dev->disc.blocks * dev->disc.bytes_per_sector);
            scsi_status_complete(dev, SS_GOOD);
            break;
*/
        case SC_INQUIRY: {
            int lun = get_lun(dev, dev->cmd_buffer[1] >> 5);
#ifdef DEBUG_CMD
            fprintf(stderr, "  [CD] dev%d command INQUIRY lun=%d EVPD=%d page=%d alloc=%02x link=%02x\n", dev->id,
                lun, dev->cmd_buffer[1] & 1, dev->cmd_buffer[2], dev->cmd_buffer[4], dev->cmd_buffer[5]);
#endif
            int page = dev->cmd_buffer[2];
            int size = dev->cmd_buffer[4];
            if ((dev->cmd_buffer[1] & 0x01) || page != 0) {         // no vital product data pages
                scsi_illegal(dev, SK_ASC_INVALID_FIELD_IN_CDB);
                break;
            }
            switch(page) {
                case 0:
                    memset(dev->cmd_buffer, 0, 36);
                    // vendor and product information must be padded with spaces
//                    memset(&dev->cmd_buffer[8], 0x20, 28);
                    // From Seagate SCSI Commands Reference Manual (http://www.seagate.com/staticfiles/support/disc/manuals/scsi/100293068a.pdf), page 73:
                    // If the SCSI target device is not capable of supporting a peripheral device connected to this logical unit, the
                    // device server shall set these fields to 7Fh (i.e., PERIPHERAL QUALIFIER field set to 011b and PERIPHERAL DEVICE
                    // TYPE set to 1Fh).
                    if (lun != 0)
                        dev->cmd_buffer[0] = 0x7f;
                    else
                        dev->cmd_buffer[0] = 0x05; // device is CD/DVD
                    dev->cmd_buffer[1] = 0x80; // media is removable
                    dev->cmd_buffer[2] = _cdrom_desc[CDMODEL].compliance; // 0x05; // device complies with SPC-3 standard
                    dev->cmd_buffer[3] = 0x02; // response data format = CCS
                    dev->cmd_buffer[4] = 0x20;   // additional length
                    dev->cmd_buffer[7] = _cdrom_desc[CDMODEL].inquiry_data;
                    strncpy((char *)&dev->cmd_buffer[8],  _cdrom_desc[CDMODEL].manufacturer, 8);
                    strncpy((char *)&dev->cmd_buffer[16], _cdrom_desc[CDMODEL].product, 16);
                    strncpy((char *)&dev->cmd_buffer[32], _cdrom_desc[CDMODEL].revision, 4);

                    // vendor and product information must be padded with spaces
                    for(int i = 8; i < 36; i++)
                        if(dev->cmd_buffer[i] == 0)
                            dev->cmd_buffer[i] = 0x20;

                    if(size > 36)
                        size = 36;
                    scsi_data_in(dev, SBUF_MAIN, size);
                    break;
                }
                scsi_status_complete(dev, SS_GOOD);
                break;
            }

        case SC_MODE_SENSE_6: {
            int lun = get_lun(dev, dev->cmd_buffer[1] >> 5);
#ifdef DEBUG_CMD
            fprintf(stderr, "  [CD] dev%d command MODE SENSE 6 lun=%d page=%02x alloc=%02x link=%02x\n", dev->id,
                lun, dev->cmd_buffer[2] & 0x3f, dev->cmd_buffer[4], dev->cmd_buffer[5]);
#endif
            if (lun) {
                bad_lun(dev);
                return;
            }

            int page = dev->cmd_buffer[2] & 0x3f;
            int pc = dev->cmd_buffer[2] >> 6;
            bool dbd = (dev->cmd_buffer[1] & 0x08) != 0;
            int size = dev->cmd_buffer[4];
            int pos = 1;
            if (pc == 3) {                              // saved values
                scsi_illegal(dev, SK_ASC_SAVING_NOT_SUPPORTED);
                return;
            }
            dev->cmd_buffer[pos++] = 0x00; // medium type
            dev->cmd_buffer[pos++] = 0x80; // WP, cache

            if (dbd) {
                dev->cmd_buffer[pos++] = 0x00; // no block descriptor
            } else {
                uint32_t temp = cd_capacity(dev);   // number of blocks
                dev->cmd_buffer[pos++] = 0x08; // Block descriptor length
                dev->cmd_buffer[pos++] = 0x00;  // density code
                dev->cmd_buffer[pos++] = (temp >> 16) & 0xff;
                dev->cmd_buffer[pos++] = (temp >>  8) & 0xff;
                dev->cmd_buffer[pos++] = (temp & 0xff);
                dev->cmd_buffer[pos++] = 0x00;
                dev->cmd_buffer[pos++] = 0x00;
                dev->cmd_buffer[pos++] = (dev->disc.bytes_per_block >> 8 ) & 0xFF;
                dev->cmd_buffer[pos++] = (dev->disc.bytes_per_block >> 0 ) & 0xFF;
            }

            int pmax = page == 0x3f ? 0x3e : page;
            int pmin = page == 0x3f ? 0x00 : page;

            bool fail = false;
            for(int p=pmax; p >= pmin; p--) {
                switch(p) {
                case 0x00: // Unit attention parameters page (weird)
                    dev->cmd_buffer[pos++] = 0x80; // PS, page id
                    dev->cmd_buffer[pos++] = 0x02; // Page length
                    dev->cmd_buffer[pos++] = 0x00; // Meh
                    dev->cmd_buffer[pos++] = 0x00; // Double meh
                    break;

                case 0x01: // read-write error recovery page
                    dev->cmd_buffer[pos++] = 0x01; // !PS, page id
                    dev->cmd_buffer[pos++] = 0x0a; // page length
                    dev->cmd_buffer[pos++] = 0; // various bits
                    dev->cmd_buffer[pos++] = 0; // read retry count
                    dev->cmd_buffer[pos++] = 0; // correction span
                    dev->cmd_buffer[pos++] = 0; // head offset count
                    dev->cmd_buffer[pos++] = 0; // data strobe offset count
                    dev->cmd_buffer[pos++] = 0; // reserved
                    dev->cmd_buffer[pos++] = 0; // write retry count
                    dev->cmd_buffer[pos++] = 0; // reserved
                    dev->cmd_buffer[pos++] = 0; // recovery time limit (msb)
                    dev->cmd_buffer[pos++] = 0; // recovery time limit (lsb)
                    break;

                case 0x02: // disconnect-reconnect page
                    dev->cmd_buffer[pos++] = 0x02; // !PS, page id
                    dev->cmd_buffer[pos++] = 0x0e; // page length
                    dev->cmd_buffer[pos++] = 0xe6; // buffer full ratio
                    dev->cmd_buffer[pos++] = 0x1a; // buffer empty ratio
                    dev->cmd_buffer[pos++] = 0; // bus inactivity limit (msb)
                    dev->cmd_buffer[pos++] = 0; // bus inactivity limit (lsb)
                    dev->cmd_buffer[pos++] = 0; // disconnect time limit (msb)
                    dev->cmd_buffer[pos++] = 0; // disconnect time limit (lsb)
                    dev->cmd_buffer[pos++] = 0; // connect time limit (msb)
                    dev->cmd_buffer[pos++] = 0; // connect time limit (lsb)
                    dev->cmd_buffer[pos++] = 0; // maximum burst size (msb)
                    dev->cmd_buffer[pos++] = 0; // maximum burst size (lsb)
                    dev->cmd_buffer[pos++] = 0; // reserved
                    dev->cmd_buffer[pos++] = 0; // reserved
                    dev->cmd_buffer[pos++] = 0; // reserved
                    dev->cmd_buffer[pos++] = 0; // reserved
                    break;

                case 0x0d: // CD-ROM device parameters page
                    dev->cmd_buffer[pos++] = 0x0d;
                    dev->cmd_buffer[pos++] = 0x06;
                    dev->cmd_buffer[pos++] = 0;    // reserved
                    dev->cmd_buffer[pos++] = 0;    // inactivity timer multiplier : vendor specific
                    dev->cmd_buffer[pos++] = 0;    // S units per M unit : 60
                    dev->cmd_buffer[pos++] = pc == 1 ? 0 : 60;
                    dev->cmd_buffer[pos++] = 0;    // F units per S unit : 75
                    dev->cmd_buffer[pos++] = pc == 1 ? 0 : 75;
                    break;

                case 0x0e: // CD audio control page (cd(4) audio ioctls)
                    dev->cmd_buffer[pos++] = 0x0e;
                    dev->cmd_buffer[pos++] = 0x0e;
                    dev->cmd_buffer[pos++] = pc == 1 ? 0 : 0x04;   // IMMED
                    dev->cmd_buffer[pos++] = 0;    // reserved
                    dev->cmd_buffer[pos++] = 0;
                    dev->cmd_buffer[pos++] = 0;    // obsolete (LBA format, blocks per second)
                    dev->cmd_buffer[pos++] = 0;
                    dev->cmd_buffer[pos++] = 0;
                    dev->cmd_buffer[pos++] = pc == 1 ? 0 : 0x01;   // port 0 : channel 0
                    dev->cmd_buffer[pos++] = pc == 1 ? 0 : 0xff;   // port 0 volume
                    dev->cmd_buffer[pos++] = pc == 1 ? 0 : 0x02;   // port 1 : channel 1
                    dev->cmd_buffer[pos++] = pc == 1 ? 0 : 0xff;   // port 1 volume
                    dev->cmd_buffer[pos++] = 0;    // ports 2 and 3 : not connected
                    dev->cmd_buffer[pos++] = 0;
                    dev->cmd_buffer[pos++] = 0;
                    dev->cmd_buffer[pos++] = 0;
                    break;

                default:
                    if (page != 0x3f) {
                        fprintf(stderr, "  [CD] dev%d mode sense page %02x unhandled\n", dev->id, page);
                        fail = true;
                    }
                    break;
                }
            }

            dev->cmd_buffer[0] = pos - 1;           // mode data length (without itself)
            if (pos > size)
                pos = size;
            if (!fail) {
                scsi_data_in(dev, 0, pos);
                scsi_status_complete(dev, SS_GOOD);
            } else {
                scsi_status_complete(dev, SS_CHECK_CONDITION);
                sense(dev, false, SK_ILLEGAL_REQUEST, SK_ASC_INVALID_FIELD_IN_CDB, 0);
            }
            break;
        }

        case SC_START_STOP_UNIT:
#ifdef DEBUG_CMD
            fprintf(stderr, "  [CD] dev%d command %s UNIT%s\n", dev->id, (dev->cmd_buffer[4] & 0x1) ? "START" : "STOP",
                (dev->cmd_buffer[4] & 0x2) ? (dev->cmd_buffer[4] & 0x1) ? " (LOAD)" : " (EJECT)" : "");
#endif
            scsi_status_complete(dev, SS_GOOD);
            break;

        case SC_RECIEVE_DIAG_RES: {
#ifdef DEBUG_CMD
            fprintf(stderr, "  [CD] dev%d command RECIEVE DIAGNOSTICS RESULTS\n", dev->id);
#endif
            int size = (dev->cmd_buffer[3] << 8) | dev->cmd_buffer[4];
            int pos = 0;
            dev->cmd_buffer[pos++] = 0;
            dev->cmd_buffer[pos++] = 6;
            dev->cmd_buffer[pos++] = 0; // ROM is OK
            dev->cmd_buffer[pos++] = 0; // RAM is OK
            dev->cmd_buffer[pos++] = 0; // Data buffer is OK
            dev->cmd_buffer[pos++] = 0; // Interface is OK
            dev->cmd_buffer[pos++] = 0;
            if(size > pos)
                size = pos;
            scsi_data_in(dev, 0, size);
            scsi_status_complete(dev, SS_GOOD);
            break;
        }

        case SC_SEND_DIAGNOSTICS: {
#ifdef DEBUG_CMD
            fprintf(stderr, "  [CD] dev%d command SEND DIAGNOSTICS\n", dev->id);
#endif
            int size = (dev->cmd_buffer[3] << 8) | dev->cmd_buffer[4];
            if(dev->cmd_buffer[1] & 4) {
                // Self-test
                scsi_status_complete(dev, SS_GOOD);
                break;
            }
            int pos = 0;
            dev->cmd_buffer[pos++] = 0;
            dev->cmd_buffer[pos++] = 6;
            dev->cmd_buffer[pos++] = 0; // ROM is OK
            dev->cmd_buffer[pos++] = 0; // RAM is OK
            dev->cmd_buffer[pos++] = 0; // Data buffer is OK
            dev->cmd_buffer[pos++] = 0; // Interface is OK
            dev->cmd_buffer[pos++] = 0;
            dev->cmd_buffer[pos++] = 0;
            if(size > pos)
                size = pos;
            scsi_data_in(dev, 0, size);
            scsi_status_complete(dev, SS_GOOD);
            break;
        }

        case SC_READ_CAPACITY: {
#ifdef DEBUG_CMD
            fprintf(stderr, "  [CD] dev%d command READ CAPACITY\n", dev->id);
#endif
            if (dev->disc.disk == NULL) {
                return_no_cd(dev);
                break;
            }
//            hard_disk_info *info = hard_disk_get_info(harddisk);
            uint32_t temp = cd_capacity(dev) - 1;   // address of the LAST logical block

            dev->cmd_buffer[0] = (temp>>24) & 0xff;
            dev->cmd_buffer[1] = (temp>>16) & 0xff;
            dev->cmd_buffer[2] = (temp>>8) & 0xff;
            dev->cmd_buffer[3] = (temp & 0xff);
            dev->cmd_buffer[4] = 0; // (dev->disc.bytes_per_sector >> 24)&0xff;
            dev->cmd_buffer[5] = 0; // (dev->disc.bytes_per_sector >> 16)&0xff;
            dev->cmd_buffer[6] = (dev->disc.bytes_per_block >> 8)&0xff;
            dev->cmd_buffer[7] = (dev->disc.bytes_per_block & 0xff);

            scsi_data_in(dev, SBUF_MAIN, 8);
            scsi_status_complete(dev, SS_GOOD);
            break;
        }

        case SC_READ_10:
            dev->disc.lba = (dev->cmd_buffer[2]<<24) | (dev->cmd_buffer[3]<<16) | (dev->cmd_buffer[4]<<8) | dev->cmd_buffer[5];
            dev->disc.blocks = (dev->cmd_buffer[7] << 8) | dev->cmd_buffer[8];
#ifdef DEBUG_CMD
            fprintf(stderr, "  [CD] dev%d command READ EXTENDED start=%08x blocks=%04x\n", dev->id, dev->disc.lba, dev->disc.blocks);
#endif
            if (!cd_check_read(dev))
                break;
            if (dev->disc.blocks)                   // 0 : no transfer
                scsi_data_in(dev, 2, dev->disc.blocks * dev->disc.bytes_per_block);
            scsi_status_complete(dev, SS_GOOD);
            break;
/*
        case SC_WRITE_10:
            dev->disc.lba = (dev->cmd_buffer[2]<<24) | (dev->cmd_buffer[3]<<16) | (dev->cmd_buffer[4]<<8) | dev->cmd_buffer[5];
            dev->disc.blocks = (dev->cmd_buffer[7] << 8) | dev->cmd_buffer[8];
#ifdef DEBUG_CMD
            fprintf(stderr, "  [CD] dev%d command WRITE EXTENDED start=%08x blocks=%04x\n", dev->id, dev->disc.lba, dev->disc.blocks);
#endif
            scsi_data_out(dev, 2, dev->disc.blocks * dev->disc.bytes_per_sector);
            scsi_status_complete(dev, SS_GOOD);
            break;
*/
/*        case SC_FORMAT_UNIT:
#ifdef DEBUG_CMD
            fprintf(stderr, "  [CD] dev%d command FORMAT UNIT:%s%s%s%s%s\n", dev->id,
                    (dev->cmd_buffer[1] & 0x80) ? " FMT-PINFO" : "",
                    (dev->cmd_buffer[1] & 0x40) ? " RTO_REQ" : "",
                    (dev->cmd_buffer[1] & 0x20) ? " LONG-LIST" : "",
                    (dev->cmd_buffer[1] & 0x10) ? " FMTDATA" : "",
                    (dev->cmd_buffer[1] & 0x08) ? " CMPLIST" : "");
#endif
//            {
//                hard_disk_info *info = hard_disk_get_info(harddisk);
//                auto block = std::make_unique<uint8_t[]>(info->sectorbytes);
//                for(int cyl = 0; cyl < info->cylinders; cyl++) {
//                    for(int head = 0; head < info->heads; head++) {
//                        for(int sector = 0; sector < info->sectors; sector++) {
//                            hard_disk_write(harddisk, cyl * head * sector, block.get());
//                        }
//                    }
//                }
//            }
            scsi_status_complete(dev, SS_GOOD);
            break; */

        case SC_MODE_SELECT_6:
#ifdef DEBUG_CMD
            fprintf(stderr, "  [CD] dev%d command MODE SELECT\n", dev->id);
#endif
            // accept mode select parameter data
            if(dev->cmd_buffer[4])
                scsi_data_out(dev, 2, dev->cmd_buffer[4]);

            scsi_status_complete(dev, SS_GOOD);
            break;

        case SC_VERIFY:
#ifdef DEBUG_CMD
            fprintf(stderr, "  [CD] dev%d command VERIFY BytChk %d\n", dev->id, !!(dev->cmd_buffer[1] & 0x02));
#endif
            if (!(dev->cmd_buffer[1] & 0x02))
                scsi_status_complete(dev, SS_GOOD);
            else
                scsi_unknown_command(dev);
            break;

        case SC_PREVENT_ALLOW_MEDIUM_REMOVAL:
            // TODO: support eject prevention
            fprintf(stderr, "  [CD] dev%d command %s MEDIUM REMOVAL\n", dev->id, (dev->cmd_buffer[4] & 0x1) ? "PREVENT" : "ALLOW");
            scsi_status_complete(dev, SS_GOOD);
            break;

        case SC_READ_TOC_PMA_ATIP:
            scsi_read_toc(dev);
            break;

        case SC_READ_DISC_INFORMATION:
#ifdef DEBUG_CMD
            fprintf(stderr, "  [CD] dev%d command READ DISC INFORMATION\n", dev->id);
#endif
            scsi_read_disc_info(dev);
            break;

        case SC_READ_TRACK_INFORMATION:
#ifdef DEBUG_CMD
            fprintf(stderr, "  [CD] dev%d command READ TRACK INFORMATION type %d addr %02x%02x%02x%02x\n", dev->id,
                    dev->cmd_buffer[1] & 3, dev->cmd_buffer[2], dev->cmd_buffer[3], dev->cmd_buffer[4], dev->cmd_buffer[5]);
#endif
            scsi_read_track_info(dev);
            break;

        case SC_READ_SUB_CHANNEL:
            scsi_read_sub_channel(dev);
            break;

        case SC_SEEK:
        case SC_SEEK_10:
#ifdef DEBUG_CMD
            fprintf(stderr, "  [CD] dev%d command SEEK\n", dev->id);
#endif
            if (dev->disc.disk == NULL)
                return_no_cd(dev);
            else
                scsi_status_complete(dev, SS_GOOD);
            break;

        case SC_PLAY_AUDIO_10:
        case SC_PLAY_AUDIO_MSF:
        case SC_PLAY_AUDIO_TRACK_INDEX:
        case SC_PLAY_AUDIO_12:
            // the only track is a data track
            if (dev->disc.disk == NULL)
                return_no_cd(dev);
            else
                scsi_illegal(dev, SK_ASC_ILLEGAL_MODE_FOR_TRACK);
            break;

        default:
            // fprintf(stderr, "  [CD] dev%d command %02x ***UNKNOWN***\n", dev->id, dev->cmd_buffer[0]);
            scsi_command_base(dev);
            break;
    }
}


//
// target
//
static void target_recv_byte(SCSI_DEV *dev) {
    bus_scsi_ctrl_wait(dev->refid, S_ACK, S_ACK);
    dev->state = (dev->state & STATE_MASK) | (RECV_BYTE_T_WAIT_ACK_1 << SUB_SHIFT);
    bus_scsi_ctrl_write(dev->refid, S_REQ, S_REQ);
    _doFSA(dev, false);
}

static void target_send_byte(SCSI_DEV *dev, BYTE val) {
    bus_scsi_ctrl_wait(dev->refid, S_ACK, S_ACK);
    dev->state = (dev->state & STATE_MASK) | (SEND_BYTE_T_WAIT_ACK_1 << SUB_SHIFT);
    bus_scsi_data_write(dev->refid, val);
    bus_scsi_ctrl_write(dev->refid, S_REQ, S_REQ);
    _doFSA(dev, false);
}

static void target_send_buffer_byte(SCSI_DEV *dev) {
    target_send_byte(dev, scsi_get_data(dev, dev->data_buffer_id, dev->data_buffer_pos++));
}

static void _doFSA(SCSI_DEV *dev, bool timeout) {
    WORD ctrl = dev->bus->ctrl;
    WORD data = dev->bus->data;
#ifdef DEBUG_FSA
    fprintf(stderr, "  [CD] dev%d _doFSA (data %02X, control %03X)\n", dev->id, data, ctrl);
#endif
    if(ctrl & S_RST) {
        bus_scsi_data_write(dev->refid, 0);
        bus_scsi_ctrl_write(dev->refid, 0, S_ALL);
        bus_scsi_ctrl_wait(dev->refid, S_SEL|S_BSY|S_RST, S_ALL);
        dev->state = IDLE; dev->substate = IDLE;
#ifdef DEBUG_FSA
        fprintf(stderr, "  [CD] dev%d scsi bus reset\n", dev->id);
#endif
        dev->state = dev->substate = IDLE;
        dev->buf_control_rpos = dev->buf_control_wpos = 0;
        dev->identify = 0;
        dev->data_buffer_size = 0;
        dev->data_buffer_pos = 0;
        return;
    }
#ifdef DEBUG_FSA
    fprintf(stderr, "  [CD] dev%d state=%s.%s %s\n", dev->id,
        FSA_state_name[dev->state & STATE_MASK], FSA_substate_name[(dev->state & SUB_MASK) >> SUB_SHIFT],
        timeout ? "timeout" : "change");
#endif
    switch(dev->state & SUB_MASK ? dev->state & SUB_MASK : dev->state & STATE_MASK) {
    case IDLE:
        if(((ctrl & (S_SEL|S_BSY)) == S_SEL) && (dev->id != -1) && ((data & (1 << dev->id)) != 0)) {
            for(dev->initiator_id = 0; dev->initiator_id != 16 && (dev->initiator_id == dev->id || (data & (1 << dev->initiator_id))); dev->initiator_id++) {};
            if(dev->initiator_id == 16)
                dev->initiator_id = -1;
            dev->state = TARGET_SELECT_WAIT_BUS_SETTLE;
            dev->timer = 1; // 400 ns
//            scsi_timer->adjust(scsi_bus_settle_delay());
        }
        break;

    case TARGET_SELECT_WAIT_BUS_SETTLE:
        if((ctrl & (S_SEL|S_BSY)) == S_SEL) {
            dev->state = TARGET_SELECT_WAIT_SEL_0;
            bus_scsi_ctrl_write(dev->refid, S_BSY, S_BSY);
        } else
            dev->state = IDLE;
        break;

    case TARGET_SELECT_WAIT_SEL_0:
        if(ctrl & S_SEL)
            break;
        buf_control_push(dev)->action = BC_MSG_OR_COMMAND;
        dev->state = TARGET_NEXT_CONTROL;
        _doFSA(dev, false);
        break;

    case RECV_BYTE_T_WAIT_ACK_1 << SUB_SHIFT:
        if(ctrl & S_ACK) {
            scsi_put_data(dev, dev->data_buffer_id, dev->data_buffer_pos++, bus_scsi_data_read());
            dev->state = (dev->state & STATE_MASK) | (RECV_BYTE_T_WAIT_ACK_0 << SUB_SHIFT);
            bus_scsi_ctrl_write(dev->refid, 0, S_REQ);
        }
        break;

    case RECV_BYTE_T_WAIT_ACK_0 << SUB_SHIFT:
        if(!(ctrl & S_ACK)) {
            dev->state &= STATE_MASK;
            bus_scsi_ctrl_wait(dev->refid, 0, S_ACK);
            _doFSA(dev, false);
        }
        break;

    case SEND_BYTE_T_WAIT_ACK_1 << SUB_SHIFT:
        if(ctrl & S_ACK) {
            dev->state = (dev->state & STATE_MASK) | (SEND_BYTE_T_WAIT_ACK_0 << SUB_SHIFT);
            bus_scsi_data_write(dev->refid, 0);
            bus_scsi_ctrl_write(dev->refid, 0, S_REQ);
        }
        break;

    case SEND_BYTE_T_WAIT_ACK_0 << SUB_SHIFT:
        if(!(ctrl & S_ACK)) {
            dev->state &= STATE_MASK;
            bus_scsi_ctrl_wait(dev->refid, 0, S_ACK);
            _doFSA(dev, false);
        }
        break;

    case TARGET_NEXT_CONTROL: {
        scsi_control *ctl = buf_control_pop(dev);
        switch (ctl->action) {
            case BC_MSG_OR_COMMAND:
                dev->data_buffer_id = SBUF_MAIN;
                dev->data_buffer_pos = 0;
                if(ctrl & S_ATN) {
                    dev->state = TARGET_WAIT_MSG_BYTE;
                    bus_scsi_ctrl_write(dev->refid, S_PHASE_MSG_OUT, S_PHASE_MASK);
                } else {
                    dev->state = TARGET_WAIT_CMD_BYTE;
                    bus_scsi_ctrl_write(dev->refid, S_PHASE_COMMAND, S_PHASE_MASK);
                }
                target_recv_byte(dev);
                break;

            case BC_STATUS:
                bus_scsi_ctrl_write(dev->refid, S_PHASE_STATUS, S_PHASE_MASK);
                target_send_byte(dev, ctl->param1);
                break;

            case BC_DATA_IN:
                bus_scsi_ctrl_write(dev->refid, S_PHASE_DATA_IN, S_PHASE_MASK);
                dev->data_buffer_id = ctl->param1;
                dev->data_buffer_size = ctl->param2;
                dev->data_buffer_pos = 0;
                if (dev->data_buffer_size > 0) {
                    dev->state = TARGET_WAIT_DATA_IN_BYTE;
                } else {
                    dev->state = TARGET_NEXT_CONTROL;
                }
                _doFSA(dev, false);
                break;

            case BC_DATA_OUT:
                bus_scsi_ctrl_write(dev->refid, S_PHASE_DATA_OUT, S_PHASE_MASK);
                dev->data_buffer_id = ctl->param1;
                dev->data_buffer_size = ctl->param2;
                dev->data_buffer_pos = 0;
                if (dev->data_buffer_size > 0) {
                    dev->state = TARGET_WAIT_DATA_OUT_BYTE;
                } else {
                    dev->state = TARGET_NEXT_CONTROL;
                }
                _doFSA(dev, false);
                break;

            case BC_MESSAGE_1:
                bus_scsi_ctrl_write(dev->refid, S_PHASE_MSG_IN, S_PHASE_MASK);
                target_send_byte(dev, ctl->param1);
                break;

            case BC_BUS_FREE:
                bus_scsi_data_write(dev->refid, 0);
                bus_scsi_ctrl_wait(dev->refid, S_BSY|S_SEL|S_RST, S_ALL);
                bus_scsi_ctrl_write(dev->refid, 0, S_ALL);
                dev->state = IDLE;
                break;
        };
        break;
    }

    case TARGET_WAIT_DATA_IN_BYTE:
        if(dev->data_buffer_pos == dev->data_buffer_size-1)
            dev->state = TARGET_NEXT_CONTROL;
        target_send_buffer_byte(dev);
        break;

    case TARGET_WAIT_DATA_OUT_BYTE:
        if(dev->data_buffer_pos == dev->data_buffer_size-1)
            dev->state = TARGET_NEXT_CONTROL;
        target_recv_byte(dev);
        break;

    case TARGET_WAIT_MSG_BYTE:
        if(ctrl & S_SEL)
            return;
        if(!(ctrl & S_ATN)) {
            dev->cmd_size = dev->data_buffer_pos;
            scsi_message(dev);
            dev->data_buffer_id = SBUF_MAIN;
            dev->data_buffer_pos = 0;
            dev->state = TARGET_WAIT_CMD_BYTE;
            bus_scsi_ctrl_write(dev->refid, S_PHASE_COMMAND, S_PHASE_MASK);
        }
        target_recv_byte(dev);
        break;

    case TARGET_WAIT_CMD_BYTE:
        if(ctrl & S_SEL)
            return;
        if(ctrl & S_ATN) {
            fprintf(stderr, "  [CD] dev%d Parity error? Say what?\n", dev->id);
            dev->state = IDLE;
            break;
        }

        if(scsi_command_done(dev->cmd_buffer[0], dev->data_buffer_pos)) {
            dev->cmd_size = dev->data_buffer_pos;
            bus_scsi_ctrl_wait(dev->refid, 0, S_ACK);
            scsi_command(dev);
            dev->state = TARGET_NEXT_CONTROL;
            _doFSA(dev, false);
        } else
            target_recv_byte(dev);
        break;

    default:
        fprintf(stderr, "  [CD] dev%d : _doFSA() unexpected state %d.%d\n", dev->id,
            dev->state & STATE_MASK, (dev->state & SUB_MASK) >> SUB_SHIFT);
        exit(0);
    }
}

static void scsi_ctrl_changed(SCSI_DEV *dev) {
    _doFSA(dev, false);
}

void scsi_cdrom_init_device(SCSI_BUS *scsibus, BYTE refid, BYTE id) {
    SCSI_DEV *dev = &scsibus->dev[refid];
    dev->bus = scsibus;
    dev->scsi_ctrl_changed = scsi_ctrl_changed;
    dev->scsi_dev_doFSA = _doFSA;
    dev->refid = refid;
    dev->id = id;
    dev->kind = 1;      // cdrom
    fprintf(stderr, "[CD] plug dev %d at ref %d\n", id, refid);
    device_reset(dev);
}

bool scsi_cdrom_eject(SCSI_DISC *disc) {
    if (disc->mmapUsed) {
        if (disc->disk != NULL && disc->hsize != 0)
            munmap(disc->disk, disc->hsize);
    } else if (disc->disk != NULL) {
        free(disc->disk);
    }
    disc->disk = NULL;
    disc->hsize = 0;
    disc->mmapUsed = false;
    disc->cur_lba = 0xFFFFFFFF;
    disc->cur_sector = 0xFFFFFFFF;
    return true;
}

// read a whole file into memory (read() may return less than asked: files of more than 2 GB)
static bool read_all(int fd, BYTE *buf, size_t size) {
    size_t done = 0;
    while (done < size) {
        size_t n = size - done;
        if (n > (1u << 30)) n = 1u << 30;
        ssize_t r = read(fd, buf + done, n);
        if (r < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (r == 0) return false;
        done += (size_t)r;
    }
    return true;
}

//
// load an image (2048-byte sectors): in RAM (copy) or mapped on the file, read only (mmap).
// A size that is not a multiple of 2048 is completed with zeros in RAM; in mmap mode the
// incomplete last sector is not seen. The image in use is kept if the new one can not be loaded.
//
bool scsi_cdrom_load(SCSI_DISC *disc, const char *filename, bool use_mmap) {
    char xname[1024];
    const char *path = expandPathOr(filename, xname);
    struct stat st;

    fprintf(stderr, "[CD] want to load %s (%s)\n", filename, use_mmap ? "mmap, read only" : "RAM copy");
    int fd = open(path, O_RDONLY);              // a CD image is never written, it may be read only
    if (fd < 0) {
        fprintf(stderr, "[CD] can't open %s: %s\n", filename, strerror(errno));
        return false;
    }
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size < 2048) {
        fprintf(stderr, "[CD] %s is not a CD image\n", filename);
        close(fd);
        return false;
    }
    uint64_t size = (uint64_t)st.st_size;
    uint64_t sectors = use_mmap ? size / 2048 : (size + 2047) / 2048;
    if ((uint64_t)(size_t)(sectors * 2048) != sectors * 2048 || sectors > 0xFFFFFFFFULL) {
        fprintf(stderr, "[CD] %s: image too large\n", filename);
        close(fd);
        return false;
    }
    if (size % 2048)
        fprintf(stderr, "[CD] %s: size %llu not a multiple of 2048\n", filename, (unsigned long long)size);
    BYTE *data;
    size_t hsize;
    if (use_mmap) {
        hsize = (size_t)size;
        data = mmap(NULL, hsize, PROT_READ, MAP_PRIVATE, fd, 0);
        if (data == MAP_FAILED) {
            fprintf(stderr, "[CD] can't mmap %s: %s\n", filename, strerror(errno));
            close(fd);
            return false;
        }
    } else {
        hsize = (size_t)(sectors * 2048);
        data = calloc(1, hsize);                // last sector completed with zeros
        if (data == NULL || !read_all(fd, data, (size_t)size)) {
            fprintf(stderr, "[CD] can't read %s into memory\n", filename);
            free(data);
            close(fd);
            return false;
        }
    }
    close(fd);

    scsi_cdrom_eject(disc);
    disc->type = 100;
    disc->bytes_per_sector = 2048;
    disc->bytes_per_block = 2048;
    disc->totalsectors = (DWORD)sectors;
    disc->mmapUsed = use_mmap;
    disc->disk = data;
    disc->hsize = hsize;
    snprintf(disc->name, sizeof(disc->name), "%s", filename);
    return true;
}

bool scsi_cdrom_save(SCSI_DISC *disc, const BYTE *data, DWORD size, const char *filename) {
    return false;
}


void scsi_cdrom_reset(SCSI_DISC *disc) {
}

void scsi_cdrom_stop(void *controler) {
}
