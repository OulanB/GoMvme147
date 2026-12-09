//
//  scsi_tape.c
//  Mvme147
//
//  Created by Olivier De Smet on 19/11/2026. & Claude
//  based on the disk model
//
//   QIC tape drive simulation (SCSI-2 sequential access device) : scsi device
//   the tape image is a file in the SIMH "standard format" (.tap) :
//     - data records : 4 bytes little endian length, data, pad byte (if the length is odd), 4 bytes length
//     - tape mark = 00000000, erase gap = FFFFFFFE, end of medium = FFFFFFFF
//     - class 8 records are "bad records" (read as a medium error, never written)
//     - all the other classes are ignored
//

#include <stdio.h>
#include <unistd.h>
#include <string.h>
#include <stdlib.h>
#include <errno.h>
#include <fcntl.h>

#include <sys/file.h>
#include <sys/stat.h>
#include <sys/types.h>

#include "system.h"

//
// options
//
#ifndef TAPE_ALLOW_VARIABLE
#define TAPE_ALLOW_VARIABLE     0           // 0 : the drive only knows fixed blocks of 512 bytes (READ/WRITE with Fixed=1)
                                            // 1 : READ/WRITE with Fixed=0 (variable records up to TAPE_BUF_SIZE) are also accepted
#endif
#define TAPE_DENSITY_DEFAULT    0x10        // QIC-150
#ifndef TAPE_UNIT_ATTENTION
#define TAPE_UNIT_ATTENTION     1           // 1 : report a UNIT ATTENTION after power on, bus reset and tape load
#endif


// #define DEBUG_DEV
// #define DEBUG_CMD
// #define DEBUG_DATA_CM
// #define DEBUG_DATA
// #define DEBUG_FSA
// #define DEBUG_TAPE


#ifdef DEBUG_DEV
#define LOG_DEV(...)    fprintf(stderr, __VA_ARGS__)
#else
#define LOG_DEV(...)    do { if (0) fprintf(stderr, __VA_ARGS__); } while (0)
#endif
#ifdef DEBUG_CMD
#define LOG_CMD(...)    fprintf(stderr, __VA_ARGS__)
#else
#define LOG_CMD(...)    do { if (0) fprintf(stderr, __VA_ARGS__); } while (0)
#endif
#ifdef DEBUG_DATA_CM
#define LOG_DATA_CM(...) fprintf(stderr, __VA_ARGS__)
#else
#define LOG_DATA_CM(...) do { if (0) fprintf(stderr, __VA_ARGS__); } while (0)
#endif
#ifdef DEBUG_DATA
#define LOG_DATA(...)   fprintf(stderr, __VA_ARGS__)
#else
#define LOG_DATA(...)   do { if (0) fprintf(stderr, __VA_ARGS__); } while (0)
#endif
#ifdef DEBUG_FSA
#define LOG_FSA(...)    fprintf(stderr, __VA_ARGS__)
#else
#define LOG_FSA(...)    do { if (0) fprintf(stderr, __VA_ARGS__); } while (0)
#endif
#ifdef DEBUG_TAPE
#define LOG_TAPE(...)   fprintf(stderr, __VA_ARGS__)
#else
#define LOG_TAPE(...)   do { if (0) fprintf(stderr, __VA_ARGS__); } while (0)
#endif

//
// an scsi device ...
//

#define STATE_MASK 0x00ff
#define SUB_SHIFT  8
#define SUB_MASK   0xff00

enum {
    IDLE = 0,
    TARGET_SELECT_WAIT_BUS_SETTLE,
    TARGET_SELECT_WAIT_SEL_0,

    TARGET_NEXT_CONTROL,
    TARGET_WAIT_MSG_BYTE,
    TARGET_WAIT_CMD_BYTE,
    TARGET_WAIT_DATA_IN_BYTE,
    TARGET_WAIT_DATA_OUT_BYTE
};

static char *FSA_state_name[] = {
  "Idle", "Select_wait_bus_settle", "Select_wait_sel_0", "Target_next_control", "Target_wait_msg_byte", "Target_wait_cmd_byte", "Target_wait_data_in_byte", "Target_wait_data_out_byte"
};

enum {
    RECV_BYTE_T_WAIT_ACK_0 = 1,
    RECV_BYTE_T_WAIT_ACK_1,
    SEND_BYTE_T_WAIT_ACK_0,
    SEND_BYTE_T_WAIT_ACK_1
};

static char *FSA_substate_name[] = {
  " ", "recv_wait_ack_0", "recv_wait_ack_1", "send_wait_ack_0", "send_wait_ack_1"
};

enum {
    SBUF_MAIN = 0,
    SBUF_SENSE,
    SBUF_TAPE
};

enum {
    BC_MSG_OR_COMMAND = 0,
    BC_STATUS,
    BC_MESSAGE_1,
    BC_MESSAGE_2,
    BC_DATA_IN,
    BC_DATA_OUT,
    BC_BUS_FREE,
    BC_CALLBACK                         // run tape_callback() : used when the end of a command depends on the data transfer
};

// operations continued by a callback
enum {
    TOP_NONE = 0,
    TOP_READ,                           // READ, READ REVERSE, VERIFY : next chunk of blocks
    TOP_WRITE,                          // WRITE : data received, write it on the tape
    TOP_MODE_SELECT,                    // MODE SELECT : parameter list received
    TOP_GOOD                            // data received, nothing more to do (SEND DIAGNOSTIC)
};

//
// scsi commands (sequential access device)
//
enum {
    SC_TEST_UNIT_READY               = 0x00,
    SC_REWIND                        = 0x01,
    SC_REQUEST_SENSE                 = 0x03,
    SC_READ_BLOCK_LIMITS             = 0x05,
    SC_READ_6                        = 0x08,
    SC_WRITE_6                       = 0x0a,
    SC_READ_REVERSE                  = 0x0f,
    SC_WRITE_FILEMARKS               = 0x10,
    SC_SPACE                         = 0x11,
    SC_INQUIRY                       = 0x12,
    SC_VERIFY                        = 0x13,
    SC_RECOVER_BUFFERED_DATA         = 0x14,
    SC_MODE_SELECT_6                 = 0x15,
    SC_RESERVE_6                     = 0x16,
    SC_RELEASE_6                     = 0x17,
    SC_ERASE                         = 0x19,
    SC_MODE_SENSE_6                  = 0x1a,
    SC_LOAD_UNLOAD                   = 0x1b,
    SC_RECIEVE_DIAG_RES              = 0x1c,
    SC_SEND_DIAGNOSTICS              = 0x1d,
    SC_PREVENT_ALLOW_MEDIUM_REMOVAL  = 0x1e,
    SC_LOCATE                        = 0x2b,
    SC_READ_POSITION                 = 0x34
};

//
// scsi message
//
enum {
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
};

//
// scsi status return
//
enum {
    SS_GOOD                          = 0x00,
    SS_CHECK_CONDITION               = 0x02,
    SS_CONDITION_MET                 = 0x04,
    SS_BUSY                          = 0x08,
    SS_INT_GOOD                      = 0x10,
    SS_INT_CONDITION_MET             = 0x14,
    SS_RESV_CONFLICT                 = 0x18,
    SS_TERMINATED                    = 0x22,
    SS_QUEUE_FULL                    = 0x28
};

//
// scsi sense keys
//
enum {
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
};

// flags of the sense byte 2
#define SENSE_FILEMARK      0x80
#define SENSE_EOM           0x40
#define SENSE_ILI           0x20

//
// scsi addtional sense code qualifiers
//
enum {
    SK_ASC_NO_SENSE                   = 0x00,       // with ascq 04 : beginning of partition/medium, 05 : end of data
    SK_ASC_WRITE_ERROR                = 0x0c,
    SK_ASC_UNRECOVERED_READ_ERROR     = 0x11,
    SK_ASC_INVALID_COMMAND            = 0x20,
    SK_ASC_INVALID_FIELD_IN_CDB       = 0x24,
    SK_ASC_LOGICAL_UNIT_NOT_SUPPORTED = 0x25,
    SK_ASC_INVALID_FIELD_IN_PARAMETER = 0x26,
    SK_ASC_WRITE_PROTECTED            = 0x27,
    SK_ASC_NOT_READY_TO_READY         = 0x28,
    SK_ASC_POWER_ON_RESET             = 0x29,
    SK_ASC_SAVING_NOT_SUPPORTED       = 0x39,
    SK_ASC_MEDIUM_NOT_PRESENT         = 0x3a
};

static char *command_names[256] = {
    [0x00] = "TEST_UNIT_READY", [0x01] = "REWIND", [0x03] = "REQUEST_SENSE", [0x05] = "READ_BLOCK_LIMITS",
    [0x08] = "READ_6", [0x0a] = "WRITE_6", [0x0f] = "READ_REVERSE",
    [0x10] = "WRITE_FILEMARKS", [0x11] = "SPACE", [0x12] = "INQUIRY", [0x13] = "VERIFY",
    [0x14] = "RECOVER_BUFFERED_DATA", [0x15] = "MODE_SELECT_6", [0x16] = "RESERVE_6", [0x17] = "RELEASE_6",
    [0x19] = "ERASE", [0x1a] = "MODE_SENSE_6", [0x1b] = "LOAD_UNLOAD", [0x1c] = "RECIEVE_DIAG_RES",
    [0x1d] = "SEND_DIAGNOSTICS", [0x1e] = "PREVENT_ALLOW_MEDIUM_REMOVAL",
    [0x2b] = "LOCATE", [0x34] = "READ_POSITION"
};

static char *command_name(BYTE cmd) {
    return command_names[cmd] ? command_names[cmd] : "?";
}

//
// controll
//

static void _doFSA(SCSI_DEV *dev, bool timeout);

static scsi_control *buf_control_push(SCSI_DEV *dev) {
    if(dev->buf_control_wpos == sizeof(dev->buf_control)/sizeof(scsi_control))
        fprintf(stderr, "  dev%d buf_control overflow\n", dev->id);

    scsi_control *c = dev->buf_control + dev->buf_control_wpos;
    dev->buf_control_wpos++;
    return c;
}

static scsi_control *buf_control_pop(SCSI_DEV *dev) {
    if(dev->buf_control_rpos == dev->buf_control_wpos)
        fprintf(stderr, "  dev%d buf_control underflow\n", dev->id);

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
#ifdef DEBUG_DATA
    const BYTE *src = (buf == SBUF_TAPE) ? dev->tape.buffer : (buf == SBUF_SENSE) ? dev->sense_buffer : dev->cmd_buffer;
    char dt[40];
    char *ptr = dt;
    for (int i = 0; i < size && i < 32; i++) {
        *ptr++ = isprint(src[i]) ? src[i] : '.';
    }
    *ptr = 0x00;
    fprintf(stderr, "  dev%d sending data (%d):%s\n", dev->id, size, dt);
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

// run tape_callback(op) when the previous actions are done
static void scsi_callback(SCSI_DEV *dev, int op) {
    scsi_control *c;
    c = buf_control_push(dev);
    c->action = BC_CALLBACK;
    c->param1 = op;
}

static void sense(SCSI_DEV *dev, bool deferred, BYTE key, BYTE asc, BYTE ascq) {
    memset(dev->sense_buffer, 0, sizeof(dev->sense_buffer));
    dev->sense_buffer[0] = deferred ? 0x71 : 0x70;
    dev->sense_buffer[2] = key;
    dev->sense_buffer[7] = 10;                          // additional sense length
    dev->sense_buffer[12] = asc;
    dev->sense_buffer[13] = ascq;
}

// sense data of a sequential access device : filemark, EOM, ILI bits and information field
static void sense_ext(SCSI_DEV *dev, BYTE key, BYTE asc, BYTE ascq, BYTE flags, bool valid, SDWORD info) {
    sense(dev, false, key, asc, ascq);
    dev->sense_buffer[2] |= flags;
    if (valid) {
        dev->sense_buffer[0] |= 0x80;
        dev->sense_buffer[3] = ((DWORD)info >> 24) & 0xff;
        dev->sense_buffer[4] = ((DWORD)info >> 16) & 0xff;
        dev->sense_buffer[5] = ((DWORD)info >> 8) & 0xff;
        dev->sense_buffer[6] = ((DWORD)info >> 0) & 0xff;
    }
}

static void scsi_check_condition(SCSI_DEV *dev, BYTE key, BYTE asc, BYTE ascq, BYTE flags, bool valid, SDWORD info) {
    LOG_CMD("  dev%d CHECK CONDITION key=%02x asc=%02x ascq=%02x flags=%02x info=%s%d\n", dev->id,
            key, asc, ascq, flags, valid ? "" : "(invalid)", info);
    scsi_status_complete(dev, SS_CHECK_CONDITION);
    sense_ext(dev, key, asc, ascq, flags, valid, info);
}

static void scsi_unknown_command(SCSI_DEV *dev) {
    fprintf(stderr, "  dev%d command unhandled  %s (%02x, %d)\n", dev->id, command_name(dev->cmd_buffer[0]), dev->cmd_buffer[0], dev->cmd_size);
    scsi_check_condition(dev, SK_ILLEGAL_REQUEST, SK_ASC_INVALID_COMMAND, 0, 0, false, 0);
}

static void scsi_invalid_cdb(SCSI_DEV *dev) {
    scsi_check_condition(dev, SK_ILLEGAL_REQUEST, SK_ASC_INVALID_FIELD_IN_CDB, 0, 0, false, 0);
}

#define MIN(a,b) (((a)<(b))?(a):(b))

//
// SIMH tape image (standard format)
//
//   t->pos   is the position of the tape in the image file (0 = beginning of tape)
//   t->size  is the logical end of the tape (end of data) = the size of the image file
//   t->block_no counts the blocks and the tape marks before the position
//

#define TM_MARK      0x00000000u        // tape mark
#define TM_GAP       0xFFFFFFFEu        // erase gap
#define TM_EOM       0xFFFFFFFFu        // end of medium
#define TM_HALF_GAP  0xFFFEFFFFu        // half gap (forward reads)

// results of tape_read_fwd() and tape_read_rev()
enum {
    TR_RECORD = 0,                      // a good data record
    TR_BAD,                             // a bad data record (class 8) or a damaged record
    TR_MARK,                            // a tape mark
    TR_EOD,                             // end of data (end of the image file or end of medium marker)
    TR_BOT                              // beginning of tape (reverse only)
};

static bool tape_rd(SCSI_TAPE *t, long long off, void *buf, size_t n) {
    BYTE *p = (BYTE *)buf;
    while (n) {
        ssize_t r = pread(t->fd, p, n, (off_t)off);
        if (r < 0) {
            if (errno == EINTR)
                continue;
            return false;
        }
        if (r == 0)
            return false;
        p += r; off += r; n -= (size_t)r;
    }
    return true;
}

static bool tape_wr(SCSI_TAPE *t, long long off, const void *buf, size_t n) {
    const BYTE *p = (const BYTE *)buf;
    while (n) {
        ssize_t r = pwrite(t->fd, p, n, (off_t)off);
        if (r < 0) {
            if (errno == EINTR)
                continue;
            return false;
        }
        p += r; off += r; n -= (size_t)r;
    }
    return true;
}

static bool tape_rd32(SCSI_TAPE *t, long long off, DWORD *v) {
    BYTE b[4];
    if (!tape_rd(t, off, b, 4))
        return false;
    *v = (DWORD)b[0] | ((DWORD)b[1] << 8) | ((DWORD)b[2] << 16) | ((DWORD)b[3] << 24);
    return true;
}

static bool tape_wr32(SCSI_TAPE *t, long long off, DWORD v) {
    BYTE b[4] = { v & 0xff, (v >> 8) & 0xff, (v >> 16) & 0xff, (v >> 24) & 0xff };
    return tape_wr(t, off, b, 4);
}

// padded size of a record : length word, data, pad byte, length word
static long long tape_rec_size(DWORD len) {
    return 8 + (long long)len + (len & 1);
}

// a good record made of several blocks (length multiple of the block length, as the 8 KiB records written by dd
// on a drive with 512 bytes blocks) counts for several blocks and can be read by blocks in fixed mode
static DWORD tape_rec_blocks(const SCSI_TAPE *t, DWORD len) {
    return (t->block_len != 0 && len > t->block_len && len % t->block_len == 0) ? len / t->block_len : 1;
}

//
// read the next object (forward). The data record is copied in buf (the first "max" bytes only),
// *len is the length of the record, *got the number of bytes copied.
// split is the block length (0 : none) : a good record made of several blocks is then read block by block
// (the position stays at the beginning of the record, with t->sub_off bytes already read).
// the position is after the record or the tape mark; it is not changed when the end of data is found.
//
static int tape_read_fwd(SCSI_TAPE *t, BYTE *buf, DWORD max, DWORD *len, DWORD *got, DWORD split) {
    *len = 0;
    *got = 0;
    for (;;) {
        DWORD w;
        if (t->pos + 4 > t->size || !tape_rd32(t, t->pos, &w)) {
            LOG_TAPE("  tape: end of data at %lld\n", t->pos);
            return TR_EOD;
        }
        if (t->sub_off != 0) {                              // inside a record of several blocks
            const DWORD l = w & 0x0FFFFFFF;
            const long long end = t->pos + tape_rec_size(l);
            if (split != 0 && split == t->block_len && l - t->sub_off >= split) {
                DWORD n = (buf != NULL) ? MIN(split, max) : 0;
                if (n && !tape_rd(t, t->pos + 4 + t->sub_off, buf, n))
                    return TR_BAD;
                *len = split;
                *got = n;
                t->sub_off += split;
                t->block_no++;
                if (t->sub_off >= l) {
                    t->pos = end;
                    t->sub_off = 0;
                }
                LOG_TAPE("  tape: good block in a record, sub_off=%u, pos=%lld\n", t->sub_off, t->pos);
                return TR_RECORD;
            }
            // not read by blocks : the rest of the record is a record
            const DWORD rest = l - t->sub_off;
            DWORD n = (buf != NULL) ? MIN(rest, max) : 0;
            if (n && !tape_rd(t, t->pos + 4 + t->sub_off, buf, n))
                return TR_BAD;
            *len = rest;
            *got = n;
            t->block_no += rest / (t->block_len ? t->block_len : 1);
            t->pos = end;
            t->sub_off = 0;
            return TR_RECORD;
        }
        if (w == TM_EOM)
            return TR_EOD;                                  // never read or position past an end of medium marker
        if (w == TM_MARK) {
            t->pos += 4;
            t->block_no++;
            LOG_TAPE("  tape: tape mark, pos=%lld\n", t->pos);
            return TR_MARK;
        }
        if (w == TM_GAP) {                                  // erase gap
            t->pos += 4;
            continue;
        }
        if (w == TM_HALF_GAP) {                             // half of an erase gap marker : realign
            t->pos += 2;
            continue;
        }
        const DWORD cls = w >> 28;
        const DWORD l = w & 0x0FFFFFFF;
        const long long end = t->pos + tape_rec_size(l);
        if (cls == 0 || cls == 8) {                         // standard format : good (0) or bad (8) data record
            if (end > t->size) {                            // truncated record : nothing more to read
                LOG_TAPE("  tape: truncated record at %lld\n", t->pos);
                return TR_EOD;
            }
            DWORD n = (buf != NULL) ? MIN(l, max) : 0;
            int ret = (cls == 8) ? TR_BAD : TR_RECORD;
            DWORD w2;
            if (ret == TR_RECORD && split != 0 && split == t->block_len && tape_rec_blocks(t, l) > 1) {
                // first block of a record of several blocks
                DWORD w2b;
                if (!tape_rd32(t, end - 4, &w2b) || w2b != w || (n = (buf != NULL) ? MIN(split, max) : 0, n && !tape_rd(t, t->pos + 4, buf, n))) {
                    fprintf(stderr, "[TP]  damaged record at %lld in %s\n", t->pos, t->name);
                    *len = l;
                    *got = 0;
                    t->pos = end;
                    t->block_no++;
                    return TR_BAD;
                }
                *len = split;
                *got = n;
                t->sub_off = split;
                t->block_no++;
                LOG_TAPE("  tape: first block of a record of %u bytes, pos=%lld\n", l, t->pos);
                return TR_RECORD;
            }
            if ((n && !tape_rd(t, t->pos + 4, buf, n)) ||
                !tape_rd32(t, end - 4, &w2) || w2 != w) {
                fprintf(stderr, "[TP]  damaged record at %lld in %s\n", t->pos, t->name);
                ret = TR_BAD;
            }
            *len = l;
            *got = n;
            t->pos = end;
            t->block_no += (ret == TR_RECORD) ? tape_rec_blocks(t, l) : 1;
            LOG_TAPE("  tape: %s record, len=%u, pos=%lld\n", ret == TR_BAD ? "bad" : "good", l, t->pos);
            return ret;
        }
        // objects of the other classes are ignored
        if ((cls >= 1 && cls <= 6) || (cls >= 9 && cls <= 0xe)) {
            if (end > t->size)
                return TR_EOD;
            t->pos = end;                                   // private, reserved, tape description record
        } else {
            t->pos += 4;                                    // private or reserved marker
        }
    }
}

//
// read the previous object (reverse). The bytes of the record are copied in reverse order.
// the position is before the record or the tape mark.
// split : as for tape_read_fwd(), the blocks of a record are read from the last one.
//
static int tape_read_rev(SCSI_TAPE *t, BYTE *buf, DWORD max, DWORD *len, DWORD *got, DWORD split) {
    *len = 0;
    *got = 0;
    for (;;) {
        DWORD w;
        long long recpos = t->pos;
        DWORD off = 0;                                      // bytes of the record before the position
        if (t->sub_off != 0) {                              // inside a record of several blocks
            if (!tape_rd32(t, t->pos, &w))
                return TR_BOT;
            off = t->sub_off;
            recpos = t->pos + tape_rec_size(w & 0x0FFFFFFF);
        } else {
            if (t->pos < 4 || !tape_rd32(t, t->pos - 4, &w))
                return TR_BOT;
            if (w == TM_MARK) {
                t->pos -= 4;
                t->block_no--;
                LOG_TAPE("  tape: reverse tape mark, pos=%lld\n", t->pos);
                return TR_MARK;
            }
            if (w == TM_GAP || w == TM_EOM) {
                t->pos -= 4;
                continue;
            }
            if ((w >> 16) == 0xFFFF) {                      // half gap marker in reverse reads
                t->pos -= 2;
                continue;
            }
        }
        const DWORD cls = w >> 28;
        const DWORD l = w & 0x0FFFFFFF;
        if (cls == 0 || cls == 8 || (cls >= 1 && cls <= 6) || (cls >= 9 && cls <= 0xe)) {
            const long long start = recpos - tape_rec_size(l);
            if (start < 0)
                return TR_BOT;
            if (cls == 0 || cls == 8) {
                const DWORD top = (off != 0) ? off : l;      // end of the part of the record to read
                DWORD part = top;                            // length of the part
                int ret = (cls == 8) ? TR_BAD : TR_RECORD;
                DWORD w2;
                if (ret == TR_RECORD && split != 0 && split == t->block_len && top > split && top % split == 0 && l % split == 0)
                    part = split;                            // the last block only
                else if (off != 0)
                    part = off;                              // the beginning of the record up to the position
                DWORD n = (buf != NULL) ? MIN(part, max) : 0;
                if (!tape_rd32(t, start, &w2) || w2 != w) {
                    fprintf(stderr, "[TP]  damaged record before %lld in %s\n", recpos, t->name);
                    ret = TR_BAD;
                    n = 0;
                }
                if (n) {                                    // the last n bytes of the part, in reverse order
                    if (!tape_rd(t, start + 4 + (top - n), buf, n)) {
                        ret = TR_BAD;
                        n = 0;
                    } else {
                        for (DWORD i = 0; i < n / 2; i++) {
                            BYTE b = buf[i];
                            buf[i] = buf[n - 1 - i];
                            buf[n - 1 - i] = b;
                        }
                    }
                }
                *len = part;
                *got = n;
                t->pos = start;
                t->sub_off = (top > part) ? top - part : 0;
                if (ret == TR_BAD)
                    t->sub_off = 0;
                t->block_no -= (part < l && t->block_len && part % t->block_len == 0) ? part / t->block_len : tape_rec_blocks(t, part);
                LOG_TAPE("  tape: reverse %s record, len=%u, pos=%lld sub_off=%u\n", ret == TR_BAD ? "bad" : "good", part, t->pos, t->sub_off);
                return ret;
            }
            t->pos = start;                                 // ignored record class
        } else {
            t->pos -= 4;                                    // ignored marker class
        }
    }
}

// inside a record of several blocks, the end of the record is after the position : the record is cut at the position
static bool tape_cut(SCSI_TAPE *t) {
    if (t->sub_off != 0) {
        const DWORD l = t->sub_off;
        static const BYTE pad = 0;
        if (!tape_wr32(t, t->pos, l) || ((l & 1) && !tape_wr(t, t->pos + 4 + l, &pad, 1)) ||
            !tape_wr32(t, t->pos + 4 + l + (l & 1), l)) {
            fprintf(stderr, "[TP]  write error on %s (%s)\n", t->name, strerror(errno));
            return false;
        }
        t->pos += tape_rec_size(l);
        t->sub_off = 0;
    }
    return true;
}

// the data after the current position are lost : the logical end of the tape is the current position
static bool tape_set_end(SCSI_TAPE *t) {
    if (!tape_cut(t))
        return false;
    if (t->pos < t->size && ftruncate(t->fd, (off_t)t->pos) != 0) {
        fprintf(stderr, "[TP]  can't truncate %s (%s)\n", t->name, strerror(errno));
        return false;
    }
    t->size = t->pos;
    return true;
}

static bool tape_write_record(SCSI_TAPE *t, const BYTE *data, DWORD len) {
    static const BYTE pad = 0;
    if (!tape_cut(t))
        return false;
    const long long p = t->pos;
    if (len > 0x00FFFFFF || len == 0)                       // standard format : 24 bits, 0 is a tape mark
        return false;
    if (!tape_wr32(t, p, len) || !tape_wr(t, p + 4, data, len) ||
        ((len & 1) && !tape_wr(t, p + 4 + len, &pad, 1)) ||
        !tape_wr32(t, p + 4 + len + (len & 1), len)) {
        fprintf(stderr, "[TP]  write error on %s (%s)\n", t->name, strerror(errno));
        return false;
    }
    t->pos = p + tape_rec_size(len);
    t->block_no += tape_rec_blocks(t, len);
    LOG_TAPE("  tape: write record, len=%u, pos=%lld\n", len, t->pos);
    return tape_set_end(t);
}

static bool tape_write_mark(SCSI_TAPE *t) {
    if (!tape_cut(t))
        return false;
    if (!tape_wr32(t, t->pos, TM_MARK)) {
        fprintf(stderr, "[TP]  write error on %s (%s)\n", t->name, strerror(errno));
        return false;
    }
    t->pos += 4;
    t->block_no++;
    LOG_TAPE("  tape: write tape mark, pos=%lld\n", t->pos);
    return tape_set_end(t);
}

static void tape_rewind(SCSI_TAPE *t) {
    t->pos = 0;
    t->sub_off = 0;
    t->block_no = 0;
}

//
// SCSI command for a tape
//

static char __buff[512];

static void scsi_message(SCSI_DEV *dev) {
    if(dev->cmd_buffer[0] & 0x80) {
        dev->identify = dev->cmd_buffer[0];
        LOG_DATA_CM("  dev%d scsi_message IDENTIFY %02X\n", dev->id, dev->identify);
        return;
    }
    int c = sprintf(__buff, "  dev%d Unknown message ", dev->id);
    for (int i=0; i != dev->cmd_size; i++)
        c += sprintf(__buff+c, "%02x", dev->cmd_buffer[i]);
    __buff[c] = 0x00;
    fprintf(stderr, "%s\n", __buff);
}

static BYTE get_lun(SCSI_DEV *dev, BYTE def) {
    if ((dev->identify & 0xA0) == 0x80) {       //
        // lower 3 bits contain LUNTRN
        return dev->identify & 0x07;
    }
    return def;
}

static void bad_lun(SCSI_DEV *dev) {
    scsi_check_condition(dev, SK_ILLEGAL_REQUEST, SK_ASC_LOGICAL_UNIT_NOT_SUPPORTED, 0, 0, false, 0);
}

// specific tape
static BYTE scsi_get_data(SCSI_DEV *dev, BYTE id, DWORD pos) {
    BYTE data = 0;
    switch(id) {
        case SBUF_MAIN:
            LOG_DATA_CM("  dev%d scsi_get_data MAIN, id:%d pos:%d data:%02x\n", dev->id, id, pos, dev->cmd_buffer[pos]);
            data = dev->cmd_buffer[pos];
            break;
        case SBUF_SENSE:
            LOG_DATA_CM("  dev%d scsi_get_data SENSE, id:%d pos:%d data:%02x\n", dev->id, id, pos, dev->sense_buffer[pos]);
            data = dev->sense_buffer[pos];
            break;
        case SBUF_TAPE:
            if (pos < TAPE_BUF_SIZE)
                data = dev->tape.buffer[pos];
            break;
        default:
            fprintf(stderr, "  dev%d scsi_get_data - unknown id\n", dev->id);
            break;
    }
    LOG_DATA("  dev%d scsi_get_data, id:%d pos:%d data:%02x %c\n", dev->id, id, pos, data, data >= 0x20 && data < 0x7f ? (char)data : ' ');
    return data;
}

//
// specific tape
//
static void scsi_put_data(SCSI_DEV *dev, BYTE id, DWORD pos, BYTE data) {
    LOG_DATA("  dev%d scsi_put_data, id:%d pos:%d data:%02x %c\n", dev->id, id, pos, data, data >= 0x20 && data < 0x7f ? (char)data : ' ');
    switch(id) {
        case SBUF_MAIN:
            if (pos < sizeof(dev->cmd_buffer))
                dev->cmd_buffer[pos] = data;
            break;
        case SBUF_SENSE:
            if (pos < sizeof(dev->sense_buffer))
                dev->sense_buffer[pos] = data;
            break;
        case SBUF_TAPE:
            if (pos < TAPE_BUF_SIZE)
                dev->tape.buffer[pos] = data;
            break;
        default:
            fprintf(stderr, "  dev%d scsi_put_data - unknown id\n", dev->id);
    }
}

static void tape_unit_attention(SCSI_DEV *dev, BYTE reason) {
#if TAPE_UNIT_ATTENTION
    dev->tape.unit_attention = reason;
#endif
}

static void device_reset_bus(SCSI_DEV *dev) {
    dev->state = dev->substate = IDLE;
    dev->buf_control_rpos = dev->buf_control_wpos = 0;
    dev->identify = 0;
    dev->data_buffer_size = 0;
    dev->data_buffer_pos = 0;
    dev->tape.op = TOP_NONE;
    bus_scsi_data_write(dev->refid, 0);
    bus_scsi_ctrl_write(dev->refid, 0, S_ALL);
    bus_scsi_ctrl_wait(dev->refid, S_SEL|S_BSY|S_RST, S_ALL);
}

// specific tape
static void device_reset(SCSI_DEV *dev) {
    device_reset_bus(dev);
    sense(dev, false, SK_NO_SENSE, 0, 0);
    tape_unit_attention(dev, TAPE_UA_RESET);
}

//
// helpers
//
static DWORD get24(const BYTE *p) {
    return ((DWORD)p[0] << 16) | ((DWORD)p[1] << 8) | p[2];
}

static SDWORD get24s(const BYTE *p) {
    DWORD v = get24(p);
    return (v & 0x800000) ? (SDWORD)(v | 0xFF000000) : (SDWORD)v;
}

// medium needed
static bool tape_ready(SCSI_DEV *dev) {
    if (dev->tape.loaded)
        return true;
    scsi_check_condition(dev, SK_NOT_READY, SK_ASC_MEDIUM_NOT_PRESENT, 0, 0, false, 0);
    return false;
}

// medium needed, and the tape must not be write protected
static bool tape_writable(SCSI_DEV *dev) {
    if (!tape_ready(dev))
        return false;
    if (dev->tape.write_protect) {
        scsi_check_condition(dev, SK_DATA_PROTECT, SK_ASC_WRITE_PROTECTED, 0, 0, false, 0);
        return false;
    }
    return true;
}

typedef struct {
    bool    set;
    BYTE    key, asc, ascq, flags;
    SDWORD  info;
} tape_cond;

// exceptional condition found by a read, a space ... : info = what remains to do
static void cond_from_read(tape_cond *c, int result, SDWORD info) {
    c->set = true;
    c->info = info;
    c->key = SK_NO_SENSE;
    c->asc = c->ascq = 0;
    c->flags = 0;
    switch (result) {
    case TR_BAD:
        c->key = SK_MEDIUM_ERROR;
        c->asc = SK_ASC_UNRECOVERED_READ_ERROR;
        break;
    case TR_MARK:
        c->flags = SENSE_FILEMARK;
        break;
    case TR_EOD:
        c->key = SK_BLANK_CHECK;
        c->ascq = 0x05;                         // end-of-data detected
        break;
    case TR_BOT:
        c->flags = SENSE_EOM;
        c->ascq = 0x04;                         // beginning-of-partition/medium detected
        break;
    }
}

static void tape_status(SCSI_DEV *dev, const tape_cond *c) {
    if (c->set)
        scsi_check_condition(dev, c->key, c->asc, c->ascq, c->flags, true, c->info);
    else
        scsi_status_complete(dev, SS_GOOD);
}

//
// READ, READ REVERSE, VERIFY : one chunk of the blocks (the transfers are made by chunks of the size of the buffer)
//
static void tape_read_step(SCSI_DEV *dev) {
    SCSI_TAPE *t = &dev->tape;
    const DWORD remaining = t->op_count - t->op_done;
    tape_cond c;
    DWORD len, got;
    DWORD xfer = 0;
    bool more = false;
    memset(&c, 0, sizeof(c));

    if (t->op_fixed) {
        // fixed blocks : each record must have the length of the block
        const DWORD bl = t->block_len;
        DWORD chunk = t->op_verify ? remaining : TAPE_BUF_SIZE / bl;
        DWORD ok = 0;
        if (chunk > remaining)
            chunk = remaining;
        while (ok < chunk) {
            BYTE *dst = t->op_verify ? NULL : t->buffer + ok * bl;
            int r = t->op_reverse ? tape_read_rev(t, dst, bl, &len, &got, bl) : tape_read_fwd(t, dst, bl, &len, &got, bl);
            if (r == TR_RECORD && len == bl) {
                ok++;
                continue;
            }
            if (r == TR_RECORD) {                               // incorrect length block (consumed, not counted)
                c.set = true;
                c.key = SK_NO_SENSE;
                c.flags = SENSE_ILI;
                c.info = (SDWORD)(remaining - ok);
                c.asc = c.ascq = 0;
            } else {
                cond_from_read(&c, r, (SDWORD)(remaining - ok));
            }
            break;
        }
        t->op_done += ok;
        xfer = t->op_verify ? 0 : ok * bl;
        more = !c.set && t->op_done < t->op_count;
    } else {
        // variable block : the transfer length is the maximum number of bytes
        const DWORD req = t->op_count;
        int r = t->op_reverse ? tape_read_rev(t, t->op_verify ? NULL : t->buffer, req, &len, &got, 0)
                              : tape_read_fwd(t, t->op_verify ? NULL : t->buffer, req, &len, &got, 0);
        switch (r) {
        case TR_RECORD:
            xfer = t->op_verify ? 0 : got;
            if (len != req) {
                const bool over = len > req;
                // SILI : only an overlength block is reported, and only if the block length is not zero
                if (!(t->op_sili && (!over || t->block_len == 0))) {
                    c.set = true;
                    c.key = SK_NO_SENSE;
                    c.flags = SENSE_ILI;
                    c.info = (SDWORD)req - (SDWORD)len;
                    c.asc = c.ascq = 0;
                }
            }
            break;
        default:
            cond_from_read(&c, r, (SDWORD)req);
            break;
        }
        t->op_done = t->op_count;
    }

    LOG_CMD("  dev%d read step : %u bytes, %s\n", dev->id, xfer, c.set ? "condition" : (more ? "more" : "done"));
    if (xfer > 0)
        scsi_data_in(dev, SBUF_TAPE, xfer);
    if (more)
        scsi_callback(dev, TOP_READ);
    else
        tape_status(dev, &c);
}

static void tape_cmd_read(SCSI_DEV *dev, bool reverse, bool verify) {
    SCSI_TAPE *t = &dev->tape;
    const BYTE *cdb = dev->cmd_buffer;
    const bool fixed = cdb[1] & 0x01;
    const bool sili = !verify && (cdb[1] & 0x02);
    const DWORD count = get24(cdb + 2);

    LOG_CMD("  dev%d command %s fixed=%d sili=%d count=%u\n", dev->id, command_name(cdb[0]), fixed, sili, count);
    if (!tape_ready(dev))
        return;
    if ((verify && (cdb[1] & 0x02)) ||                          // byte compare is not supported
        (sili && fixed) ||
        (fixed && t->block_len == 0) ||
        (!fixed && !TAPE_ALLOW_VARIABLE) ||
        (!fixed && !verify && count > TAPE_BUF_SIZE)) {
        scsi_invalid_cdb(dev);
        return;
    }
    if (count == 0) {
        scsi_status_complete(dev, SS_GOOD);
        return;
    }
    t->op = TOP_READ;
    t->op_fixed = fixed;
    t->op_reverse = reverse;
    t->op_verify = verify;
    t->op_sili = sili;
    t->op_count = count;
    t->op_done = 0;
    tape_read_step(dev);
}

//
// WRITE : the data are received by chunks of the size of the buffer, then written on the tape
//
static void tape_write_queue(SCSI_DEV *dev) {
    SCSI_TAPE *t = &dev->tape;
    DWORD remaining = t->op_count - t->op_done;
    if (t->op_fixed) {
        t->op_chunk = MIN(remaining, TAPE_BUF_SIZE / t->block_len);
        t->op_bytes = t->op_chunk * t->block_len;
    } else {
        t->op_chunk = 1;
        t->op_bytes = t->op_count;
    }
    scsi_data_out(dev, SBUF_TAPE, t->op_bytes);
    scsi_callback(dev, TOP_WRITE);
}

static void tape_write_step(SCSI_DEV *dev) {
    SCSI_TAPE *t = &dev->tape;
    const DWORD bl = t->op_fixed ? t->block_len : t->op_count;
    DWORD i;
    for (i = 0; i < t->op_chunk; i++) {
        if (!tape_write_record(t, t->buffer + i * bl, bl))
            break;
    }
    if (i != t->op_chunk) {
        t->op_done += i;
        scsi_check_condition(dev, SK_MEDIUM_ERROR, SK_ASC_WRITE_ERROR, 0, 0, true,
                             t->op_fixed ? (SDWORD)(t->op_count - t->op_done) : (SDWORD)t->op_count);
        return;
    }
    t->op_done += t->op_chunk;
    if (t->op_fixed && t->op_done < t->op_count)
        tape_write_queue(dev);
    else
        scsi_status_complete(dev, SS_GOOD);
}

static void tape_cmd_write(SCSI_DEV *dev) {
    SCSI_TAPE *t = &dev->tape;
    const BYTE *cdb = dev->cmd_buffer;
    const bool fixed = cdb[1] & 0x01;
    const DWORD count = get24(cdb + 2);

    LOG_CMD("  dev%d command WRITE fixed=%d count=%u\n", dev->id, fixed, count);
    if (!tape_writable(dev))
        return;
    if ((fixed && t->block_len == 0) ||
        (!fixed && !TAPE_ALLOW_VARIABLE) ||
        (!fixed && count > TAPE_BUF_SIZE)) {
        scsi_invalid_cdb(dev);
        return;
    }
    if (count == 0) {
        scsi_status_complete(dev, SS_GOOD);
        return;
    }
    t->op = TOP_WRITE;
    t->op_fixed = fixed;
    t->op_count = count;
    t->op_done = 0;
    tape_write_queue(dev);
}

//
// WRITE FILEMARKS
//
static void tape_cmd_write_filemarks(SCSI_DEV *dev) {
    SCSI_TAPE *t = &dev->tape;
    const BYTE *cdb = dev->cmd_buffer;
    const DWORD count = get24(cdb + 2);

    LOG_CMD("  dev%d command WRITE FILEMARKS count=%u wsmk=%d immed=%d\n", dev->id, count, (cdb[1] >> 1) & 1, cdb[1] & 1);
    if (!tape_writable(dev))
        return;
    if (cdb[1] & 0x02) {                                        // setmarks are not in the SIMH standard format
        scsi_invalid_cdb(dev);
        return;
    }
    DWORD i;
    for (i = 0; i < count; i++) {
        if (!tape_write_mark(t))
            break;
    }
    if (i != count)
        scsi_check_condition(dev, SK_MEDIUM_ERROR, SK_ASC_WRITE_ERROR, 0, 0, true, (SDWORD)(count - i));
    else
        scsi_status_complete(dev, SS_GOOD);
}

//
// SPACE
//
static void tape_cmd_space(SCSI_DEV *dev) {
    SCSI_TAPE *t = &dev->tape;
    const BYTE *cdb = dev->cmd_buffer;
    const int code = cdb[1] & 0x07;
    const SDWORD count = get24s(cdb + 2);
    const bool rev = count < 0;
    const DWORD n = rev ? (DWORD)(-count) : (DWORD)count;
    tape_cond c;
    DWORD len, got;
    DWORD done = 0, run = 0;
    int r = TR_RECORD;

    LOG_CMD("  dev%d command SPACE code=%d count=%d\n", dev->id, code, count);
    memset(&c, 0, sizeof(c));
    if (!tape_ready(dev))
        return;
    if (code > 3) {                                             // setmarks
        scsi_invalid_cdb(dev);
        return;
    }
    switch (code) {
    case 0:                                                     // blocks
        while (done < n) {
            r = rev ? tape_read_rev(t, NULL, 0, &len, &got, t->block_len) : tape_read_fwd(t, NULL, 0, &len, &got, t->block_len);
            if (r != TR_RECORD && r != TR_BAD)
                break;
            done++;
        }
        if (done < n)
            cond_from_read(&c, r, (SDWORD)(n - done));
        break;

    case 1:                                                     // filemarks
        while (done < n) {
            r = rev ? tape_read_rev(t, NULL, 0, &len, &got, 0) : tape_read_fwd(t, NULL, 0, &len, &got, 0);
            if (r == TR_MARK) {
                done++;
            } else if (r != TR_RECORD && r != TR_BAD) {
                break;
            }
        }
        if (done < n)
            cond_from_read(&c, r, (SDWORD)(n - done));
        break;

    case 2:                                                     // sequential filemarks
        while (run < n) {
            r = rev ? tape_read_rev(t, NULL, 0, &len, &got, 0) : tape_read_fwd(t, NULL, 0, &len, &got, 0);
            if (r == TR_MARK) {
                run++;
            } else if (r == TR_RECORD || r == TR_BAD) {
                run = 0;
            } else {
                break;
            }
        }
        if (run < n) {
            cond_from_read(&c, r, 0);
            // the valid bit of the sense data is zero
        }
        break;

    case 3:                                                     // end of data
        do {
            r = tape_read_fwd(t, NULL, 0, &len, &got, 0);
        } while (r != TR_EOD);
        break;
    }
    if (c.set) {
        scsi_check_condition(dev, c.key, c.asc, c.ascq, c.flags, code != 2, c.info);
        // BLANK CHECK at the end of data is reported with the EOM bit only after early warning (never)
    } else {
        scsi_status_complete(dev, SS_GOOD);
    }
}

//
// LOCATE : position the tape before the block "address" (the blocks and the tape marks are counted)
//
static void tape_cmd_locate(SCSI_DEV *dev) {
    SCSI_TAPE *t = &dev->tape;
    const BYTE *cdb = dev->cmd_buffer;
    const DWORD addr = ((DWORD)cdb[3] << 24) | ((DWORD)cdb[4] << 16) | ((DWORD)cdb[5] << 8) | cdb[6];
    DWORD len, got;

    LOG_CMD("  dev%d command LOCATE block=%u cp=%d partition=%d\n", dev->id, addr, (cdb[1] >> 1) & 1, cdb[8]);
    if (!tape_ready(dev))
        return;
    if ((cdb[1] & 0x02) && cdb[8] != 0) {                       // there is only one partition
        scsi_invalid_cdb(dev);
        return;
    }
    if (addr < t->block_no)
        tape_rewind(t);
    while (t->block_no < addr) {
        int r = tape_read_fwd(t, NULL, 0, &len, &got, t->block_len);
        if (r == TR_EOD) {
            scsi_check_condition(dev, SK_BLANK_CHECK, 0, 0x05, 0, false, 0);
            return;
        }
    }
    scsi_status_complete(dev, SS_GOOD);
}

//
// READ POSITION
//
static void tape_cmd_read_position(SCSI_DEV *dev) {
    SCSI_TAPE *t = &dev->tape;
    BYTE *d = dev->cmd_buffer;

    LOG_CMD("  dev%d command READ POSITION bt=%d\n", dev->id, dev->cmd_buffer[1] & 1);
    if (!tape_ready(dev))
        return;
    memset(d, 0, 20);
    d[0] = (t->pos == 0 && t->sub_off == 0) ? 0x80 : 0x00;                         // BOP, no EOP, block locations are valid
    d[4] = (t->block_no >> 24) & 0xff;                          // first block location
    d[5] = (t->block_no >> 16) & 0xff;
    d[6] = (t->block_no >> 8) & 0xff;
    d[7] = t->block_no & 0xff;
    d[8] = d[4]; d[9] = d[5]; d[10] = d[6]; d[11] = d[7];       // last block location : nothing in the buffer
    scsi_data_in(dev, SBUF_MAIN, 20);
    scsi_status_complete(dev, SS_GOOD);
}

//
// MODE SENSE / MODE SELECT
//
static void tape_default_pages(SCSI_TAPE *t) {
    memset(t->page01, 0, sizeof(t->page01));
    t->page01[0] = 0x01;
    t->page01[1] = 0x0a;
    t->page01[2] = 0x04;                                        // PER
    memset(t->page10, 0, sizeof(t->page10));
    t->page10[0] = 0x10;
    t->page10[1] = 0x0e;
    t->page10[8] = 0x40;                                        // BIS : block identifiers supported
}

// build a mode page in out[], returns its size, 0 if the page is not supported
static int tape_mode_page(SCSI_TAPE *t, int page, int pc, BYTE *out) {
    int size = 0;
    switch (page) {
    case 0x01:
        size = 2 + 0x0a;
        memcpy(out, t->page01, size);
        break;
    case 0x02:                                                  // disconnect-reconnect page
        size = 2 + 0x0e;
        memset(out, 0, size);
        out[0] = 0x02;
        out[1] = 0x0e;
        break;
    case 0x10:
        size = 2 + 0x0e;
        memcpy(out, t->page10, size);
        break;
    case 0x11:                                                  // medium partition page : no additional partition
        size = 2 + 0x06;
        memset(out, 0, size);
        out[0] = 0x11;
        out[1] = 0x06;
        break;
    default:
        return 0;
    }
    if (pc == 1)                                                // changeable values : nothing can be changed by the default fields
        memset(out + 2, 0, size - 2);
    return size;
}

static void tape_cmd_mode_sense(SCSI_DEV *dev) {
    SCSI_TAPE *t = &dev->tape;
    BYTE *d = dev->cmd_buffer;
    const int pc = d[2] >> 6;
    const int page = d[2] & 0x3f;
    const bool dbd = d[1] & 0x08;
    int size = d[4];
    int pos = 4;
    static const int all_pages[] = { 0x01, 0x02, 0x10, 0x11 };

    LOG_CMD("  dev%d command MODE SENSE 6 pc=%d page=%02x dbd=%d alloc=%02x\n", dev->id, pc, page, dbd, size);
    if (pc == 3) {                                              // saved values
        scsi_check_condition(dev, SK_ILLEGAL_REQUEST, SK_ASC_SAVING_NOT_SUPPORTED, 0, 0, false, 0);
        return;
    }
    BYTE hdr[12];
    memset(hdr, 0, sizeof(hdr));
    hdr[2] = (t->loaded && t->write_protect ? 0x80 : 0x00) | ((t->buffered & 7) << 4) | (t->speed & 0x0f);
    if (!dbd) {
        hdr[3] = 8;                                             // block descriptor length
        hdr[4] = t->density;
        hdr[9] = (t->block_len >> 16) & 0xff;                   // block length
        hdr[10] = (t->block_len >> 8) & 0xff;
        hdr[11] = t->block_len & 0xff;
        pos = 12;
    }
    memcpy(d, hdr, pos);
    BYTE tmp[64];
    if (page == 0x3f) {
        for (unsigned i = 0; i < sizeof(all_pages) / sizeof(all_pages[0]); i++) {
            int n = tape_mode_page(t, all_pages[i], pc, tmp);
            memcpy(d + pos, tmp, n);
            pos += n;
        }
    } else if (page == 0x00) {
        // page code 0 : no mode page, only the header and the block descriptor.
        // NetBSD st(4) always asks for page 0 (st_mode_sense, at attach and at open)
        // to read the density, the block length and the write protect bit.
    } else {
        int n = tape_mode_page(t, page, pc, tmp);
        if (n == 0) {
            fprintf(stderr, "  dev%d mode sense page %02x unhandled\n", dev->id, page);
            scsi_invalid_cdb(dev);
            return;
        }
        memcpy(d + pos, tmp, n);
        pos += n;
    }
    d[0] = pos - 1;
    if (pos > size)
        pos = size;
    if (pos > 0)
        scsi_data_in(dev, SBUF_MAIN, pos);
    scsi_status_complete(dev, SS_GOOD);
}

static void tape_cmd_mode_select(SCSI_DEV *dev) {
    SCSI_TAPE *t = &dev->tape;
    const DWORD len = dev->cmd_buffer[4];

    LOG_CMD("  dev%d command MODE SELECT 6 pf=%d sp=%d len=%u\n", dev->id, (dev->cmd_buffer[1] >> 4) & 1, dev->cmd_buffer[1] & 1, len);
    if (len == 0) {
        scsi_status_complete(dev, SS_GOOD);
        return;
    }
    t->op = TOP_MODE_SELECT;
    t->op_bytes = len;
    scsi_data_out(dev, SBUF_TAPE, len);
    scsi_callback(dev, TOP_MODE_SELECT);
}

// the parameter list has been received : check it, then apply it
static void tape_mode_select_done(SCSI_DEV *dev) {
    SCSI_TAPE *t = &dev->tape;
    const BYTE *b = t->buffer;
    const DWORD len = t->op_bytes;
    DWORD pos;
    BYTE density = t->density, buffered = t->buffered, speed = t->speed;
    DWORD block_len = t->block_len;
    BYTE page01[12], page10[16];
    bool ok = true;

    memcpy(page01, t->page01, sizeof(page01));
    memcpy(page10, t->page10, sizeof(page10));
    if (len < 4) {
        scsi_check_condition(dev, SK_ILLEGAL_REQUEST, SK_ASC_INVALID_FIELD_IN_PARAMETER, 0, 0, false, 0);
        return;
    }
    buffered = (b[2] >> 4) & 7;
    speed = b[2] & 0x0f;
    const DWORD bdl = b[3];
    pos = 4;
    if (bdl >= 8 && len >= 12) {
        if (b[4] == 0x00)
            density = TAPE_DENSITY_DEFAULT;                     // default density
        else if (b[4] != 0x7f)
            density = b[4];                                     // 7F : no change
        block_len = ((DWORD)b[9] << 16) | ((DWORD)b[10] << 8) | b[11];
#if TAPE_ALLOW_VARIABLE
        if (block_len != 0 && block_len != TAPE_BLOCK_LEN)
#else
        if (block_len != TAPE_BLOCK_LEN)
#endif
            ok = false;
    }
    pos += bdl;
    while (ok && pos + 2 <= len) {
        const int page = b[pos] & 0x3f;
        const DWORD plen = b[pos + 1];
        if (page == 0x00) {                                     // vendor page 0 (st(4) quirk ST_Q_NEEDS_PAGE_0 sends
            pos = len;                                          // back what MODE SENSE returned) : no format, ignored
            break;
        }
        if (pos + 2 + plen > len) {
            ok = false;
            break;
        }
        switch (page) {
        case 0x01:
            memcpy(page01 + 2, b + pos + 2, MIN(plen, 10));
            break;
        case 0x10:
            memcpy(page10 + 2, b + pos + 2, MIN(plen, 14));
            break;
        case 0x02:                                              // disconnect-reconnect : not used
        case 0x0a:                                              // control mode page
            break;
        case 0x11:                                              // medium partition : only the single partition
            if (plen >= 2 && b[pos + 3] != 0)
                ok = false;
            break;
        default:
            ok = false;
            break;
        }
        pos += 2 + plen;
    }
    if (!ok) {
        scsi_check_condition(dev, SK_ILLEGAL_REQUEST, SK_ASC_INVALID_FIELD_IN_PARAMETER, 0, 0, false, 0);
        return;
    }
    t->density = density;
    t->buffered = buffered;
    t->speed = speed;
    if (block_len != t->block_len && t->sub_off != 0) {         // leave the record of several blocks
        DWORD l, g;
        tape_read_fwd(t, NULL, 0, &l, &g, 0);
    }
    t->block_len = block_len;
    memcpy(t->page01, page01, sizeof(page01));
    memcpy(t->page10, page10, sizeof(page10));
    scsi_status_complete(dev, SS_GOOD);
}

//
// INQUIRY, REQUEST SENSE ...
//
static void tape_cmd_inquiry(SCSI_DEV *dev) {
    BYTE *d = dev->cmd_buffer;
    int lun = get_lun(dev, d[1] >> 5);
    int size = d[4];                                            // is alloc

    LOG_CMD("  dev%d command INQUIRY lun=%d EVPD=%d page=%d alloc=%02x link=%02x\n", dev->id,
            lun, d[1] & 1, d[2], d[4], d[5]);
    if (d[1] & 1) {                                             // no vital product data
        scsi_invalid_cdb(dev);
        return;
    }
    memset(d, 0, 148);
    // vendor and product information must be padded with spaces
    memset(&d[8], 0x20, 28);
    if (lun != 0) {
        d[0] = 0x7f;                                            // logical unit not present
    } else {
        d[0] = 0x01;                                            // device is a sequential-access device (tape)
    }
    d[1] = 0x80;                                                // removable medium
    d[2] = 0x02;                                                // device complies with SCSI-2
    d[3] = 0x02;                                                // response data format scsi 2
    d[4] = 31;                                                  // additional length
    memcpy(&d[8],  "ARCHIVE ", 8);
    memcpy(&d[16], "VIPER 150 21247 ", 16);
    memcpy(&d[32], "-005", 4);
    if (size > 36)
        size = 36;
    if (size > 0)
        scsi_data_in(dev, SBUF_MAIN, size);
    scsi_status_complete(dev, SS_GOOD);
}

static void tape_cmd_request_sense(SCSI_DEV *dev) {
    SCSI_TAPE *t = &dev->tape;
    int size = dev->cmd_buffer[4];

    LOG_CMD("  dev%d command REQUEST SENSE alloc=%d\n", dev->id, size);
    // a unit attention is reported by REQUEST SENSE when there is no other sense data
    if (t->unit_attention != TAPE_UA_NONE && (dev->sense_buffer[2] & 0x0f) == SK_NO_SENSE && !(dev->sense_buffer[2] & 0xf0)) {
        sense(dev, false, SK_UNIT_ATTENTION,
              t->unit_attention == TAPE_UA_RESET ? SK_ASC_POWER_ON_RESET : SK_ASC_NOT_READY_TO_READY, 0);
        t->unit_attention = TAPE_UA_NONE;
    }
    if (size == 0)
        size = 4;                                               // SCSI-1 : 4 bytes
    size = MIN(size, (int)sizeof(dev->sense_buffer));
    // the sense data are copied : they are cleared now (no sense), the transfer will use the copy
    memset(dev->cmd_buffer, 0, size);
    memcpy(dev->cmd_buffer, dev->sense_buffer, size);
    sense(dev, false, SK_NO_SENSE, 0, 0);
    scsi_data_in(dev, SBUF_MAIN, size);
    scsi_status_complete(dev, SS_GOOD);
}

static void tape_cmd_read_block_limits(SCSI_DEV *dev) {
    BYTE *d = dev->cmd_buffer;
#if TAPE_ALLOW_VARIABLE
    const DWORD max = TAPE_BUF_SIZE, min = 1;
#else
    const DWORD max = TAPE_BLOCK_LEN, min = TAPE_BLOCK_LEN;     // fixed block device
#endif
    LOG_CMD("  dev%d command READ BLOCK LIMITS\n", dev->id);
    d[0] = 0;
    d[1] = (max >> 16) & 0xff;
    d[2] = (max >> 8) & 0xff;
    d[3] = max & 0xff;
    d[4] = (min >> 8) & 0xff;
    d[5] = min & 0xff;
    scsi_data_in(dev, SBUF_MAIN, 6);
    scsi_status_complete(dev, SS_GOOD);
}

// continue a command after a data transfer (BC_CALLBACK)
static void tape_callback(SCSI_DEV *dev, int op) {
    switch (op) {
    case TOP_READ:
        tape_read_step(dev);
        break;
    case TOP_WRITE:
        tape_write_step(dev);
        break;
    case TOP_MODE_SELECT:
        tape_mode_select_done(dev);
        break;
    default:
        scsi_status_complete(dev, SS_GOOD);
        break;
    }
}

// specific tape
static void scsi_command(SCSI_DEV *dev) {
    SCSI_TAPE *t = &dev->tape;
    const BYTE cmd = dev->cmd_buffer[0];

    LOG_CMD("  dev%d command %02x %02x %02x %02x %02x %02x %s\n", dev->id,
        dev->cmd_buffer[0], dev->cmd_buffer[1], dev->cmd_buffer[2],
        dev->cmd_buffer[3], dev->cmd_buffer[4], dev->cmd_buffer[5], command_name(cmd));
    t->op = TOP_NONE;

    // INQUIRY and REQUEST SENSE are not affected by unit attention and do not clear the sense data
    if (cmd == SC_REQUEST_SENSE) {
        tape_cmd_request_sense(dev);
        return;
    }
    if (cmd == SC_INQUIRY) {
        tape_cmd_inquiry(dev);
        return;
    }
    if (get_lun(dev, dev->cmd_buffer[1] >> 5) != 0) {
        bad_lun(dev);
        return;
    }
    if (t->unit_attention != TAPE_UA_NONE) {
        scsi_check_condition(dev, SK_UNIT_ATTENTION,
                             t->unit_attention == TAPE_UA_RESET ? SK_ASC_POWER_ON_RESET : SK_ASC_NOT_READY_TO_READY,
                             0, 0, false, 0);
        t->unit_attention = TAPE_UA_NONE;
        return;
    }
    sense(dev, false, SK_NO_SENSE, 0, 0);

    switch (cmd) {
        case SC_TEST_UNIT_READY:
            if (tape_ready(dev))
                scsi_status_complete(dev, SS_GOOD);
            break;

        case SC_REWIND:
            LOG_CMD("  dev%d command REWIND immed=%d\n", dev->id, dev->cmd_buffer[1] & 1);
            if (tape_ready(dev)) {
                tape_rewind(t);
                scsi_status_complete(dev, SS_GOOD);
            }
            break;

        case SC_READ_BLOCK_LIMITS:
            tape_cmd_read_block_limits(dev);
            break;

        case SC_READ_6:
            tape_cmd_read(dev, false, false);
            break;

        case SC_READ_REVERSE:
            tape_cmd_read(dev, true, false);
            break;

        case SC_VERIFY:
            tape_cmd_read(dev, false, true);
            break;

        case SC_WRITE_6:
            tape_cmd_write(dev);
            break;

        case SC_WRITE_FILEMARKS:
            tape_cmd_write_filemarks(dev);
            break;

        case SC_SPACE:
            tape_cmd_space(dev);
            break;

        case SC_LOCATE:
            tape_cmd_locate(dev);
            break;

        case SC_READ_POSITION:
            tape_cmd_read_position(dev);
            break;

        case SC_ERASE:
            LOG_CMD("  dev%d command ERASE long=%d\n", dev->id, dev->cmd_buffer[1] & 1);
            if (tape_writable(dev)) {
                if (dev->cmd_buffer[1] & 1) {                   // long erase : everything after the position is erased
                    if (!tape_set_end(t)) {
                        scsi_check_condition(dev, SK_MEDIUM_ERROR, SK_ASC_WRITE_ERROR, 0, 0, false, 0);
                        break;
                    }
                }
                scsi_status_complete(dev, SS_GOOD);
            }
            break;

        case SC_LOAD_UNLOAD:
            LOG_CMD("  dev%d command %s (immed=%d reten=%d eot=%d)\n", dev->id, (dev->cmd_buffer[4] & 1) ? "LOAD" : "UNLOAD",
                    dev->cmd_buffer[1] & 1, (dev->cmd_buffer[4] >> 1) & 1, (dev->cmd_buffer[4] >> 2) & 1);
            if (tape_ready(dev)) {                              // the cartridge stays in the drive : the tape is rewound
                tape_rewind(t);
                scsi_status_complete(dev, SS_GOOD);
            }
            break;

        case SC_MODE_SENSE_6:
            tape_cmd_mode_sense(dev);
            break;

        case SC_MODE_SELECT_6:
            tape_cmd_mode_select(dev);
            break;

        case SC_RESERVE_6:
        case SC_RELEASE_6:
            LOG_CMD("  dev%d command %s UNIT\n", dev->id, cmd == SC_RESERVE_6 ? "RESERVE" : "RELEASE");
            scsi_status_complete(dev, SS_GOOD);
            break;

        case SC_PREVENT_ALLOW_MEDIUM_REMOVAL:
            LOG_CMD("  dev%d command %s MEDIUM REMOVAL\n", dev->id, (dev->cmd_buffer[4] & 1) ? "PREVENT" : "ALLOW");
            t->prevent = dev->cmd_buffer[4] & 1;
            scsi_status_complete(dev, SS_GOOD);
            break;

        case SC_RECIEVE_DIAG_RES: {
            LOG_CMD("  dev%d command RECIEVE DIAGNOSTICS RESULTS\n", dev->id);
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
            if (size > 0)
                scsi_data_in(dev, SBUF_MAIN, size);
            scsi_status_complete(dev, SS_GOOD);
            break;
        }

        case SC_SEND_DIAGNOSTICS: {
            LOG_CMD("  dev%d command SEND DIAGNOSTICS\n", dev->id);
            DWORD size = (dev->cmd_buffer[3] << 8) | dev->cmd_buffer[4];
            if ((dev->cmd_buffer[1] & 4) || size == 0) {        // self-test, or nothing to send
                scsi_status_complete(dev, SS_GOOD);
            } else if (size > TAPE_BUF_SIZE) {
                scsi_invalid_cdb(dev);
            } else {                                            // the parameter list is received and ignored
                scsi_data_out(dev, SBUF_TAPE, size);
                scsi_callback(dev, TOP_GOOD);
            }
            break;
        }

        default:
            scsi_unknown_command(dev);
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
    LOG_FSA("  dev%d _doFSA (data %02X, control %03X)\n", dev->id, data, ctrl);
    if(ctrl & S_RST) {
        bus_scsi_data_write(dev->refid, 0);
        bus_scsi_ctrl_write(dev->refid, 0, S_ALL);
        bus_scsi_ctrl_wait(dev->refid, S_SEL|S_BSY|S_RST, S_ALL);
        dev->state = IDLE; dev->substate = IDLE;
        LOG_FSA("  dev%d scsi bus reset\n", dev->id);
        dev->state = dev->substate = IDLE;
        dev->buf_control_rpos = dev->buf_control_wpos = 0;
        dev->identify = 0;
        dev->data_buffer_size = 0;
        dev->data_buffer_pos = 0;
        dev->tape.op = TOP_NONE;
        tape_unit_attention(dev, TAPE_UA_RESET);
        return;
    }
    LOG_FSA("  dev%d state=%s.%s %s\n", dev->id,
        FSA_state_name[dev->state & STATE_MASK], FSA_substate_name[(dev->state & SUB_MASK) >> SUB_SHIFT],
        timeout ? "timeout" : "change");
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

            case BC_CALLBACK: {
                const int op = ctl->param1;             // ctl may be overwritten by the actions pushed by the callback
                tape_callback(dev, op);
                dev->state = TARGET_NEXT_CONTROL;
                _doFSA(dev, false);
                break;
            }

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
            fprintf(stderr, "  dev%d Parity error? Say what?\n", dev->id);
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
        fprintf(stderr, "  dev%d : _doFSA() unexpected state %d.%d\n", dev->id,
            dev->state & STATE_MASK, (dev->state & SUB_MASK) >> SUB_SHIFT);
        exit(0);
    }
}

static void scsi_ctrl_changed(SCSI_DEV *dev) {
    _doFSA(dev, false);
}

void scsi_tape_init_device(SCSI_BUS *scsibus, BYTE refid, BYTE id) {
    SCSI_DEV *dev = &scsibus->dev[refid];
    dev->bus = scsibus;
    dev->scsi_ctrl_changed = scsi_ctrl_changed;
    dev->scsi_dev_doFSA = _doFSA;
    dev->refid = refid;
    dev->id = id;
    dev->kind = 2;      // tape
    memset(&dev->tape, 0, sizeof(dev->tape));
    dev->tape.fd = -1;
    dev->tape.buffer = (BYTE *)malloc(TAPE_BUF_SIZE);
    if (dev->tape.buffer == NULL) {
        fprintf(stderr, "[TP]  can't allocate the data buffer\n");
        dev->id = -1;                                           // not plugged
        return;
    }
    memset(dev->tape.buffer, 0, TAPE_BUF_SIZE);
    dev->tape.block_len = TAPE_BLOCK_LEN;
    dev->tape.density = TAPE_DENSITY_DEFAULT;
    tape_default_pages(&dev->tape);
    fprintf(stderr, "[TP] plug dev %d at ref %d\n", id, refid);
    LOG_DEV("plug tape dev %d at ref %d\n", id, refid);
    device_reset(dev);
}

//
// load and eject the tape
//

// the image file is opened (read/write, or read only : the tape is then write protected) and kept open
bool scsi_tape_load(SCSI_TAPE *t, const char *filename, bool read_only) {
    int fd = -1;
    bool wp = read_only;
    struct stat st;

    if (t->loaded)
        scsi_tape_eject(t);
    char xname[1024];
    const char *path = expandPathOr(filename, xname);
    if (!read_only) {
        fd = open(path, O_RDWR | O_CREAT, 0666);            // a new file is an empty tape
        if (fd < 0)
            wp = true;                                          // can't write the file : write protected tape
    }
    if (fd < 0)
        fd = open(path, O_RDONLY);
    if (fd < 0) {
        fprintf(stderr, "[TP]  can't open file %s (%s)\n", filename, strerror(errno));
        return false;
    }
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
        fprintf(stderr, "[TP]  %s is not a regular file\n", filename);
        close(fd);
        return false;
    }
    t->fd = fd;
    t->write_protect = wp;
    strncpy(t->name, filename, sizeof(t->name) - 1);
    t->name[sizeof(t->name) - 1] = 0;
    t->size = (long long)st.st_size;
    tape_rewind(t);
    t->loaded = true;
    t->op = TOP_NONE;
#if TAPE_UNIT_ATTENTION
    t->unit_attention = TAPE_UA_MEDIUM;
#endif
    fprintf(stderr, "[TP] loaded %s, %lld bytes%s\n", t->name, t->size, wp ? ", write protected" : "");
    return true;
}

// the image keeps the data until the end of the data : the file is truncated there, then closed
bool scsi_tape_eject(SCSI_TAPE *t) {
    bool ok = true;
    if (!t->loaded)
        return true;
    if (!t->write_protect && ftruncate(t->fd, (off_t)t->size) != 0) {
        fprintf(stderr, "[TP]  can't truncate %s (%s)\n", t->name, strerror(errno));
        ok = false;
    }
    close(t->fd);
    t->fd = -1;
    t->loaded = false;
    t->write_protect = false;
    t->name[0] = 0;
    t->size = 0;
    tape_rewind(t);
    return ok;
}
