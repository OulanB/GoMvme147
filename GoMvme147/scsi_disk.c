//
//  scsi_disk.c
//  Mvme147
//
//  Created by Olivier De Smet on 12/03/2021. & Claude
//  based on the MAME model
//

//
//   SCSI2 hard disk simulation : scsi device
//

#include <stdio.h>
#include <unistd.h>
#include <string.h>
#include <ctype.h>

#include <sys/file.h>
#include <sys/stat.h>
#include <sys/mman.h>

#include "system.h"

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>


// #define DEBUG_DEV
// #define DEBUG_CMD
// #define DEBUG_DATA_CM
// #define DEBUG_DATA
// #define DEBUG_FSA


//
// an scsi device ...
//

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
    SK_ASC_LBA_OUT_OF_RANGE           = 0x21,
    SK_ASC_INVALID_FIELD_IN_CDB       = 0x24,
    SK_ASC_LOGICAL_UNIT_NOT_SUPPORTED = 0x25,
    SK_ASC_MEDIUM_NOT_PRESENT         = 0x3a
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
// controll
//

static void _doFSA(SCSI_DEV *dev, bool timeout);

static scsi_control *buf_control_push(SCSI_DEV *dev) {
    if(dev->buf_control_wpos == sizeof(dev->buf_control)/sizeof(scsi_control))
        fprintf(stderr, "  [SD] dev%d buf_control overflow\n", dev->id);

    scsi_control *c = dev->buf_control + dev->buf_control_wpos;
    dev->buf_control_wpos++;
    return c;
}

static scsi_control *buf_control_pop(SCSI_DEV *dev) {
    if(dev->buf_control_rpos == dev->buf_control_wpos)
        fprintf(stderr, "  [SD] dev%d buf_control underflow\n", dev->id);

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
    char dt[256];
    char *ptr = dt;
    for (int i = 0; i < size; i++) {
        if (i < 255) {
            *ptr++ = isprint(dev->cmd_buffer[i]) ? dev->cmd_buffer[i] : '.';
        }
    }
    *ptr = 0x00;
#ifdef DEBUG_DATA
    fprintf(stderr, "  [SD] dev%d sending data (%d):%s\n", dev->id, size, dt);
#endif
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
    fprintf(stderr, "  [SD] dev%d command unhandled  %s (%d):", dev->id, command_names[dev->cmd_buffer[0]], dev->cmd_size);
/*    std::string txt = util::string_format("Unhandled command %s (%d):", command_names[dev->cmd_buffer[0]], scsi_cmdsize);
    for(int i=0; i != scsi_cmdsize; i++)
        txt += util::string_format(" %02x", dev->cmd_buffer[i]);
    LOGMASKED(LOG_UNSUPPORTED, "%s\n", txt); */
    scsi_status_complete(dev, SS_CHECK_CONDITION);
    sense(dev, false, SK_ILLEGAL_REQUEST, 0, 0);
}

#define MIN(a,b) (((a)<(b))?(a):(b))

//
// SCSI command minimal
//
static void scsi_command_base(SCSI_DEV *dev) {
    switch(dev->cmd_buffer[0]) {
        case SC_REZERO:
            fprintf(stderr, "  [SD] dev%d command REZERO\n", dev->id);
            scsi_status_complete(dev, SS_GOOD);
            break;
        case SC_REQUEST_SENSE:
            fprintf(stderr, "  [SD] dev%d command REQUEST SENSE alloc=%d\n", dev->id, dev->cmd_buffer[4]);
            scsi_data_in(dev, SBUF_SENSE, dev->cmd_buffer[4] ? MIN(dev->cmd_buffer[4], sizeof(dev->sense_buffer)) : 4);
            scsi_status_complete(dev, SS_GOOD);
            break;
        default:
            scsi_unknown_command(dev);
            break;
    }
}

//
// image disk
//

// offsets in size_t: images larger than 4 GB on a 64-bit host
static bool hard_disk_read(SCSI_DISC *disc, DWORD lba, BYTE *block) {
    if (disc->disk == NULL || lba >= disc->totalsectors)
        return false;
    memcpy(block, disc->disk + (size_t)lba * disc->bytes_per_sector, disc->bytes_per_sector);
    return true;
}
static bool hard_disk_write(SCSI_DISC *disc, DWORD lba, BYTE *block) {
    if (disc->disk == NULL || lba >= disc->totalsectors)
        return false;
    memcpy(disc->disk + (size_t)lba * disc->bytes_per_sector, block, disc->bytes_per_sector);
    return true;
}

// a READ or a WRITE must stay on the disk: CHECK CONDITION, LOGICAL BLOCK ADDRESS OUT OF RANGE otherwise
static bool hard_disk_range(SCSI_DEV *dev);

//
// SCSI command for a disk
//

static char __buff[512];

// Message out phase finished (cmd_buffer[0..cmd_size-1]). Returns true when a reply in
// MESSAGE IN has been queued (the caller then runs the control queue).
// s69: an extended message after IDENTIFY gets an answer, as a real target gives one.
// SYNCHRONOUS DATA TRANSFER REQUEST (01 03 01 period offset) is answered with the same
// period and offset 0 (asynchronous transfers, always acceptable); any other extended
// message gets MESSAGE REJECT. The 147Bug SCSI firmware sends IDENTIFY + SDTR on the first
// attach of a synchronous CCS disk (System V/68 dinit) and fails with "script mismatch"
// ($15) when the target goes straight to the command phase.
static bool scsi_message(SCSI_DEV *dev) {
    int i = 0;
    if(dev->cmd_size > 0 && (dev->cmd_buffer[0] & 0x80)) {
        dev->identify = dev->cmd_buffer[0];
#ifdef DEBUG_DATA_CM
            fprintf(stderr, "  [SD] dev%d scsi_message IDENTIFY %02X\n", dev->id, dev->identify);
#endif
        i = 1;
    }
    if (i >= dev->cmd_size)
        return false;
    if (dev->cmd_buffer[i] == SM_EXTENDED_MSG && i + 1 < dev->cmd_size) {
        scsi_control *c;
        if (dev->cmd_buffer[i + 1] == 3 && i + 4 < dev->cmd_size && dev->cmd_buffer[i + 2] == 0x01) {
            BYTE period = dev->cmd_buffer[i + 3];
#ifdef DEBUG_CMD
            fprintf(stderr, "  [SD] dev%d SDTR period=%02x offset=%02x -> asynchronous\n",
                    dev->id, period, dev->cmd_buffer[i + 4]);
#endif
            const BYTE reply[5] = { SM_EXTENDED_MSG, 3, 0x01, period, 0x00 };
            for (int k = 0; k < 5; k++) {
                c = buf_control_push(dev);
                c->action = BC_MESSAGE_1;
                c->param1 = reply[k];
            }
        } else {
#ifdef DEBUG_CMD
            fprintf(stderr, "  [SD] dev%d extended message %02x rejected\n", dev->id, dev->cmd_buffer[i + 2]);
#endif
            c = buf_control_push(dev);
            c->action = BC_MESSAGE_1;
            c->param1 = SM_MSG_REJECT;
        }
        c = buf_control_push(dev);
        c->action = BC_MSG_OR_COMMAND;          // then COMMAND phase (or MESSAGE OUT if ATN)
        return true;
    }
    int c = sprintf(__buff, "  [SD] dev%d Unknown message ", dev->id);
    for (int i=0; i != dev->cmd_size; i++)
        c += sprintf(__buff+c, "%02x", dev->cmd_buffer[i]);
    __buff[c] = 0x00;
    fprintf(stderr, "%s\n", __buff);
    return false;
}

static BYTE get_lun(SCSI_DEV *dev, BYTE def) {
    if ((dev->identify & 0xA0) == 0x80) {       //
        // lower 3 bits contain LUNTRN
        return dev->identify & 0x07;
    }
    return def;
}

static void bad_lun(SCSI_DEV *dev) {
    scsi_status_complete(dev, SS_CHECK_CONDITION);
    sense(dev, false, SK_ILLEGAL_REQUEST, SK_ASC_LOGICAL_UNIT_NOT_SUPPORTED, 0);
}

//
// Command addressed to a logical unit that does not exist (only LUN 0 is implemented).
//   INQUIRY       : GOOD, peripheral qualifier 011b / device type 1Fh (byte 0 = 0x7F),
//                   "the target is not capable of supporting a device on this LUN"
//                   -> the initiator (NetBSD scsiconf, 147Bug) stops there for this LUN
//   REQUEST SENSE : GOOD, sense ILLEGAL REQUEST / ASC 25h LOGICAL UNIT NOT SUPPORTED
//   anything else : CHECK CONDITION, same sense data
//
static void scsi_command_bad_lun(SCSI_DEV *dev, int lun) {
#ifdef DEBUG_CMD
    fprintf(stderr, "  [SD] dev%d command %s on missing lun %d\n", dev->id, command_names[dev->cmd_buffer[0]], lun);
#endif
    switch (dev->cmd_buffer[0]) {
        case SC_INQUIRY: {
            int size = dev->cmd_buffer[4];          // allocation length, read before the buffer is reused
            memset(dev->cmd_buffer, 0, 36);
            dev->cmd_buffer[0] = 0x7F;              // qualifier 011b, type 1Fh : no logical unit
            dev->cmd_buffer[2] = 0x01;              // same version as LUN 0 (SCSI-1)
            dev->cmd_buffer[3] = 0x00;              // response data format
            dev->cmd_buffer[4] = 31;                // additional length : 36 bytes in all
            memset(&dev->cmd_buffer[8], 0x20, 28);  // vendor / product / revision : blanks
            if (size > 36)
                size = 36;
            scsi_data_in(dev, SBUF_MAIN, size);
            scsi_status_complete(dev, SS_GOOD);
            break;
        }
        case SC_REQUEST_SENSE: {
            int size = dev->cmd_buffer[4] ? MIN(dev->cmd_buffer[4], sizeof(dev->sense_buffer)) : 4;
            sense(dev, false, SK_ILLEGAL_REQUEST, SK_ASC_LOGICAL_UNIT_NOT_SUPPORTED, 0);
            scsi_data_in(dev, SBUF_SENSE, size);
            scsi_status_complete(dev, SS_GOOD);
            break;
        }
        default:
            bad_lun(dev);
            break;
    }
}

// specific disk
static BYTE scsi_get_data(SCSI_DEV *dev, BYTE id, DWORD pos) {
    BYTE data = 0;
    switch(id) {
        case SBUF_MAIN:
#ifdef DEBUG_DATA_CM
            fprintf(stderr, "  [SD] dev%d scsi_get_data MAIN, id:%d pos:%d data:%02x %c\n", dev->id, id, pos, dev->cmd_buffer[pos], dev->cmd_buffer[pos] >= 0x20 && dev->cmd_buffer[pos] < 0x7f ? (char)dev->cmd_buffer[pos] : ' ');
#endif
            data = dev->cmd_buffer[pos];
            break;
        case SBUF_SENSE:
#ifdef DEBUG_DATA_CM
            fprintf(stderr, "  [SD] dev%d scsi_get_data SENSE, id:%d pos:%d data:%02x %c\n", dev->id, id, pos, dev->sense_buffer[pos], dev->sense_buffer[pos] >= 0x20 && dev->sense_buffer[pos] < 0x7f ? (char)dev->sense_buffer[pos] : ' ');
#endif
            data = dev->sense_buffer[pos];
            break;
        case 2:
            {
                DWORD clba = dev->disc.lba + pos / dev->disc.bytes_per_sector;
                if (clba != dev->disc.cur_lba) {
                    dev->disc.cur_lba = clba;
//                    memcpy(dev->disc.data, dev->disc.disk+dev->disc.cur_lba, dev->disc.bytes_per_sector);
                    if(!hard_disk_read(&dev->disc, dev->disc.cur_lba, dev->disc.block)) {
                        fprintf(stderr, "HD READ ERROR !\n");
                        memset(dev->disc.block, 0, sizeof(dev->disc.block));
                    }
                }
                data = dev->disc.block[pos % dev->disc.bytes_per_sector];
            }
            break;
        default:
            fprintf(stderr, "  [SD] dev%d scsi_get_data - unknown id\n", dev->id);
            break;
    }
#ifdef DEBUG_DATA
    fprintf(stderr, "  [SD] dev%d scsi_get_data, id:%d pos:%d data:%02x %c\n", dev->id, id, pos, data, data >= 0x20 && data < 0x7f ? (char)data : ' ');
#endif
    return data;
}

//
// specific disk
//
static void scsi_put_data(SCSI_DEV *dev, BYTE id, DWORD pos, BYTE data) {
#ifdef DEBUG_DATA
    fprintf(stderr, "  [SD] dev%d scsi_put_data, id:%d pos:%d data:%02x %c\n", dev->id, id, pos, data, data >= 0x20 && data < 0x7f ? (char)data : ' ');
#endif
    switch(id) {
        case SBUF_MAIN:
#ifdef DEBUG_DATA
            fprintf(stderr, "  [SD] dev%d scsi_put_data MAIN, id:%d pos:%d data:%02x %c\n", dev->id, id, pos, data, data >= 0x20 && data < 0x7f ? (char)data : ' ');
#endif
            dev->cmd_buffer[pos] = data;
            break;
        case SBUF_SENSE:
#ifdef DEBUG_DATA_CM
            fprintf(stderr, "  [SD] dev%d scsi_put_data SENSE, id:%d pos:%d data:%02x %c\n", dev->id, id, pos, data, data >= 0x20 && data < 0x7f ? (char)data : ' ');
#endif
            dev->sense_buffer[pos] = data;
            break;
        case 2:
            {
                int offset = pos % dev->disc.bytes_per_sector;
                dev->disc.block[offset] = data;
                dev->disc.cur_lba = dev->disc.lba + pos / dev->disc.bytes_per_sector;
                if(offset == dev->disc.bytes_per_sector-1) {
//                    memcpy(dev->disc.disk+dev->disc.cur_lba, dev->disc.data, dev->disc.bytes_per_sector);
                    if(!hard_disk_write(&dev->disc, dev->disc.cur_lba, dev->disc.block))
                        fprintf(stderr, "HD WRITE ERROR !\n");
                }
            }
            break;
        default:
            fprintf(stderr, "  [SD] dev%d scsi_put_data - unknown id\n", dev->id);
    }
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

static bool hard_disk_range(SCSI_DEV *dev) {
    if ((uint64_t)dev->disc.lba + dev->disc.blocks > dev->disc.totalsectors) {
        scsi_status_complete(dev, SS_CHECK_CONDITION);
        sense(dev, false, SK_ILLEGAL_REQUEST, SK_ASC_LBA_OUT_OF_RANGE, 0);
        return false;
    }
    return true;
}

// specific disk
static void scsi_command(SCSI_DEV *dev) {
    if(dev->cmd_buffer[0] != SC_READ_6) {
#ifdef DEBUG_CMD
        fprintf(stderr, "  [SD] dev%d command %02x %02x %02x %02x %02x %02x\n", dev->id,
            dev->cmd_buffer[0], dev->cmd_buffer[1], dev->cmd_buffer[2],
            dev->cmd_buffer[3], dev->cmd_buffer[4], dev->cmd_buffer[5]);
#endif
    }

    // LUN : from the IDENTIFY message if one was received, else CDB byte 1 bits 7-5 (SCSI-1/CCS)
    {
        int lun = get_lun(dev, dev->cmd_buffer[1] >> 5);
        if (lun != 0) {
            scsi_command_bad_lun(dev, lun);
            return;
        }
    }

    switch (dev->cmd_buffer[0]) {
        case SC_TEST_UNIT_READY:
#ifdef DEBUG_CMD
            fprintf(stderr, "  [SD] dev%d command TEST UNIT READY\n", dev->id);
#endif
            scsi_status_complete(dev, SS_GOOD);
            break;

        case SC_READ_6:
            dev->disc.lba = ((dev->cmd_buffer[1] & 0x1f)<<16) | (dev->cmd_buffer[2]<<8) | dev->cmd_buffer[3];
            dev->disc.blocks = dev->cmd_buffer[4];
            if(!dev->disc.blocks)
                dev->disc.blocks = 256;
#ifdef DEBUG_CMD
            fprintf(stderr, "  [SD] dev%d command READ start=%08x blocks=%04x\n", dev->id, dev->disc.lba, dev->disc.blocks);
#endif
            if (!hard_disk_range(dev))
                break;
            if(hard_disk_read(&dev->disc, dev->disc.lba, dev->disc.block)) {
                scsi_data_in(dev, 2, dev->disc.blocks * dev->disc.bytes_per_sector);
                scsi_status_complete(dev, SS_GOOD);
            } else {
                scsi_status_complete(dev, SS_CHECK_CONDITION);
                sense(dev, false, SK_ILLEGAL_REQUEST, SK_ASC_INVALID_FIELD_IN_CDB, 0);
            }
            break;

        case SC_WRITE_6:
            dev->disc.lba = ((dev->cmd_buffer[1] & 0x1f)<<16) | (dev->cmd_buffer[2]<<8) | dev->cmd_buffer[3];
            dev->disc.blocks = dev->cmd_buffer[4];
            if(!dev->disc.blocks)
                dev->disc.blocks = 256;
#ifdef DEBUG_CMD
            fprintf(stderr, "  [SD] dev%d command WRITE start=%08x blocks=%04x\n", dev->id, dev->disc.lba, dev->disc.blocks);
#endif
            if (!hard_disk_range(dev))
                break;
            scsi_data_out(dev, 2, dev->disc.blocks * dev->disc.bytes_per_sector);
            scsi_status_complete(dev, SS_GOOD);
            break;

        case SC_INQUIRY: {
            int lun = get_lun(dev, dev->cmd_buffer[1] >> 5);
#ifdef DEBUG_CMD
            fprintf(stderr, "  [SD] dev%d command INQUIRY lun=%d EVPD=%d page=%d alloc=%02x link=%02x\n", dev->id,
                lun, dev->cmd_buffer[1] & 1, dev->cmd_buffer[2], dev->cmd_buffer[4], dev->cmd_buffer[5]);
#endif
            int page = dev->cmd_buffer[2];
            int size = dev->cmd_buffer[4];      // is alloc
            switch(page) {
                case 0:
                    memset(dev->cmd_buffer, 0, 148);
                    // vendor and product information must be padded with spaces
                    memset(&dev->cmd_buffer[8], 0x20, 28);
                    // From Seagate SCSI Commands Reference Manual (http://www.seagate.com/staticfiles/support/disc/manuals/scsi/100293068a.pdf), page 73:
                    // If the SCSI target device is not capable of supporting a peripheral device connected to this logical unit, the
                    // device server shall set these fields to 7Fh (i.e., PERIPHERAL QUALIFIER field set to 011b and PERIPHERAL DEVICE
                    // TYPE set to 1Fh).
                    dev->cmd_buffer[0] = 0x00;   // device is direct-access (e.g. hard disk)
                    dev->cmd_buffer[1] = 0x00;   // media is not removable
                    dev->cmd_buffer[2] = 0x01;   // device complies with SCSI-1 standard
                    dev->cmd_buffer[3] = 0x00;   // response data format scsi 1 standard
                    dev->cmd_buffer[4] = 32;     // additional length
//                    if(m_inquiry_data.empty()) {
#ifdef DEBUG_CMD
                        fprintf(stderr, "IDNT tag not found in chd metadata, using default inquiry data\n");
#endif
                    // some specific settings, depending of the emulated machine
                    if (dev->disc.ncylinders == 1549) { // for a specific CDC WREN IV 94171 disk (for SysV/m68k R3v7)
                        dev->cmd_buffer[3] = 0x01;      // response data format Common Command Set
                        dev->cmd_buffer[4] = 31;        // additional length
                        dev->cmd_buffer[5] = 18;        // CDC reserved
                        strcpy((char *)&dev->cmd_buffer[8], "CDC     ");
                        strcpy((char *)&dev->cmd_buffer[16], "94171-9         ");
                        strcpy((char *)&dev->cmd_buffer[32], "1.00");
                    } else {                            // for a generic disk, anyway, Apple HD SC setup utility needs to see this
                                                        //  (for an emulated disc for a mac emulator, see Basilisk II)
                        strcpy((char *)&dev->cmd_buffer[8], "SEAGATE ");
                        strcpy((char *)&dev->cmd_buffer[16], "ST225N          ");
                        strcpy((char *)&dev->cmd_buffer[32], "1.00");
                    }
#ifdef NOUSE
                        dev->cmd_buffer[36] = 0x00; // # of extents high
                        dev->cmd_buffer[37] = 0x08; // # of extents low
                        dev->cmd_buffer[38] = 0x00; // group 0 commands 0-1f
                        dev->cmd_buffer[39] = 0x99; // commands 0,3,4,7
                        dev->cmd_buffer[40] = 0xa0; // commands 8, a
                        dev->cmd_buffer[41] = 0x27; // commands 12,15,16,17
                        dev->cmd_buffer[42] = 0x34; // commands 1a,1b,1d
                        dev->cmd_buffer[43] = 0x01; // group 1 commands 20-3f
                        dev->cmd_buffer[44] = 0x04;
                        dev->cmd_buffer[45] = 0xa0;
                        dev->cmd_buffer[46] = 0x01;
                        dev->cmd_buffer[47] = 0x18;
                        dev->cmd_buffer[48] = 0x07; // group 7 commands e0-ff
                        dev->cmd_buffer[49] = 0x00;
                        dev->cmd_buffer[50] = 0xa0; // commands 8, a
                        dev->cmd_buffer[51] = 0x00;
                        dev->cmd_buffer[52] = 0x00;
                        dev->cmd_buffer[53] = 0xff; // end of list
#endif
//                    } else {
//                        std::copy_n(m_inquiry_data.begin(), std::min(m_inquiry_data.size(), size_t(48)), &dev->cmd_buffer[8]);
//                    }

                    if(size > 52)
                        size = 52;
                    scsi_data_in(dev, 0, size);
                    break;
                }
                scsi_status_complete(dev, SS_GOOD);
                break;
            }

        case SC_MODE_SENSE_6:
        case SC_MODE_SENSE_10: {
            // s77: MODE SENSE(10) shares the pages of MODE SENSE(6); only the header differs
            // (2-byte mode data length, 2 reserved bytes, 2-byte block descriptor length) and
            // the allocation length (CDB bytes 7-8). Linux sd tries the 10-byte form first.
            bool ms10 = (dev->cmd_buffer[0] == SC_MODE_SENSE_10);
            int lun = get_lun(dev, dev->cmd_buffer[1] >> 5);
#ifdef DEBUG_CMD
            fprintf(stderr, "  [SD] dev%d command MODE SENSE %d lun=%d page=%02x alloc=%d\n", dev->id,
                ms10 ? 10 : 6, lun, dev->cmd_buffer[2] & 0x3f,
                ms10 ? ((dev->cmd_buffer[7] << 8) | dev->cmd_buffer[8]) : dev->cmd_buffer[4]);
#endif
            if (lun) {
                bad_lun(dev);
                return;
            }

            int page = dev->cmd_buffer[2] & 0x3f;
            int pc = dev->cmd_buffer[2] >> 6;           // page control (the CDB is overwritten below)
            int size = ms10 ? ((dev->cmd_buffer[7] << 8) | dev->cmd_buffer[8]) : dev->cmd_buffer[4];
            int pos = ms10 ? 2 : 1;                     // after the mode data length
            dev->cmd_buffer[pos++] = 0x00; // medium type
            dev->cmd_buffer[pos++] = 0x00; // WP, cache
            if (ms10) {
                dev->cmd_buffer[pos++] = 0x00; // reserved (LONGLBA = 0)
                dev->cmd_buffer[pos++] = 0x00; // reserved
                dev->cmd_buffer[pos++] = 0x00; // block descriptor length (msb)
            }

//            hard_disk_info *info = hard_disk_get_info(harddisk);
//            uint32_t dsize = info->cylinders * info->heads * info->sectors - 1;
            uint32_t dsize = dev->disc.totalsectors ? dev->disc.totalsectors - 1 : 0;     // = geometry product - 1
            if (dsize > 0xFFFFFF) dsize = 0xFFFFFF;                     // 24-bit field of the block descriptor
            dev->cmd_buffer[pos++] = 0x08; // Block descriptor length
            dev->cmd_buffer[pos++] = 0x00;
            dev->cmd_buffer[pos++] = (dsize>>16) & 0xff;
            dev->cmd_buffer[pos++] = (dsize>>8) & 0xff;
            dev->cmd_buffer[pos++] = (dsize & 0xff);
            dev->cmd_buffer[pos++] = 0x00;
            dev->cmd_buffer[pos++] = (dev->disc.bytes_per_sector >> 16) & 0xFF; // (info->sectorbytes>>16)&0xff;
            dev->cmd_buffer[pos++] = (dev->disc.bytes_per_sector >> 8 ) & 0xFF; // (info->sectorbytes>>8)&0xff;
            dev->cmd_buffer[pos++] = (dev->disc.bytes_per_sector >> 0 ) & 0xFF; // (info->sectorbytes & 0xff);

            int pmax = page == 0x3f ? 0x3e : page;
            int pmin = page == 0x3f ? 0x00 : page;

            bool fail = false;
            for(int p=pmax; p >= pmin; p--) {
                int pstart = pos;                       // page header of this page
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
                    dev->cmd_buffer[pos++] = 0; // buffer full ratio
                    dev->cmd_buffer[pos++] = 0; // buffer empty ratio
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

                case 0x03:  { // Format parameters page
                    dev->cmd_buffer[pos++] = 0x83; // PS, page id
                    dev->cmd_buffer[pos++] = 0x16; // Page length
                    dev->cmd_buffer[pos++] = 0x00; // Tracks/zone: 1 = one track per defect zone
                    dev->cmd_buffer[pos++] = 0x01; // (s69; was cylinders x heads, not a zone size)
                    dev->cmd_buffer[pos++] = 0x00; // Alt sect/zone
                    dev->cmd_buffer[pos++] = 0x00; // Alt sect/zone
                    dev->cmd_buffer[pos++] = 0x00; // Alt track/zone
                    dev->cmd_buffer[pos++] = 0x00; // Alt track/zone
                    dev->cmd_buffer[pos++] = 0x00; // Alt track/volume
                    dev->cmd_buffer[pos++] = 0x00; // Alt track/volume
                    dev->cmd_buffer[pos++] = dev->disc.nsectors >> 8;   // info->sectors >> 8; // Sectors/track
                    dev->cmd_buffer[pos++] = dev->disc.nsectors & 0xFF; // info->sectors;      // Sectors/track
                    dev->cmd_buffer[pos++] = dev->disc.bytes_per_sector >> 8;   // info->sectorbytes >> 8; // Bytes/sector
                    dev->cmd_buffer[pos++] = dev->disc.bytes_per_sector & 0xFF; // info->sectorbytes;      // Bytes/sector
                    dev->cmd_buffer[pos++] = 0x00; // Interleave
                    dev->cmd_buffer[pos++] = 0x01; // Interleave 1:1 (s69, was 0)
                    dev->cmd_buffer[pos++] = 0x00; // Track skew
                    dev->cmd_buffer[pos++] = 0x00; // Track skew
                    dev->cmd_buffer[pos++] = 0x00; // Cylinder skew
                    dev->cmd_buffer[pos++] = 0x00; // Cylinder skew
                    dev->cmd_buffer[pos++] = 0x00; // Sectoring type
                    dev->cmd_buffer[pos++] = 0x00; // Reserved
                    dev->cmd_buffer[pos++] = 0x00; // Reserved
                    dev->cmd_buffer[pos++] = 0x00; // Reserved
                    break;
                }

                case 0x04: { // Rigid drive geometry page
                    dev->cmd_buffer[pos++] = 0x84; // PS, page id
                    dev->cmd_buffer[pos++] = 0x16; // Page length
                    dev->cmd_buffer[pos++] = (dev->disc.ncylinders >> 16) & 0xFF; // info->cylinders >> 16; // Cylinders
                    dev->cmd_buffer[pos++] = (dev->disc.ncylinders >> 8) & 0xFF;  // info->cylinders >> 8;  // Cylinders
                    dev->cmd_buffer[pos++] = dev->disc.ncylinders & 0xFF; // info->cylinders;       // Cylinders
                    dev->cmd_buffer[pos++] = dev->disc.nheads; //  info->heads;           // Heads
                    dev->cmd_buffer[pos++] = 0x00;                  // Starting cylinder - write precomp
                    dev->cmd_buffer[pos++] = 0x00;                  // Starting cylinder - write precomp
                    dev->cmd_buffer[pos++] = 0x00;                  // Starting cylinder - write precomp
                    dev->cmd_buffer[pos++] = 0x00;                  // Starting cylinder - reduced write current
                    dev->cmd_buffer[pos++] = 0x00;                  // Starting cylinder - reduced write current
                    dev->cmd_buffer[pos++] = 0x00;                  // Starting cylinder - reduced write current
                    dev->cmd_buffer[pos++] = 0x00;                  // Drive step rate
                    dev->cmd_buffer[pos++] = 0x00;                  // Drive step rate
                    dev->cmd_buffer[pos++] = 0x00;                  // Landing zone cylinder
                    dev->cmd_buffer[pos++] = 0x00;                  // Landing zone cylinder
                    dev->cmd_buffer[pos++] = 0x00;                  // Landing zone cylinder
                    dev->cmd_buffer[pos++] = 0x00;                  // RPL
                    dev->cmd_buffer[pos++] = 0x00;                  // Rotational offset
                    dev->cmd_buffer[pos++] = 0x00;                  // Reserved
                    dev->cmd_buffer[pos++] = (BYTE)((10000 >> 8) & 0xFF);     // Medium rotation rate
                    dev->cmd_buffer[pos++] = (BYTE)(10000 & 0xFF);            // Medium rotation rate
                    dev->cmd_buffer[pos++] = 0x00;                  // Reserved
                    dev->cmd_buffer[pos++] = 0x00;                  // Reserved
                    break;
                }

                case 0x08: // caching page
                    dev->cmd_buffer[pos++] = 0x08; // !PS, page id
                    dev->cmd_buffer[pos++] = 0x0a; // page length
                    dev->cmd_buffer[pos++] = 0;
                    dev->cmd_buffer[pos++] = 0;
                    dev->cmd_buffer[pos++] = 0;
                    dev->cmd_buffer[pos++] = 0;
                    dev->cmd_buffer[pos++] = 0;
                    dev->cmd_buffer[pos++] = 0;
                    dev->cmd_buffer[pos++] = 0;
                    dev->cmd_buffer[pos++] = 0;
                    dev->cmd_buffer[pos++] = 0;
                    dev->cmd_buffer[pos++] = 0;
                    break;

                case 0x0a: // control mode page (s77): asked by Linux sd (MODE SENSE 10) for the
                           // ATO bit; all fields 0. Only when asked by number: the 3Fh sweep
                           // (147Bug, NetBSD, SysV/68) stays as before
                    if (page == 0x3f) break;
                    dev->cmd_buffer[pos++] = 0x0a; // !PS, page id
                    dev->cmd_buffer[pos++] = 0x0a; // page length
                    for (int i = 0; i < 10; i++)
                        dev->cmd_buffer[pos++] = 0x00; // RLEC, QErr, DQue, EECA, ATO, holdoffs: 0
                    break;

                case 0x38: // Seagate / CDC (Wren) vendor cache control page (s69): asked by
                           // the System V/68 dinit for the m147cdcXX disk types. Layout and
                           // defaults from the WREN IV 94171 product specification, table
                           // 14.2.1-27: cache disabled, prefetch threshold FF, maximum prefetch
                           // 34h; only CE (byte 2 bit 4) is changeable
                    dev->cmd_buffer[pos++] = 0xb8; // PS, page id
                    dev->cmd_buffer[pos++] = 0x0e; // page length
                    if (pc == 1) {                                  // PC = changeable values
                        dev->cmd_buffer[pos++] = 0x10;              // CE
                        for (int i = 0; i < 13; i++)
                            dev->cmd_buffer[pos++] = 0x00;
                    } else {                                        // current / default / saved
                        dev->cmd_buffer[pos++] = 0x00; // WIE, CE (cache enable) = 0, cache table size
                        dev->cmd_buffer[pos++] = 0xff; // prefetch threshold
                        dev->cmd_buffer[pos++] = 0x34; // maximum prefetch
                        dev->cmd_buffer[pos++] = 0x00; // maximum prefetch multiplier
                        dev->cmd_buffer[pos++] = 0x00; // minimum prefetch
                        dev->cmd_buffer[pos++] = 0x00; // minimum prefetch multiplier
                        for (int i = 0; i < 8; i++)
                            dev->cmd_buffer[pos++] = 0x00; // reserved
                    }
                    break;

                case 0x30: { // Apple firmware ID page
                    dev->cmd_buffer[pos++] = 0xb0; // cPS, page id
                    dev->cmd_buffer[pos++] = 0x16; // Page length
                    dev->cmd_buffer[pos++] = 'A';
                    dev->cmd_buffer[pos++] = 'P';
                    dev->cmd_buffer[pos++] = 'P';
                    dev->cmd_buffer[pos++] = 'L';
                    dev->cmd_buffer[pos++] = 'E';
                    dev->cmd_buffer[pos++] = ' ';
                    dev->cmd_buffer[pos++] = 'C';
                    dev->cmd_buffer[pos++] = 'O';
                    dev->cmd_buffer[pos++] = 'M';
                    dev->cmd_buffer[pos++] = 'P';
                    dev->cmd_buffer[pos++] = 'U';
                    dev->cmd_buffer[pos++] = 'T';
                    dev->cmd_buffer[pos++] = 'E';
                    dev->cmd_buffer[pos++] = 'R';
                    dev->cmd_buffer[pos++] = ',';
                    dev->cmd_buffer[pos++] = ' ';
                    dev->cmd_buffer[pos++] = 'I';
                    dev->cmd_buffer[pos++] = 'N';
                    dev->cmd_buffer[pos++] = 'C';
                    dev->cmd_buffer[pos++] = ' ';
                    dev->cmd_buffer[pos++] = ' ';
                    dev->cmd_buffer[pos++] = ' ';
                    break;
                }

                default:
                    if (page != 0x3f) {
                        fprintf(stderr, "  [SD] dev%d mode sense page %02x unhandled\n", dev->id, page);
                        fail = true;
                    }
                    break;
                }
                // s69: PC = 1 asks for the changeable-values mask, not the current values
                // (the 147Bug SCSI firmware senses it before a format and sends MODE SELECT
                // only for differing changeable fields). Masks of a WREN IV (product
                // specification tables 14.2.1-23 / -25 / -27); every other field is not changeable.
                if (pc == 1 && pos > pstart + 2) {
                    memset(dev->cmd_buffer + pstart + 2, 0, pos - pstart - 2);
                    BYTE *pg = dev->cmd_buffer + pstart;
                    if (p == 0x01) {
                        pg[2] = 0xff;                   // AWRE ARRE TB RC EEC PER DTE DCR
                        pg[3] = 0xff;                   // retry count
                    } else if (p == 0x03) {
                        pg[2] = 0xff; pg[3] = 0xff;     // tracks per zone
                        pg[5] = 0xff;                   // alternate sectors per zone
                        pg[8] = 0xff; pg[9] = 0xff;     // alternate tracks per volume
                    } else if (p == 0x38) {
                        pg[2] = 0x10;                   // CE (cache enable)
                    }
                }
            }

            if (!fail) {
                if (ms10) {                             // length of the data that follows the field
                    dev->cmd_buffer[0] = (BYTE)((pos - 2) >> 8);
                    dev->cmd_buffer[1] = (BYTE)(pos - 2);
                } else {
                    dev->cmd_buffer[0] = pos;           // (one more than the SCSI definition, kept as is)
                }
                if (pos > size)
                    pos = size;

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
            fprintf(stderr, "  [SD] dev%d command %s UNIT\n", dev->id,  (dev->cmd_buffer[4] & 0x1) ? "START" : "STOP");
#endif
            scsi_status_complete(dev, SS_GOOD);
            break;

        case SC_RECIEVE_DIAG_RES: {
#ifdef DEBUG_CMD
            fprintf(stderr, "  [SD] dev%d command RECIEVE DIAGNOSTICS RESULTS\n", dev->id);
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
            fprintf(stderr, "  [SD] dev%d command SEND DIAGNOSTICS\n", dev->id);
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
            fprintf(stderr, "  [SD] dev%d command READ CAPACITY\n", dev->id);
#endif
//            hard_disk_info *info = hard_disk_get_info(harddisk);
            uint32_t size = dev->disc.totalsectors ? dev->disc.totalsectors - 1 : 0;   // address of the last block

            dev->cmd_buffer[0] = (size>>24) & 0xff;
            dev->cmd_buffer[1] = (size>>16) & 0xff;
            dev->cmd_buffer[2] = (size>>8) & 0xff;
            dev->cmd_buffer[3] = (size & 0xff);
            dev->cmd_buffer[4] = (dev->disc.bytes_per_sector >> 24)&0xff;
            dev->cmd_buffer[5] = (dev->disc.bytes_per_sector >> 16)&0xff;
            dev->cmd_buffer[6] = (dev->disc.bytes_per_sector >> 8)&0xff;
            dev->cmd_buffer[7] = (dev->disc.bytes_per_sector & 0xff);

            scsi_data_in(dev, 0, 8);
            scsi_status_complete(dev, SS_GOOD);
            break;
        }

        case SC_READ_10:
            dev->disc.lba = (dev->cmd_buffer[2]<<24) | (dev->cmd_buffer[3]<<16) | (dev->cmd_buffer[4]<<8) | dev->cmd_buffer[5];
            dev->disc.blocks = (dev->cmd_buffer[7] << 8) | dev->cmd_buffer[8];
#ifdef DEBUG_CMD
            fprintf(stderr, "  [SD] dev%d command READ EXTENDED start=%08x blocks=%04x\n", dev->id, dev->disc.lba, dev->disc.blocks);
#endif
            if (!hard_disk_range(dev))
                break;
            if (dev->disc.blocks == 0) {            // 0: no transfer
                scsi_status_complete(dev, SS_GOOD);
                break;
            }
            if(hard_disk_read(&dev->disc, dev->disc.lba, dev->disc.block)) {
                scsi_data_in(dev, 2, dev->disc.blocks * dev->disc.bytes_per_sector);
                scsi_status_complete(dev, SS_GOOD);
            } else {
                scsi_status_complete(dev, SS_CHECK_CONDITION);
                sense(dev, false, SK_ILLEGAL_REQUEST, SK_ASC_INVALID_FIELD_IN_CDB, 0);
            }
            break;

        case SC_WRITE_10:
            dev->disc.lba = (dev->cmd_buffer[2]<<24) | (dev->cmd_buffer[3]<<16) | (dev->cmd_buffer[4]<<8) | dev->cmd_buffer[5];
            dev->disc.blocks = (dev->cmd_buffer[7] << 8) | dev->cmd_buffer[8];
#ifdef DEBUG_CMD
            fprintf(stderr, "  [SD] dev%d command WRITE EXTENDED start=%08x blocks=%04x\n", dev->id, dev->disc.lba, dev->disc.blocks);
#endif
            if (!hard_disk_range(dev))
                break;
            if (dev->disc.blocks == 0) {            // 0: no transfer
                scsi_status_complete(dev, SS_GOOD);
                break;
            }
            scsi_data_out(dev, 2, dev->disc.blocks * dev->disc.bytes_per_sector);
            scsi_status_complete(dev, SS_GOOD);
            break;

        case SC_FORMAT_UNIT:
#ifdef DEBUG_CMD
            fprintf(stderr, "  [SD] dev%d command FORMAT UNIT:%s%s%s%s%s\n", dev->id,
                    (dev->cmd_buffer[1] & 0x80) ? " FMT-PINFO" : "",
                    (dev->cmd_buffer[1] & 0x40) ? " RTO_REQ" : "",
                    (dev->cmd_buffer[1] & 0x20) ? " LONG-LIST" : "",
                    (dev->cmd_buffer[1] & 0x10) ? " FMTDATA" : "",
                    (dev->cmd_buffer[1] & 0x08) ? " CMPLIST" : "");
#endif
/*            {
                hard_disk_info *info = hard_disk_get_info(harddisk);
                auto block = std::make_unique<uint8_t[]>(info->sectorbytes);
                for(int cyl = 0; cyl < info->cylinders; cyl++) {
                    for(int head = 0; head < info->heads; head++) {
                        for(int sector = 0; sector < info->sectors; sector++) {
                            hard_disk_write(harddisk, cyl * head * sector, block.get());
                        }
                    }
                }
            } */
            // s69: with FMTDATA the initiator sends a defect list in DATA OUT. Only the
            // 4-byte header is taken (a list after it is not supported: the target would go
            // to STATUS early); the image itself is left as it is (no data is erased).
            if (dev->cmd_buffer[1] & 0x10)
                scsi_data_out(dev, SBUF_MAIN, 4);
            scsi_status_complete(dev, SS_GOOD);
            break;

        case SC_MODE_SELECT_6:
#ifdef DEBUG_CMD
            fprintf(stderr, "  [SD] dev%d command MODE SELECT len=%d\n", dev->id, dev->cmd_buffer[4]);
#endif
            // s69: the parameter list (cmd_buffer[4] bytes) is taken in a DATA OUT phase and
            // ignored. Before, the target went straight to STATUS: the host, which had
            // programmed a transfer of the list, saw an unexpected phase.
            if (dev->cmd_buffer[4])
                scsi_data_out(dev, SBUF_MAIN, dev->cmd_buffer[4]);
            scsi_status_complete(dev, SS_GOOD);
            break;

        case SC_MODE_SELECT_10: {                       // s77: same, list length in CDB bytes 7-8
            int len = (dev->cmd_buffer[7] << 8) | dev->cmd_buffer[8];
#ifdef DEBUG_CMD
            fprintf(stderr, "  [SD] dev%d command MODE SELECT 10 len=%d\n", dev->id, len);
#endif
            if (len > (int)sizeof(dev->cmd_buffer)) len = sizeof(dev->cmd_buffer);
            if (len)
                scsi_data_out(dev, SBUF_MAIN, len);
            scsi_status_complete(dev, SS_GOOD);
            break;
        }

        case SC_VERIFY:
#ifdef DEBUG_CMD
            fprintf(stderr, "  [SD] dev%d command VERIFY BytChk %d\n", dev->id, !!(dev->cmd_buffer[1] & 0x02));
#endif
            if (!(dev->cmd_buffer[1] & 0x02))
                scsi_status_complete(dev, SS_GOOD);
            else
                scsi_unknown_command(dev);
            break;

        default:
//            fprintf(stderr, "  [SD] dev%d command %02x ***UNKNOWN***\n", dev->id, dev->cmd_buffer[0]);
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
    fprintf(stderr, "  [SD] dev%d _doFSA (data %02X, control %03X)\n", dev->id, data, ctrl);
#endif
    if(ctrl & S_RST) {
        bus_scsi_data_write(dev->refid, 0);
        bus_scsi_ctrl_write(dev->refid, 0, S_ALL);
        bus_scsi_ctrl_wait(dev->refid, S_SEL|S_BSY|S_RST, S_ALL);
        dev->state = IDLE; dev->substate = IDLE;
#ifdef DEBUG_FSA
        fprintf(stderr, "  [SD] dev%d scsi bus reset\n", dev->id);
#endif
        dev->state = dev->substate = IDLE;
        dev->buf_control_rpos = dev->buf_control_wpos = 0;
        dev->identify = 0;
        dev->data_buffer_size = 0;
        dev->data_buffer_pos = 0;
        return;
    }
#ifdef DEBUG_FSA
    fprintf(stderr, "  [SD] dev%d state=%s.%s %s\n", dev->id,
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
            dev->timer = 100; // was 200 for 400 ns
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
                dev->identify = 0;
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
            if (scsi_message(dev)) {                // reply queued in MESSAGE IN
                dev->state = TARGET_NEXT_CONTROL;
                _doFSA(dev, false);
                break;
            }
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
            fprintf(stderr, "  [SD] dev%d Parity error? Say what?\n", dev->id);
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
        fprintf(stderr, "  [SD] dev%d : _doFSA() unexpected state %d.%d\n", dev->id,
            dev->state & STATE_MASK, (dev->state & SUB_MASK) >> SUB_SHIFT);
        exit(0);
    }
}

static void scsi_ctrl_changed(SCSI_DEV *dev) {
    _doFSA(dev, false);
}

void scsi_disk_init_device(SCSI_BUS *scsibus, BYTE refid, BYTE id) {
    SCSI_DEV *dev = &scsibus->dev[refid];
    dev->bus = scsibus;
    dev->scsi_ctrl_changed = scsi_ctrl_changed;
    dev->scsi_dev_doFSA = _doFSA;
    dev->refid = refid;
    dev->id = id;
    dev->kind = 0;      // hard disk
    fprintf(stderr, "[SD] plug dev %d at ref %d\n", id, refid);
    device_reset(dev);
}

//
// images: known sizes with their geometry (the product of the geometry is the number of blocks),
// otherwise any size multiple of 512 bytes, with a generic geometry (16 heads, 32 sectors).
// The same table is used in RAM and mmap modes (before s65 the mmap table differed for 300 MB:
// 256-byte sectors).
//
typedef struct {
    uint64_t    size;                   // image size in bytes
    WORD        bytes_per_sector;
    BYTE        nsectors;
    DWORD       ncylinders;
    BYTE        nheads;
} DISK_GEOM;

static const DISK_GEOM disk_geom[] = {
    {  152119296ULL, 256, 63, 1572,  6 },      // 150 MB, 256-byte sectors
    {  304238592ULL, 512, 42, 1572,  9 },      // 300 MB (NetBSD, OS-9)
    {  342614016ULL, 512, 48, 1549,  9 },      // 330 MB (CDC Wren IV Sys V)
    {  524288000ULL, 512, 32, 3200, 10 },      // 500 MB (OS-9 may use 256-byte sectors: scsi_disk_rbf_sector_size)
    { 1992294400ULL, 512, 32, 7600, 16 },      // 1900 MB
    { 3984588800ULL, 512, 32, 7600, 32 },      // 3800 MB
};

#define DISK_MIN_SIZE   (1024ULL * 1024ULL)                 // generic image: at least 1 MB
#define DISK_MAX_BLOCKS 0xFFFFFFFFULL                       // READ CAPACITY (10): 2 TB with 512-byte blocks

static bool disk_geometry(SCSI_DISC *g, uint64_t size) {
    for (size_t i = 0; i < sizeof(disk_geom) / sizeof(disk_geom[0]); i++) {
        if (disk_geom[i].size == size) {
            g->type = (i == 0) ? 1 : 0;
            g->bytes_per_sector = disk_geom[i].bytes_per_sector;
            g->nsectors = disk_geom[i].nsectors;
            g->ncylinders = disk_geom[i].ncylinders;
            g->nheads = disk_geom[i].nheads;
            g->totalsectors = (DWORD)(size / g->bytes_per_sector);
            return true;
        }
    }
    if (size < DISK_MIN_SIZE || (size % 512) != 0 || size / 512 > DISK_MAX_BLOCKS)
        return false;
    g->type = 0;
    g->bytes_per_sector = 512;
    g->nheads = 16;
    g->nsectors = 32;
    g->totalsectors = (DWORD)(size / 512);
    g->ncylinders = g->totalsectors / (16 * 32);            // informational (MODE SENSE pages 3 and 4)
    fprintf(stderr, "[SD] image of %llu bytes: generic geometry, %u blocks of 512 bytes\n",
            (unsigned long long)size, g->totalsectors);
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

bool scsi_disk_eject(SCSI_DISC *disc) {
    bool ok = true;
    if (disc->mmapUsed) {
        if (disc->disk != NULL && disc->hsize != 0) {
            if (msync(disc->disk, disc->hsize, MS_SYNC) != 0) {
                fprintf(stderr, "[SD] msync %s: %s\n", disc->name, strerror(errno));
                ok = false;
            }
            munmap(disc->disk, disc->hsize);
        }
    } else if (disc->disk != NULL) {
        free(disc->disk);
    }
    disc->disk = NULL;
    disc->hsize = 0;
    disc->mmapUsed = false;
    disc->snapFile[0] = 0;
    disc->cur_lba = 0xFFFFFFFF;
    return ok;
}

// OS-9 RBF image: the logical sector size is recorded in LSN0 (DD_SYNC "Cruz" at
// $60, DD_LSNSize at $68, RBF V3). A disk with 256-byte logical sectors is
// presented with 256-byte blocks: the OS-9 SCSI driver (rbvccs) compares the
// READ CAPACITY block size with its descriptor and fails with E$SectSize (176).
static void scsi_disk_rbf_sector_size(SCSI_DISC *disc) {
    const BYTE *p = disc->disk;
    if (p == NULL || disc->bytes_per_sector != 512 || disc->hsize < 0x100) return;
    if (memcmp(p + 0x60, "Cruz", 4) != 0) return;
    WORD lsn_size = (WORD)((p[0x68] << 8) | p[0x69]);
    if (lsn_size != 256) return;
    disc->bytes_per_sector = 256;
    disc->nsectors *= 2;                        // same geometry product for MODE SENSE
    disc->totalsectors *= 2;
    fprintf(stderr, "[SD] OS-9 RBF image with 256-byte sectors: 256-byte blocks\n");
}

//
// load an image: in RAM (copy, written back by Save) or mapped on the file (mmap, MAP_SHARED:
// every write of the guest goes to the file, msync at Save and at the end of the program).
// The image in use is kept if the new one can not be loaded.
//
bool scsi_disk_load(SCSI_DISC *disc, const char *filename, bool use_mmap) {
    char xname[1024];
    const char *path = expandPathOr(filename, xname);
    struct stat st;
    SCSI_DISC g;

    fprintf(stderr, "[SD] want to load %s (%s)\n", filename, use_mmap ? "mmap, read / write" : "RAM copy");
    int fd = open(path, use_mmap ? O_RDWR : O_RDONLY);
    if (fd < 0) {
        fprintf(stderr, "[SD] can't open %s: %s\n", filename, strerror(errno));
        return false;
    }
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
        fprintf(stderr, "[SD] %s is not a regular file\n", filename);
        close(fd);
        return false;
    }
    uint64_t size = (uint64_t)st.st_size;
    memset(&g, 0, sizeof(g));
    if (!disk_geometry(&g, size)) {
        fprintf(stderr, "[SD] %s: unknown disk size %llu\n", filename, (unsigned long long)size);
        close(fd);
        return false;
    }
    if ((uint64_t)(size_t)size != size) {       // 32-bit host: image larger than the address space
        fprintf(stderr, "[SD] %s: image too large for this host\n", filename);
        close(fd);
        return false;
    }
    BYTE *data;
    if (use_mmap) {
        data = mmap(NULL, (size_t)size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        if (data == MAP_FAILED) {
            fprintf(stderr, "[SD] can't mmap %s: %s\n", filename, strerror(errno));
            close(fd);
            return false;
        }
    } else {
        data = malloc((size_t)size);
        if (data == NULL || !read_all(fd, data, (size_t)size)) {
            fprintf(stderr, "[SD] can't read %s into memory\n", filename);
            free(data);
            close(fd);
            return false;
        }
    }
    close(fd);                                  // a mapping stays valid after close

    scsi_disk_eject(disc);                      // previous image (mmap: written back)
    disc->type = g.type;
    disc->bytes_per_sector = g.bytes_per_sector;
    disc->nsectors = g.nsectors;
    disc->ncylinders = g.ncylinders;
    disc->nheads = g.nheads;
    disc->totalsectors = g.totalsectors;
    disc->mmapUsed = use_mmap;
    disc->disk = data;
    disc->hsize = (size_t)size;
    disc->cur_lba = 0xFFFFFFFF;
    snprintf(disc->name, sizeof(disc->name), "%s", filename);
    scsi_disk_rbf_sector_size(disc);
    return true;
}

// RAM copy: the image file is rewritten; mmap: the mapping is written back (msync)
bool scsi_disk_save(SCSI_DISC *disc) {
    if (disc->disk == NULL)
        return false;
    if (disc->snapFile[0]) {                        // s94: never written back to the user's image
        fprintf(stderr, "[SD] %s: disk of a snapshot, not saved (take another snapshot to keep it)\n", disc->name);
        return false;
    }
    if (disc->mmapUsed) {
        if (msync(disc->disk, disc->hsize, MS_SYNC) != 0) {
            fprintf(stderr, "[SD] msync %s: %s\n", disc->name, strerror(errno));
            return false;
        }
        return true;
    }
    bool ok = false;
    char xname[1024];
    FILE *fd = fopen(expandPathOr(disc->name, xname), "wb");
    if (fd) {
        const size_t want = (size_t)disc->totalsectors * disc->bytes_per_sector;   // = image size
        size_t size = fwrite(disc->disk, 1, want, fd);
        if (fclose(fd) != 0)
            size = 0;
        fprintf(stderr, "[SD] %s saved %zu for %zu\n", disc->name, size, want);
        ok = (size == want);
    }
    return ok;
}


void scsi_disk_reset(SCSI_DISC *disc) {
}

void scsi_disk_stop(void *controler) {
}
