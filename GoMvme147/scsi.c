//
//  scsi.c
//  Mvme147
//
//  Created by Olivier De Smet on 24/10/2026. & Claude
//  based on the MAME model
//

#include "system.h"

#include <string.h>
#include <sys/stat.h>

// #define SCSI_DEBUG_INT

#ifdef SCSI_DEBUG
// SCSI_DBG traces are off until the first selection of this target (e.g. the hard disk
// at id 0), so that a long tape load before it does not flood stderr
#define SCSI_DEBUG_TARGET   0
static bool do_debug = false;
#define DEBUG_TIMER
#define DEBUG_SCSIPROTO
#define DEBUG_SCSI_PROTO
#endif

// SCSI Messages
// Here because some controllers interpret messages
enum {
    SM_COMMAND_COMPLETE              = 0x00,
    SM_EXTENDED_MESSAGE              = 0x01,
    SM_SAVE_DATA_POINTER             = 0x02,
    SM_RESTORE_POINTERS              = 0x03,
    SM_DISCONNECT                    = 0x04,
    SM_INITIATOR_DETECTED_ERROR      = 0x05,
    SM_ABORT                         = 0x06,
    SM_MESSAGE_REJECT                = 0x07,
    SM_NO_OPERATION                  = 0x08,
    SM_MESSAGE_PARITY_ERROR          = 0x09,
    SM_LINKED_COMMAND_COMPLETE       = 0x0a,
    SM_LINKED_COMMAND_COMPLETE_WITH_FLAG = 0x0b,
    SM_BUS_DEVICE_RESET              = 0x0c,
    SM_ABORT_TAG                     = 0x0d,
    SM_CLEAR_QUEUE                   = 0x0e,
    SM_INITIATE_RECOVERY             = 0x0f,
    SM_RELEASE_RECOVERY              = 0x10,
    SM_TERMINATE_IO_PROCESS          = 0x11,
    SM_SIMPLE_QUEUE_TAG              = 0x20,
    SM_HEAD_OF_QUEUE_TAG             = 0x21,
    SM_ORDERED_QUEUE_TAG             = 0x22,
    SM_IGNORE_WIDE_RESIDUE           = 0x23
};

enum register_addresses_e {
    OWN_ID               = 0x00, // Own ID Register                /CDB Size
    CONTROL              = 0x01, // Control Register
    TIMEOUT_PERIOD       = 0x02, // Timeout Period Register
    CDB_1                = 0x03, // Total Sectors Register         /CDB 1st
    CDB_2                = 0x04, // Total Headers Register         /CDB 2nd
    CDB_3                = 0x05, // Total Cylinders Register (MSB) /CDB 3rd
    CDB_4                = 0x06, // Total Cylinders Register (LSB) /CDB 4th
    CDB_5                = 0x07, // Logical Address (MSB)          /CDB 5th
    CDB_6                = 0x08, // Logical Address (2nd)          /CDB 6th
    CDB_7                = 0x09, // Logical Address (3rd)          /CDB 7th
    CDB_8                = 0x0a, // Logical Address (LSB)          /CDB 8th
    CDB_9                = 0x0b, // Sector Number Register         /CDB 9th
    CDB_10               = 0x0c, // Head Number Register           /CDB 10th
    CDB_11               = 0x0d, // Cylinder Number Register (MSB) /CDB 11th
    CDB_12               = 0x0e, // Cylinder Number Register (LSB) /CDB 12th
    TARGET_LUN           = 0x0f, // Target LUN Register
    COMMAND_PHASE        = 0x10, // Command Phase Register
    SYNCHRONOUS_TRANSFER = 0x11, // Synchronous Transfer Register
    TRANSFER_COUNT_MSB   = 0x12, // Transfer Count Register (MSB)
    TRANSFER_COUNT       = 0x13, // Transfer Count Register (2nd Byte)
    TRANSFER_COUNT_LSB   = 0x14, // Transfer Count Register (LSB)
    DESTINATION_ID       = 0x15, // Destination ID Register
    SOURCE_ID            = 0x16, // Source ID Register
    SCSI_STATUS          = 0x17, // SCSI Status Register
    COMMAND              = 0x18, // Command Register
    DATA                 = 0x19, // Data Register
    QUEUE_TAG            = 0x1a, // Queue Tag Register (33C93B only)
    INVALID_1B           = 0x1b,
    INVALID_1C           = 0x1c,
    INVALID_1D           = 0x1d,
    INVALID_1E           = 0x1e,
    AUXILIARY_STATUS     = 0x1f  // Auxiliary Status Register
};

const static char *regnames[] = {
    "OWN_ID",
    "CONTROL",
    "TIMEOUT_PERIOD",
    "CDB_1",
    "CDB_2",
    "CDB_3",
    "CDB_4",
    "CDB_5",
    "CDB_6",
    "CDB_7",
    "CDB_8",
    "CDB_9",
    "CDB_10",
    "CDB_11",
    "CDB_12",
    "TARGET_LUN",
    "COMMAND_PHASE",
    "SYNCHRONOUS_TRANSFER",
    "TRANSFER_COUNT_MSB",
    "TRANSFER_COUNT",
    "TRANSFER_COUNT_LSB",
    "DESTINATION_ID",
    "SOURCE_ID",
    "SCSI_STATUS",
    "COMMAND",
    "DATA",
    "QUEUE_TAG",
    "INVALID_1B",
    "INVALID_1C",
    "INVALID_1D",
    "INVALID_1E",
    "AUXILIARY_STATUS",
};

// Own ID Register (0x00) fields and values
enum own_id_e {
    // Reset Command
    OWN_ID_SCSI_ID  = 0x07, // SCSI ID Bits
    OWN_ID_EAF      = 0x08, // Enable Advanced Features (33C93A and 33C93B only)
    OWN_ID_EHP      = 0x10, // Enable Host Parity (33C93A and 33C93B only)
    OWN_ID_RAF      = 0x20, // Really Advanced Features (33C93B only)
    OWN_ID_FS       = 0xc0, // Frequency Select (33C93A and 33C93B only)
    OWN_ID_FS_2     = 0x00, //   8-10MHz  -> clock divisor = 2
    OWN_ID_FS_3     = 0x40, //   12-15MHz -> clock divisor = 3
    OWN_ID_FS_4     = 0x80, //   16-20MHz -> clock divisor = 4

    // For other commands (when Advanced Features are enabled)
    OWN_ID_CDB_SIZE = 0x0f  // SCSI CDB Size
};

// Control Register (0x01) fields and values
enum control_e {
    CONTROL_HSP       = 0x01, // Halt on SCSI Parity Error
    CONTROL_HA        = 0x02, // Halt on Attention
    CONTROL_IDI       = 0x04, // Intermediate Disconnect (33C93A and 33C93B only)
    CONTROL_EDI       = 0x08, // Ending Disconnect Interrupt (33C93A and 33C93B only)
    CONTROL_HHP       = 0x10, // Halt on Host Parity Error (33C93A and 33C93B only)
    CONTROL_DM        = 0xe0, // DMA Mode Select
    CONTROL_DM_POLLED = 0x00, //   Polled I/O Mode or no DMA enabled
    CONTROL_DM_BURST  = 0x20, //   Burst Mode or demand-mode DMA (33C93A and 33C93B only)
    CONTROL_DM_BUS    = 0x40, //   WD-Bus Mode or Direct Buffer Access (DBA) mode
    CONTROL_DM_DMA    = 0x80, //   DMA MOOE or Single-byte DMA
};

// Target LUN Register (0x0f) fields and values
enum target_lun_e {
    TARGET_LUN_TL  = 0x07, // Target LUN
    TARGET_LUN_TRN = 0x20, // Target Routine Number
    TARGET_LUN_DOK = 0x40, // Disconnects OK
    TARGET_LUN_TLV = 0x80, // Target LUN Valid
};

// Command Phase Register (0x10) fields and values
enum command_phase_e {
    COMMAND_PHASE_ZERO                     = 0x00,
    COMMAND_PHASE_SELECTED                 = 0x10,
    COMMAND_PHASE_IDENTIFY_MESSAGE         = 0x20,
    COMMAND_PHASE_TAG_MESSAGE              = 0x21,
    COMMAND_PHASE_QUEUE_TAG                = 0x22,
    COMMAND_PHASE_CP_BYTES_0               = 0x30,
    COMMAND_PHASE_CP_BYTES_1               = 0x31,
    COMMAND_PHASE_CP_BYTES_2               = 0x32,
    COMMAND_PHASE_CP_BYTES_3               = 0x33,
    COMMAND_PHASE_CP_BYTES_4               = 0x34,
    COMMAND_PHASE_CP_BYTES_5               = 0x35,
    COMMAND_PHASE_CP_BYTES_6               = 0x36,
    COMMAND_PHASE_CP_BYTES_7               = 0x37,
    COMMAND_PHASE_CP_BYTES_8               = 0x38,
    COMMAND_PHASE_CP_BYTES_9               = 0x39,
    COMMAND_PHASE_CP_BYTES_A               = 0x3a,
    COMMAND_PHASE_CP_BYTES_B               = 0x3b,
    COMMAND_PHASE_CP_BYTES_C               = 0x3c,
    COMMAND_PHASE_SAVE_DATA_POINTER        = 0x41,
    COMMAND_PHASE_DISCONNECT_MESSAGE       = 0x42,
    COMMAND_PHASE_DISCONNECTED             = 0x43,
    COMMAND_PHASE_RESELECTED               = 0x44,
    COMMAND_PHASE_IDENTIFY_MATCH           = 0x45,
    COMMAND_PHASE_TRANSFER_COUNT           = 0x46,
    COMMAND_PHASE_RECEIVE_STATUS           = 0x47,
    COMMAND_PHASE_STATUS_RECEIVED          = 0x50,
    COMMAND_PHASE_COMMAND_COMPLETE         = 0x60,
    COMMAND_PHASE_LINKED_COMMAND_COMPLETE  = 0x61,
    COMMAND_PHASE_TARGET_LUN               = 0x70,
    COMMAND_PHASE_SIMPLE_QUEUE_TAG_MESSAGE = 0x71,
};

// Destination ID Register (0x15) fields and values
enum destination_id_e {
    DESTINATION_ID_DI     = 0x07, // Destination ID
    DESTINATION_ID_TG     = 0x18, // Tag Message
    DESTINATION_ID_TG_NM  = 0x00, //   No Message
    DESTINATION_ID_TG_SQT = 0x08, //   Simple Queue Tag
    DESTINATION_ID_TG_HQT = 0x10, //   Head of Queue Tag
    DESTINATION_ID_TG_OQT = 0x18, //   Ordered Queue Tag
    DESTINATION_ID_DF     = 0x20, // Disable Feature
    DESTINATION_ID_DPD    = 0x40, // Data Phase Direction
    DESTINATION_ID_SCC    = 0x80, // Select Command Chain
};

// Source ID Register (0x16) fields and values
enum source_id_e {
    SOURCE_ID_SI  = 0x07, // Source ID
    SOURCE_ID_SIV = 0x08, // Source ID Valid
    SOURCE_ID_DSP = 0x20, // Disable Select Parity
    SOURCE_ID_ES  = 0x40, // Enable Selection
    SOURCE_ID_ER  = 0x80, // Enable Reselection
};

// SCSI Status Register (0x17) fields and values
enum scsi_status_e {
    SCSI_STATUS_RESET                                 = 0x00,
    SCSI_STATUS_RESET_EAF                             = 0x01,

    SCSI_STATUS_RESELECT_SUCCESS                      = 0x10,
    SCSI_STATUS_SELECT_SUCCESS                        = 0x11,
    SCSI_STATUS_COMMAND_SUCCESS                       = 0x13,
    SCSI_STATUS_COMMAND_ATN_SUCCESS                   = 0x14,
    SCSI_STATUS_TRANSLATE_SUCCESS                     = 0x15,
    SCSI_STATUS_SELECT_TRANSFER_SUCCESS               = 0x16,
    SCSI_STATUS_TRANSFER_SUCCESS                      = 0x18,

    SCSI_STATUS_TRANSFER_INFO_MSG_IN                  = 0x20,
    SCSI_STATUS_SAVE_DATA_POINTERS                    = 0x21,
    SCSI_STATUS_SELECTION_ABORTED                     = 0x22,
    SCSI_STATUS_RECEIVE_SEND_ABORTED                  = 0x23,
    SCSI_STATUS_RECEIVE_SEND_ABORTED_ATN              = 0x24,
    SCSI_STATUS_ABORT_DURING_SELECTION                = 0x25,
    SCSI_STATUS_RESELECTED_DURING_SELECT_AND_TRANSFER = 0x27,
    SCSI_STATUS_TRANSFER_ABORTED                      = 0x28,

    SCSI_STATUS_INVALID_COMMAND                       = 0x40,
    SCSI_STATUS_UNEXPECTED_DISCONNECT                 = 0x41,
    SCSI_STATUS_SELECTION_TIMEOUT                     = 0x42,
    SCSI_STATUS_PARITY_ERROR                          = 0x43,
    SCSI_STATUS_PARITY_ERROR_ATN                      = 0x44,
    SCSI_STATUS_LOGICAL_ADDRESS_TOO_LARGE             = 0x45,
    SCSI_STATUS_RESELECTION_MISMATCH                  = 0x46,
    SCSI_STATUS_INCORRECT_STATUS_BYTE                 = 0x47,
    SCSI_STATUS_UNEXPECTED_PHASE                      = 0x48,

    SCSI_STATUS_RESELECTED                            = 0x80,
    SCSI_STATUS_RESELECTED_EAF                        = 0x81,
    SCSI_STATUS_SELECTED                              = 0x82,
    SCSI_STATUS_SELECTED_ATN                          = 0x83,
    SCSI_STATUS_ATN                                   = 0x84,
    SCSI_STATUS_DISCONNECT                            = 0x85,
    SCSI_STATUS_NEED_COMMAND_SIZE                     = 0x87,
    SCSI_STATUS_REQ                                   = 0x88
};

// Command Register (0x18) fields and values
enum command_e {
    COMMAND_CC                              = 0x7f,
    COMMAND_CC_RESET                        = 0x00,
    COMMAND_CC_ABORT                        = 0x01,
    COMMAND_CC_ASSERT_ATN                   = 0x02,
    COMMAND_CC_NEGATE_ACK                   = 0x03,
    COMMAND_CC_DISCONNECT                   = 0x04,
    COMMAND_CC_RESELECT                     = 0x05,
    COMMAND_CC_SELECT_ATN                   = 0x06,
    COMMAND_CC_SELECT                       = 0x07,
    COMMAND_CC_SELECT_ATN_TRANSFER          = 0x08,
    COMMAND_CC_SELECT_TRANSFER              = 0x09,
    COMMAND_CC_RESELECT_RECEIVE_DATA        = 0x0a,
    COMMAND_CC_RESELECT_SEND_DATA           = 0x0b,
    COMMAND_CC_WAIT_SELECT_RECEIVE_DATA     = 0x0c,
    COMMAND_CC_SEND_STATUS_COMMAND_COMPLETE = 0x0d,
    COMMAND_CC_SEND_DISCONNECT_MESSAGE      = 0x0e,
    COMMAND_CC_SET_IDI                      = 0x0f,
    COMMAND_CC_RECEIVE_COMMAND              = 0x10,
    COMMAND_CC_RECEIVE_DATA                 = 0x11,
    COMMAND_CC_RECEIVE_MESSAGE_OUT          = 0x12,
    COMMAND_CC_RECEIVE_UNSPECIFIED_INFO_OUT = 0x13,
    COMMAND_CC_SEND_STATUS                  = 0x14,
    COMMAND_CC_SEND_DATA                    = 0x15,
    COMMAND_CC_SEND_MESSAGE_IN              = 0x16,
    COMMAND_CC_SEND_UNSPECIFIED_INFO_IN     = 0x17,
    COMMAND_CC_TRANSLATE_ADDRESS            = 0x18,
    COMMAND_CC_TRANSFER_PAD                 = 0x19,
    COMMAND_CC_TRANSFER_INFO                = 0x20,
    COMMAND_SBT                             = 0x80,
};

// Auxiliary Status Register (0x1f) fields and values
enum auxiliary_status_e {
    AUXILIARY_STATUS_DBR = 0x01, // Data Buffer Ready
    AUXILIARY_STATUS_PE  = 0x02, // Parity Error
    AUXILIARY_STATUS_FFE = 0x04, // FIFO Full/Empty (33C93B only)
    AUXILIARY_STATUS_CIP = 0x10, // Command In Progress (33C93B only)
    AUXILIARY_STATUS_BSY = 0x20, // Busy
    AUXILIARY_STATUS_LCI = 0x40, // Last Command Ignored
    AUXILIARY_STATUS_INT = 0x80  // Interrupt Pending
};

// SCSI bus connection states (modes)
enum {
    MODE_D, // Disconnected
    MODE_T, // Target
    MODE_I  // Initiator
};

enum {
    IDLE = 1,
    FINISHED,

    // Disconnected state commands
    DISC_SEL_ARBITRATION,

    // Initiator commands
    INIT_MSG_WAIT_REQ,
    INIT_XFR,
    INIT_XFR_SEND_PAD_WAIT_REQ,
    INIT_XFR_SEND_PAD,
    INIT_XFR_RECV_PAD_WAIT_REQ,
    INIT_XFR_RECV_PAD,
    INIT_XFR_RECV_BYTE_ACK,
    INIT_XFR_RECV_BYTE_NACK,
    INIT_XFR_FUNCTION_COMPLETE,
    INIT_XFR_BUS_COMPLETE,
    INIT_XFR_WAIT_REQ,
    INIT_CPT_RECV_BYTE_ACK,
    INIT_CPT_RECV_WAIT_REQ,
    INIT_CPT_RECV_BYTE_NACK
};

const char *const state_names[] = {
    "-",
    "IDLE",
    "FINISHED",
    "DISC_SEL_ARBITRATION",
    "INIT_MSG_WAIT_REQ",
    "INIT_XFR",
    "INIT_XFR_SEND_PAD_WAIT_REQ",
    "INIT_XFR_SEND_PAD",
    "INIT_XFR_RECV_PAD_WAIT_REQ",
    "INIT_XFR_RECV_PAD",
    "INIT_XFR_RECV_BYTE_ACK",
    "INIT_XFR_RECV_BYTE_NACK",
    "INIT_XFR_FUNCTION_COMPLETE",
    "INIT_XFR_BUS_COMPLETE",
    "INIT_XFR_WAIT_REQ",
    "INIT_CPT_RECV_BYTE_ACK",
    "INIT_CPT_RECV_WAIT_REQ",
    "INIT_CPT_RECV_BYTE_NACK",
};

enum {
    // Arbitration
    ARB_WAIT_BUS_FREE = 1,
    ARB_CHECK_FREE,
    ARB_EXAMINE_BUS,
    ARB_ASSERT_SEL,
    ARB_SET_DEST,
    ARB_RELEASE_BUSY,
    ARB_TIMEOUT_BUSY,
    ARB_TIMEOUT_ABORT,
    ARB_DESKEW_WAIT,

    // Send/receive byte
    SEND_WAIT_SETTLE,
    SEND_WAIT_REQ_0,
    RECV_WAIT_REQ_1,
    RECV_WAIT_SETTLE,
    RECV_WAIT_REQ_0
};

const char *const substate_names[] = {
    "-",
    "ARB_WAIT_BUS_FREE",
    "ARB_CHECK_FREE",
    "ARB_EXAMINE_BUS",
    "ARB_ASSERT_SEL",
    "ARB_SET_DEST",
    "ARB_RELEASE_BUSY",
    "ARB_TIMEOUT_BUSY",
    "ARB_TIMEOUT_ABORT",
    "ARB_DESKEW_WAIT",
    "SEND_WAIT_SETTLE",
    "SEND_WAIT_REQ_0",
    "RECV_WAIT_REQ_1",
    "RECV_WAIT_SETTLE",
    "RECV_WAIT_REQ_0",
};

enum {
    STATE_MASK = 0x00ff,
    SUB_SHIFT  = 8,
    SUB_MASK   = 0xff00
};

static const char * select_strings[4] = {
    "Select-w/Atn",
    "Select",
    "Select-w/Atn-and-Transfer",
    "Select-and-Transfer"
};

#define NUM_REGS 0x20
#define REGS_MASK 0x1F
#define DATA_FIFO_SIZE 12
#define IRQ_FIFO_SIZE SCSI_IRQ_FIFO_SIZE

// Sequencer tuning (timer ticks, see Scsi_DoTimer)
#define SCSI_SELECT_TIMEOUT_MIN  1000           // minimum selection timeout
#define SCSI_SELECT_TIMEOUT_UNIT 1000           // ticks per unit of the Timeout Period register
#define SCSI_ABORT_WAIT          100            // wait for BSY after the selection timeout
#define SCSI_MAX_STEP_DEPTH      256            // bound for re-entrant step() calls

static SCSI *card = NULL;
// static SCSI_REGS *scsi = NULL;
static SCSI_BUS *bus = NULL;


static void step(bool timeout);

//
// bus functions
//

static void bus_regen_data(void) {
    bus->data = 0;
    for(int i=0; i < bus->dev_count; i++)
        bus->data |= bus->dev[i].data;
#ifdef DEBUG_SCSIPROTO
    SCSI_DBG(" SCSI data regen %04X\n", bus->data);
#endif
}

static void bus_regen_ctrl(BYTE refid) {
    static char const *const phase[8] = {
        "dout", "din ", "cmd ", "stat", "4   ", "5   ", "mout", "min "
    };

    WORD octrl = bus->ctrl;
    bus->ctrl = 0;
    for (int i=0; i < bus->dev_count; i++)
        bus->ctrl |= bus->dev[i].ctrl;
#ifdef DEBUG_SCSI_PROTO
    SCSI_DBG(" WDC %c%c%c%c%c%c%c%c%c %s %04x\n",
                bus->ctrl & S_RST ? 'R' : '.',
                bus->ctrl & S_ATN ? 'A' : '.',
                bus->ctrl & S_ACK ? 'K' : '.',
                bus->ctrl & S_REQ ? 'Q' : '.',
                bus->ctrl & S_SEL ? 'S' : '.',
                bus->ctrl & S_BSY ? 'B' : '.',
                bus->ctrl & S_MSG ? 'M' : '.',
                bus->ctrl & S_CTL ? 'C' : '.',
                bus->ctrl & S_INP ? 'I' : '.',
                phase[bus->ctrl & 7],
                bus->data);
    for(int i=0; i < bus->dev_count; i++)
        if(bus->dev[i].ctrl) {
            SCSI_DBG("  dev%d=%s%s%s%s%s%s%s%s%s %s\n", bus->dev[i].id,
                        bus->dev[i].ctrl & S_RST ? "R" : "",
                        bus->dev[i].ctrl & S_ATN ? "A" : "",
                        bus->dev[i].ctrl & S_ACK ? "K" : "",
                        bus->dev[i].ctrl & S_REQ ? "Q" : "",
                        bus->dev[i].ctrl & S_MSG ? "M" : "",
                        bus->dev[i].ctrl & S_INP ? "I" : "",
                        bus->dev[i].ctrl & S_CTL ? "C" : "",
                        bus->dev[i].ctrl & S_SEL ? "S" : "",
                        bus->dev[i].ctrl & S_BSY ? "B" : "",
                    (i != refid && (bus->dev[i].wait_ctrl & octrl)) ? "wake" : "");
        }
#endif

    octrl = octrl ^ bus->ctrl;      // changed signals
    if (octrl) {
        for (int i = 0; i < bus->dev_count; i++) {
            if (i != refid && (bus->dev[i].wait_ctrl & octrl)) {    // waiting for signals ?
                bus->dev[i].scsi_ctrl_changed(&bus->dev[i]);
            }
        }
    }
}

void bus_scsi_ctrl_write(BYTE refid, WORD lines, WORD mask) {
#ifdef DEBUG_SCSI_PROTO
    SCSI_DBG("  SCSI%d control <> %04X %04X\n", bus->dev[refid].id, lines, mask);
#endif
    WORD c = bus->dev[refid].ctrl;
    bus->dev[refid].ctrl = (c & ~mask) | (lines & mask);
    bus_regen_ctrl(refid);
}

void bus_scsi_ctrl_wait(BYTE refid, WORD lines, WORD mask) {
#ifdef DEBUG_SCSI_PROTO
    SCSI_DBG("  SCSI%d control <> %04X %04X\n", bus->dev[refid].id, lines, mask);
#endif
    WORD w = bus->dev[refid].wait_ctrl;
    bus->dev[refid].wait_ctrl = (w & ~mask) | (lines & mask);
}

WORD bus_scsi_ctrl_read(void) {
#ifdef DEBUG_SCSI_PROTO
    SCSI_DBG("  SCSI control : %04X\n", bus->ctrl);
#endif
    return bus->ctrl;
}

void bus_scsi_data_write(BYTE refid, WORD lines) {
#ifdef DEBUG_SCSI_PROTO
    SCSI_DBG("  SCSI%d data <- %04X\n", bus->dev[refid].id, lines);
#endif
    bus->dev[refid].data = lines;
    bus_regen_data();
}
WORD bus_scsi_data_read(void) {
#ifdef DEBUG_SCSI_PROTO
    SCSI_DBG("  SCSI data -> %04X\n", bus->data);
#endif
    return bus->data;
}

//-------------------------------------------------
//  scsi_ctrl_changed - smart comment
//-------------------------------------------------
static void scsi_ctrl_changed(SCSI_DEV *dev) {
    const uint32_t ctrl = bus_scsi_ctrl_read();
    if (ctrl & S_RST) {
        SCSI_DBG("scsi bus reset\n");
        // FIXME - Do something...
        return;
    }
    step(false);
}

//-------------------------------------------------
//  load_transfer_count
//-------------------------------------------------
// Transfer Info / Send / Receive: a zero count disables the counter and exactly
// one byte is transferred.  Select-and-Transfer: a zero count means that no
// data phase is expected (datasheet 7.6.1).
static void load_transfer_count(bool sat) {
    if (card->regs[COMMAND] & COMMAND_SBT) {
        card->transfer_count = 1;
    } else {
        card->transfer_count = (
            ((uint32_t)(card->regs[TRANSFER_COUNT_MSB]) << 16) |
            ((uint32_t)(card->regs[TRANSFER_COUNT])     <<  8) |
            ((uint32_t)(card->regs[TRANSFER_COUNT_LSB]) <<  0)
        );
        if (card->transfer_count == 0 && !sat) {
            card->transfer_count = 1;
        }
    }
    SCSI_DBG("SCSI: Transfer Count %d bytes\n", card->transfer_count);
}
//-------------------------------------------------
//  store_transfer_count - keep the host visible register equal to the
//  remaining count (datasheet 6.2.16: after an interrupted transfer the
//  register holds the number of bytes NOT transferred, zero on success).
//-------------------------------------------------
static void store_transfer_count(void) {
    card->regs[TRANSFER_COUNT_MSB] = (card->transfer_count >> 16) & 0xff;
    card->regs[TRANSFER_COUNT]     = (card->transfer_count >>  8) & 0xff;
    card->regs[TRANSFER_COUNT_LSB] = (card->transfer_count >>  0) & 0xff;
}


//-------------------------------------------------
//  decrement_transfer_count
//-------------------------------------------------

static bool decrement_transfer_count(void) {
    if (card->transfer_count == 0) {
        return true;
    }
    --card->transfer_count;
    store_transfer_count();
    return card->transfer_count == 0;
}

//
// data fifo
//
//-------------------------------------------------
//  data_fifo_empty
//-------------------------------------------------
static bool data_fifo_empty(void) {
    return card->data_fifo_size <= 0;
}
//-------------------------------------------------
//  data_fifo_full
//-------------------------------------------------
static bool data_fifo_full(void ) {
    return card->data_fifo_size >= DATA_FIFO_SIZE;
}
//-------------------------------------------------
//  data_fifo_pop
//-------------------------------------------------
static uint8_t data_fifo_pop(void) {
    if (data_fifo_empty()) {
        SCSI_DBG("%s: Data FIFO underflow.\n", "SCSI");
        return 0xFF;
    }
    --card->data_fifo_size;
    uint8_t ret = card->data_fifo[card->data_fifo_pos];
    card->data_fifo_pos = (card->data_fifo_pos + 1) % DATA_FIFO_SIZE;
    return ret;
}
//-------------------------------------------------
//  data_fifo_push
//-------------------------------------------------
static void data_fifo_push(const uint8_t data) {
    if (data_fifo_full()) {
        SCSI_DBG("%s: Data FIFO overflow.\n", "SCSI");
        return;
    }
    card->data_fifo[(card->data_fifo_pos + card->data_fifo_size) % DATA_FIFO_SIZE] = data;
    ++card->data_fifo_size;
}
//-------------------------------------------------
//  data_fifo_reset
//-------------------------------------------------

static void data_fifo_reset(void) {
    memset(card->data_fifo, 0, sizeof(card->data_fifo));
    card->data_fifo_pos = 0;
    card->data_fifo_size = 0;
}
//
// irq fifo
//
//-------------------------------------------------
//  irq_fifo_empty
//-------------------------------------------------
static bool irq_fifo_empty(void) {
    return card->irq_fifo_size <= 0;
}
//-------------------------------------------------
//  irq_fifo_full
//-------------------------------------------------
static bool irq_fifo_full(void) {
    bool res = card->irq_fifo_size >= IRQ_FIFO_SIZE;
    if (res) {
        SCSI_DBG("%s: IRQ FIFO overflow.\n", "SCSI");
    }
    return res;
}
//-------------------------------------------------
//  irq_fifo_pop
//-------------------------------------------------
static uint8_t irq_fifo_pop(void) {
    if (irq_fifo_empty()) {
        fprintf(stderr, "%s: IRQ FIFO underflow.\n", "SCSI");
        return 0xFF;
    }
    --card->irq_fifo_size;
    uint8_t ret = card->irq_fifo[card->irq_fifo_pos];
    card->irq_fifo_pos = (card->irq_fifo_pos + 1) % IRQ_FIFO_SIZE;
    return ret;
}
//-------------------------------------------------
//  irq_fifo_push
//-------------------------------------------------
static void irq_fifo_push(const uint8_t status) {
    // Kind of hacky, but don't push duplicate interrupt statuses.
    if (card->irq_fifo_size &&
        card->irq_fifo[(card->irq_fifo_pos + card->irq_fifo_size - 1) % IRQ_FIFO_SIZE] == status) {
        return;
    }
    if (irq_fifo_full()) {
        SCSI_DBG("%s: IRQ FIFO overflow.\n", "SCSI");
        return;
    }
    card->irq_fifo[(card->irq_fifo_pos + card->irq_fifo_size) % IRQ_FIFO_SIZE] = status;
    ++card->irq_fifo_size;
}
//-------------------------------------------------
//  irq_fifo_reset
//-------------------------------------------------
static void irq_fifo_reset(void) {
    memset(card->irq_fifo, 0, sizeof(card->irq_fifo));
    card->irq_fifo_pos = 0;
    card->irq_fifo_size = 0;
}

//-------------------------------------------------
//  set_scsi_state - change SCSI state
//-------------------------------------------------
static void set_scsi_state(uint16_t state) {
    SCSI_DBG("SCSI: state change: %s.%s to %s.%s\n",
            state_names[card->scsi_state & STATE_MASK], substate_names[card->scsi_state >> SUB_SHIFT],
            state_names[state & STATE_MASK], substate_names[state >> SUB_SHIFT]);
    card->scsi_state = state;
}

//-------------------------------------------------
//  set_scsi_state_sub - change SCSI sub-state
//-------------------------------------------------

static void set_scsi_state_sub(uint8_t sub) {
    set_scsi_state((card->scsi_state & STATE_MASK) | ((uint16_t)(sub) << SUB_SHIFT));
}
//-------------------------------------------------
//  send_byte
//-------------------------------------------------
uint32_t send_byte(const uint32_t value, const uint32_t mask) {
    set_scsi_state_sub(SEND_WAIT_SETTLE);
    bus_scsi_ctrl_wait(card->refid, S_REQ, S_REQ);
    bus_scsi_data_write(card->refid, data_fifo_pop());
    bus_scsi_ctrl_write(card->refid, S_ACK | value, S_ACK | mask);
    return 1;
}

// Polled Select-and-Transfer: the host takes each data-in byte from the Data
// register (DBR) before the chip acknowledges the next REQ (next data byte, or
// the status / message bytes that follow), so the chip never runs ahead of the
// host and the ending interrupt comes after the last byte is read.
// (With a 12-byte look-ahead the transfer could end, with 0x16 pending, before
// a slow polling loop had read the data: the OS-9 RomBug hs booter then read
// only the first byte of READ CAPACITY.)
static bool polled_sat_data_in(void) {
    const uint8_t cc = (card->regs[COMMAND] & COMMAND_CC);
    return (cc == COMMAND_CC_SELECT_TRANSFER || cc == COMMAND_CC_SELECT_ATN_TRANSFER) &&
           (card->regs[CONTROL] & CONTROL_DM) == CONTROL_DM_POLLED;
}

//-------------------------------------------------
//  Interrupt handling
//-------------------------------------------------
// The SCSI Status register is frozen while INT is pending: the next queued
// status is presented only after the host has read the current one.
static void irq_clear(void) {
    if (card->regs[AUXILIARY_STATUS] & AUXILIARY_STATUS_INT) {
        card->regs[AUXILIARY_STATUS] &= ~AUXILIARY_STATUS_INT;
        SCSI_DBG("SCSI: Clearing IRQ\n");
    }
    card->irq_state = false;
    Io_Int(IO_INT_SCSI, false);
}

// Interrupts that the chip does not generate (datasheet 6.2.4, 7.4.x, 7.6.1)
static bool irq_suppressed(const uint8_t status) {
    const uint8_t cc = (card->regs[COMMAND] & COMMAND_CC);
    if (cc == COMMAND_CC_SELECT_TRANSFER || cc == COMMAND_CC_SELECT_ATN_TRANSFER) {
        switch (status) {
        // SCSI_STATUS_DISCONNECT: decided when queued (intermediate disconnect and IDI)
        case SCSI_STATUS_SELECT_TRANSFER_SUCCESS:
            return (card->regs[CONTROL] & CONTROL_EDI) && card->mode != MODE_D;
        }
    }
    return false;
}

//-------------------------------------------------
//  update_irq
//-------------------------------------------------
static void update_irq(void) {
    if (card->regs[AUXILIARY_STATUS] & AUXILIARY_STATUS_INT) {
        return;                                     // previous status not read yet
    }
    // A received byte still waiting in the Data register (polled I/O, DBR set):
    // the interrupt is only generated once the host has emptied the FIFO
    // (datasheet: the host must service DBR until the interrupt occurs).
    // 147Bug 2.43 tests INT before DBR and would otherwise never read the
    // status / message bytes; indir_reg_r() calls update_irq() again.
    if ((card->regs[AUXILIARY_STATUS] & AUXILIARY_STATUS_DBR) && !data_fifo_empty()) {
        return;
    }
    while (!irq_fifo_empty()) {
        const uint8_t status = irq_fifo_pop();
        if (irq_suppressed(status)) {
            SCSI_DBG("SCSI: Interrupt %02x suppressed\n", status);
//            fprintf(stderr, "SCSI: Interrupt %02x suppressed\n", status);
            continue;
        }
        card->regs[SCSI_STATUS] = status;
        card->regs[AUXILIARY_STATUS] |= AUXILIARY_STATUS_INT;
        card->irq_state = true;
        SCSI_DBG("SCSI: Asserting IRQ - SCSI Status (%02x)\n", status);
//        fprintf(stderr, "SCSI: Asserting IRQ - SCSI Status (%02x)\n", status);
        Io_Int(IO_INT_SCSI, true);
        return;
    }
}

// SCSI Status register has been read by the host
static void irq_acknowledge(void) {
    irq_clear();
    card->regs[AUXILIARY_STATUS] &= ~AUXILIARY_STATUS_LCI;
    update_irq();
}


//-------------------------------------------------
//  set_drq
//-------------------------------------------------
static void set_drq(void) {
    if (!card->drq_state) {
        SCSI_DBG("SCSI: Asserting DRQ\n");
        card->drq_state = true;
        Pcc_Dma_Drq(true);              //        m_drq_cb(ASSERT_LINE);
    }
}
//-------------------------------------------------
//  clear_drq
//-------------------------------------------------
static void clear_drq(void) {
    if (card->drq_state) {
        SCSI_DBG("SCSI: Clearing DRQ\n");
        card->drq_state = false;
        Pcc_Dma_Drq(false);             //        m_drq_cb(CLEAR_LINE);
    }
}

//
// device reset
//

void Scsi_Reset(void) {
    card->active = true;                // Scsi_DoTimer recomputes the state
    // This is a hardware reset.  Software reset is handled
    // under COMMAND_CC_RESET.
    bus_scsi_ctrl_write(card->refid, 0, S_ALL);
    bus_scsi_ctrl_wait(card->refid, S_SEL|S_BSY|S_RST, S_ALL);
    card->addr = 0;
    for (uint8_t reg = 0; reg < NUM_REGS; ++reg) {
        // FIXME - QUEUE_TAG is a valid register for 93B only
        card->regs[reg] = (QUEUE_TAG <= reg && reg <= INVALID_1E) ? 0xff : 0;
    }
    card->own_id = 0;
    card->command_length = 0;
    card->last_message = 0;
    set_scsi_state(IDLE);
    card->mode = MODE_D;
    card->xfr_phase = 0;
    card->transfer_count = 0;
    card->delay = 0;
    card->timeout = 0;
    card->req_seen = 0;
    data_fifo_reset();
    irq_fifo_reset();

    card->irq_state = false;
    Io_Int(IO_INT_SCSI, false);         //    card->irq_cb(CLEAR_LINE);
    card->drq_state = false;
    Pcc_Dma_Drq(false);                     //    card->drq_cb(CLEAR_LINE);
    // Hardware reset triggers a SCSI_STATUS_RESET interrupt.
    irq_fifo_push(SCSI_STATUS_RESET);
    update_irq();
}

void device_reset(void) {
    Scsi_Reset();
}

void Scsi_Start(void) {
    Scsi_Reset();
}

//-------------------------------------------------
//  delay
//-------------------------------------------------
static void delay(uint32_t cycles) {
    // FIXME - This should take Own ID Frequency Scale into account.
    card->delay = cycles;
    card->active = true;
    SCSI_DBG("SCSI: delay <- %d\n", cycles);
//    m_timer->adjust(clocks_to_attotime(cycles));
}
static void delay_cancel(void) {
    card->delay = 0;
}

// Selection timeout in timer ticks, from the Timeout Period register
static uint32_t select_timeout_ticks(void) {
    uint32_t t = (uint32_t)card->regs[TIMEOUT_PERIOD] * SCSI_SELECT_TIMEOUT_UNIT;
    return (t < SCSI_SELECT_TIMEOUT_MIN) ? SCSI_SELECT_TIMEOUT_MIN : t;
}


//-------------------------------------------------
//  set_command_length
//-------------------------------------------------
static void set_command_length(const uint8_t cc) {
    const bool eaf = ((card->regs[OWN_ID] & OWN_ID_EAF) != 0);
    uint8_t len = 0;
    if (eaf && (cc == COMMAND_CC_SELECT_TRANSFER || cc == COMMAND_CC_SELECT_ATN_TRANSFER)) {
        // Advanced mode: the host loaded the CDB size in the Own ID register
        len = card->own_id & OWN_ID_CDB_SIZE;
    }
    if (len == 0 || len > DATA_FIFO_SIZE) {
        // Normal mode: size given by the command group (datasheet 7.3.2)
        switch (card->regs[CDB_1] >> 5) {
        default:
        case 0: len = 6;  break;
        case 1: len = 10; break;
        case 5: len = 12; break;
        }
    }
    card->command_length = len;
    SCSI_DBG("SCSI: Command Length %d bytes\n", card->command_length);
}
/*
static bool set_command_length(const uint8_t cc) {
    const bool eaf = ((card->regs[OWN_ID] & OWN_ID_EAF) != 0);
    bool ret;
    if (eaf && (cc == COMMAND_CC_SELECT_TRANSFER || cc == COMMAND_CC_SELECT_ATN_TRANSFER)) {
        card->command_length &= OWN_ID_CDB_SIZE;
        ret = true;
    } else if (eaf && cc == COMMAND_CC_WAIT_SELECT_RECEIVE_DATA) {
        card->command_length = 6;
        card->regs[COMMAND_PHASE] = COMMAND_PHASE_CP_BYTES_1;
        irq_fifo_push(SCSI_STATUS_NEED_COMMAND_SIZE);
        update_irq();
        ret = false;
    } else {
        switch (card->regs[CDB_1] >> 5) {
        default:
        case 0: card->command_length = 6;  break;
        case 1: card->command_length = 10; break;
        case 5: card->command_length = 12; break;
        }
        ret = true;
    }
    fprintf(stderr, "SCSI: Command Length %d bytes\n", card->command_length);
    return ret;
} */

//-------------------------------------------------
//  get_msg_out
//-------------------------------------------------
static uint8_t get_msg_out(void){
    return 0x80 | ((card->regs[SOURCE_ID] & SOURCE_ID_ER) ? 0x40 : 0x00) | (card->regs[TARGET_LUN] & TARGET_LUN_TL);
}

static const char * phase_strings[8] = {
    "DATA_OUT",
    "DATA_IN",
    "COMMAND",
    "STATUS",
    "INVALID_4",
    "INVALID_5",
    "MSG_OUT",
    "MSG_IN",
};

static const char _hex[] = "0123456789ABCDEF";

//-------------------------------------------------
//  sat_load_cdb - queue the CDB for the Command phase of Select-and-Transfer
//-------------------------------------------------
static void sat_load_cdb(void) {
    card->regs[COMMAND_PHASE] = COMMAND_PHASE_CP_BYTES_0;
#ifdef SCSI_DEBUG
    char cmd[64];
    char *ptr = cmd;
    for (uint8_t i = 0; i < card->command_length; ++i) {
        const uint8_t command_byte = card->regs[CDB_1 + i];
        *ptr++ = ' ';
        *ptr++ = _hex[command_byte >> 4];
        *ptr++ = _hex[command_byte & 0xF];
    }
    *ptr = 0x00;
    SCSI_DBG("SCSI: Sending command:%s (%d)\n", cmd, card->transfer_count);
#endif
    for (uint8_t i = 0; i < card->command_length; ++i) {
        data_fifo_push(card->regs[CDB_1 + i]);
    }
}

static void step_run(bool timeout);

//-------------------------------------------------
//  step - advance the SCSI state machine
//-------------------------------------------------
static int step_depth = 0;

static void step(bool timeout) {
    if (step_depth >= SCSI_MAX_STEP_DEPTH) {
        SCSI_DBG("%s: step() recursion limit reached\n", "SCSI");
        return;
    }
    ++step_depth;
    step_run(timeout);
    --step_depth;
}

static void step_run(bool timeout) {
    const uint8_t cc = (card->regs[COMMAND] & COMMAND_CC);
    const bool sat = (cc == COMMAND_CC_SELECT_TRANSFER || cc == COMMAND_CC_SELECT_ATN_TRANSFER);

    const uint32_t ctrl = bus_scsi_ctrl_read();
    const uint32_t data = bus_scsi_data_read();
    (void)data;

    SCSI_DBG(
              "%s: step - PHASE:%s BSY:%x SEL:%x REQ:%x ACK:%x ATN:%x RST:%x DATA:%02x (%s.%s) %s\n",
              "SCSI",
              phase_strings[ctrl & S_PHASE_MASK],
              (ctrl & S_BSY) ? 1 : 0,
              (ctrl & S_SEL) ? 1 : 0,
              (ctrl & S_REQ) ? 1 : 0,
              (ctrl & S_ACK) ? 1 : 0,
              (ctrl & S_ATN) ? 1 : 0,
              (ctrl & S_RST) ? 1 : 0,
              data,
              state_names[card->scsi_state & STATE_MASK], substate_names[card->scsi_state >> SUB_SHIFT],
              (timeout) ? "timeout" : "change"
              );

    if (card->mode == MODE_I) {
        if (ctrl & S_BSY) {
            if (ctrl & S_REQ) {
                const uint8_t xfr_phase = (ctrl & S_PHASE_MASK);
                switch (card->scsi_state) {
                case DISC_SEL_ARBITRATION:
                case INIT_XFR:
                    // (re)sample the requested phase: REQ may arrive after the
                    // command was started (selection, Resume Select-and-Transfer)
                    card->xfr_phase = xfr_phase;
                    break;

                case INIT_XFR_WAIT_REQ:
                    break;

                case IDLE:
                    // REQ asserted while connected as initiator and no command
                    // is executing: "service required" interrupt (1MCI)
                    if (!card->req_seen) {
                        card->req_seen = 1;
                        card->xfr_phase = xfr_phase;
                        irq_fifo_push(SCSI_STATUS_REQ | xfr_phase);
                        update_irq();
                    }
                    break;

                default:
                    if (card->xfr_phase != xfr_phase) {
                        SCSI_DBG("%s: Unexpected phase change during state.\n", "SCSI");
                    }
                    break;
                }
            } else {
                card->req_seen = 0;
            }
        } else {
            SCSI_DBG("SCSI: Target disconnected\n");
            const uint16_t st = (card->scsi_state & STATE_MASK);
            const bool command_active = (st != IDLE && st != FINISHED);
            set_scsi_state(FINISHED);
            if (sat) {
                switch (card->regs[COMMAND_PHASE]) {
                case COMMAND_PHASE_DISCONNECT_MESSAGE:
                    // intermediate disconnect (Disconnect message before Command Complete):
                    // interrupt only when IDI is set
                    card->regs[COMMAND_PHASE] = COMMAND_PHASE_DISCONNECTED;
                    if (card->regs[CONTROL] & CONTROL_IDI)
                        irq_fifo_push(SCSI_STATUS_DISCONNECT);
                    break;

                case COMMAND_PHASE_COMMAND_COMPLETE:
                    // ending disconnect: EDI set -> the deferred 0x16 now; EDI clear -> 0x16
                    // was given at Command Complete and the bus free gives a 0x85 of its own,
                    // whatever IDI (the OS-9 RomBug hs booter, CONTROL = 0, waits for it)
                    irq_fifo_push((card->regs[CONTROL] & CONTROL_EDI) ?
                                  SCSI_STATUS_SELECT_TRANSFER_SUCCESS : SCSI_STATUS_DISCONNECT);
                    break;

                default:
                    SCSI_DBG("%s: Unexpected disconnect during Select-and-Transfer.\n", "SCSI");
                    irq_fifo_push(SCSI_STATUS_UNEXPECTED_DISCONNECT);
                    break;
                }
            } else {
                irq_fifo_push(command_active ? SCSI_STATUS_UNEXPECTED_DISCONNECT : SCSI_STATUS_DISCONNECT);
            }
            card->mode = MODE_D;
            card->req_seen = 0;
            bus_scsi_ctrl_write(card->refid, 0, S_ALL);
            bus_scsi_ctrl_wait(card->refid, S_SEL|S_BSY|S_RST, S_ALL);
        }
    }

    switch (card->scsi_state & SUB_MASK ? card->scsi_state & SUB_MASK : card->scsi_state & STATE_MASK) {
    case IDLE:
        break;

    case FINISHED:
        set_scsi_state(IDLE);
        card->regs[AUXILIARY_STATUS] &= ~(AUXILIARY_STATUS_CIP | AUXILIARY_STATUS_BSY);
        card->req_seen = (card->mode == MODE_I && (bus_scsi_ctrl_read() & S_REQ)) ? 1 : 0;
        update_irq();
        break;

    case ARB_WAIT_BUS_FREE << SUB_SHIFT:
        if (!(ctrl & (S_BSY | S_SEL))) {
            set_scsi_state_sub(ARB_CHECK_FREE);
            delay(1);
        }
        break;

    case ARB_CHECK_FREE << SUB_SHIFT:
        if (ctrl & (S_BSY | S_SEL)) {
            set_scsi_state_sub(ARB_WAIT_BUS_FREE);      // bus busy again: start over
            break;
        }
        if (timeout) {
            bus_scsi_data_write(card->refid, 1 << card->id);
            bus_scsi_ctrl_write(card->refid, S_BSY, S_BSY);
            set_scsi_state_sub(ARB_EXAMINE_BUS);
            delay(1);
        }
        break;

    case ARB_EXAMINE_BUS << SUB_SHIFT:
        if (timeout) {
            if (ctrl & S_SEL) {
                bus_scsi_ctrl_write(card->refid, 0, S_BSY);
                bus_scsi_data_write(card->refid, 0);
                set_scsi_state_sub(ARB_WAIT_BUS_FREE);
            } else {
                int win;
                for (win = 7; win >=0 && !(data & (1 << win)); win--);
                if (win == card->id) {
                    bus_scsi_ctrl_write(card->refid, S_SEL, S_SEL);
                    set_scsi_state_sub(ARB_ASSERT_SEL);
                    delay(1);
                } else {
                    bus_scsi_data_write(card->refid, 0);
                    bus_scsi_ctrl_write(card->refid, 0, S_ALL);
                    set_scsi_state_sub(ARB_WAIT_BUS_FREE);  // arbitration lost
                }
            }
        }
        break;

    case ARB_ASSERT_SEL << SUB_SHIFT:
        if (timeout) {
#ifdef SCSI_DEBUG
            if (!do_debug && (card->regs[DESTINATION_ID] & DESTINATION_ID_DI) == SCSI_DEBUG_TARGET) {
                do_debug = true;
                fprintf(stderr, "SCSI_DEBUG: first selection of target %d, traces on\n", SCSI_DEBUG_TARGET);
            }
#endif
            bus_scsi_data_write(card->refid, (1 << card->id) | (1 << (card->regs[DESTINATION_ID] & DESTINATION_ID_DI)));
            set_scsi_state_sub(ARB_SET_DEST);
            delay(1);
        }
        break;

    case ARB_SET_DEST << SUB_SHIFT:
        if (timeout) {
            bus_scsi_ctrl_write(card->refid, (cc == COMMAND_CC_SELECT_ATN || cc == COMMAND_CC_SELECT_ATN_TRANSFER) ? S_ATN : 0, S_ATN | S_BSY);
            set_scsi_state_sub(ARB_RELEASE_BUSY);
            delay(1);
        }
        break;

    case ARB_RELEASE_BUSY << SUB_SHIFT:
        if (timeout) {
            if (ctrl & S_BSY) {
                set_scsi_state_sub(ARB_DESKEW_WAIT);
                if (cc == COMMAND_CC_RESELECT) {
                    bus_scsi_ctrl_write(card->refid, S_BSY, S_BSY);
                }
                delay(1);
            } else {
                // wait for the target to answer: selection timeout
                set_scsi_state_sub(ARB_TIMEOUT_BUSY);
                delay(select_timeout_ticks());
            }
        }
        break;

    case ARB_DESKEW_WAIT << SUB_SHIFT:
        if (timeout) {
            bus_scsi_data_write(card->refid, 0);
            bus_scsi_ctrl_write(card->refid, 0, S_SEL);
            card->mode = (cc == COMMAND_CC_RESELECT) ? MODE_T : MODE_I;
            set_scsi_state_sub(0);
            step(true);
        }
        break;

    case ARB_TIMEOUT_BUSY << SUB_SHIFT:
        if (timeout) {
            bus_scsi_data_write(card->refid, 0);
            set_scsi_state_sub(ARB_TIMEOUT_ABORT);
            delay(SCSI_ABORT_WAIT);
        } else if (ctrl & S_BSY) {
            set_scsi_state_sub(ARB_DESKEW_WAIT);
            if (cc == COMMAND_CC_RESELECT) {
                bus_scsi_ctrl_write(card->refid, S_BSY, S_BSY);
            }
            delay(1);                                   // replaces the pending timeout
        }
        break;

    case ARB_TIMEOUT_ABORT << SUB_SHIFT:
        if (timeout) {
            if (ctrl & S_BSY) {
                set_scsi_state_sub(ARB_DESKEW_WAIT);
                if (cc == COMMAND_CC_RESELECT) {
                    bus_scsi_ctrl_write(card->refid, S_BSY, S_BSY);
                }
                delay(1);
            } else {
                bus_scsi_ctrl_write(card->refid, 0, S_ALL);
                bus_scsi_ctrl_wait(card->refid, S_SEL|S_BSY|S_RST, S_ALL);
                card->regs[AUXILIARY_STATUS] &= ~(AUXILIARY_STATUS_CIP | AUXILIARY_STATUS_BSY);
                card->mode = MODE_D;
                set_scsi_state(IDLE);
                irq_fifo_push(SCSI_STATUS_SELECTION_TIMEOUT);
                update_irq();
            }
        }
        break;

    case SEND_WAIT_SETTLE << SUB_SHIFT:
        if (timeout) {
            set_scsi_state_sub(SEND_WAIT_REQ_0);
            step(false);
        }
        break;

    case SEND_WAIT_REQ_0 << SUB_SHIFT:
        if (!(ctrl & S_REQ)) {
            // The phase just completed must be captured BEFORE negating ACK:
            // the target reacts synchronously and the nested step() already
            // moves card->xfr_phase on to the next phase.
            const uint8_t sent_phase = card->xfr_phase;
            set_scsi_state_sub(0);
            if (sat) {
                switch (sent_phase) {
                case S_PHASE_MSG_OUT:
                    card->regs[COMMAND_PHASE] = COMMAND_PHASE_IDENTIFY_MESSAGE;
                    break;
                case S_PHASE_COMMAND:
                    ++card->regs[COMMAND_PHASE];
                    break;
                }
            }
            bus_scsi_data_write(card->refid, 0);
            bus_scsi_ctrl_write(card->refid, 0, S_ACK);
            step(false);
        }
        break;

    case RECV_WAIT_REQ_1 << SUB_SHIFT:
        if (ctrl & S_REQ) {
            set_scsi_state_sub(RECV_WAIT_SETTLE);
            delay(1);
        }
        break;

    case RECV_WAIT_SETTLE << SUB_SHIFT:
        if (timeout) {
            if (sat) {
                switch (card->xfr_phase) {
                case S_PHASE_DATA_IN:
                    data_fifo_push(data);
                    if ((card->regs[CONTROL] & CONTROL_DM) != CONTROL_DM_POLLED) {
                        set_drq();
                    } else {
                        decrement_transfer_count();
                        card->regs[AUXILIARY_STATUS] |= AUXILIARY_STATUS_DBR;
                    }
                    break;

                case S_PHASE_STATUS:
                    card->regs[TARGET_LUN] = data;
                    card->regs[COMMAND_PHASE] = COMMAND_PHASE_STATUS_RECEIVED;
                    break;

                case S_PHASE_MSG_IN:
                    card->last_message = data;
                    break;

                default:
                    SCSI_DBG("%s: Unexpected phase in RECV_WAIT_SETTLE.\n", "SCSI");
                    break;
                }
            } else {
                data_fifo_push(data);
                if (card->xfr_phase == S_PHASE_DATA_IN && (card->regs[CONTROL] & CONTROL_DM) != CONTROL_DM_POLLED) {
                    set_drq();
                } else {
                    decrement_transfer_count();
                    card->regs[AUXILIARY_STATUS] |= AUXILIARY_STATUS_DBR;
                }
            }
            set_scsi_state_sub(RECV_WAIT_REQ_0);
            bus_scsi_ctrl_write(card->refid, S_ACK, S_ACK);
            step(false);
        }
        break;

    case RECV_WAIT_REQ_0 << SUB_SHIFT:
        if (!(ctrl & S_REQ)) {
            set_scsi_state_sub(0);
            step(false);
        }
        break;

    case DISC_SEL_ARBITRATION:
        bus_scsi_ctrl_wait(card->refid, S_REQ, S_REQ);
        if (cc == COMMAND_CC_SELECT || cc == COMMAND_CC_SELECT_ATN) {
            set_scsi_state(FINISHED);
            irq_fifo_push(SCSI_STATUS_SELECT_SUCCESS);
            if (ctrl & S_REQ) {
                irq_fifo_push(SCSI_STATUS_REQ | card->xfr_phase);
            }
        } else {
            if (cc == COMMAND_CC_SELECT_TRANSFER) {
                sat_load_cdb();                         // no message out phase
            } else {
                card->regs[COMMAND_PHASE] = COMMAND_PHASE_SELECTED;
            }
            set_scsi_state(INIT_XFR);
        }
        step(false);
        break;

    case INIT_XFR:
        if (ctrl & S_REQ) {
            switch (card->xfr_phase) {
            case S_PHASE_DATA_OUT:
                if ((card->regs[CONTROL] & CONTROL_DM) != CONTROL_DM_POLLED) {
                    if (!data_fifo_full() && card->transfer_count > 0)
                        set_drq();
                }
                if (!data_fifo_empty()) {
                    set_scsi_state(INIT_XFR_WAIT_REQ);
                    delay(send_byte(0, 0));
                } else if ((card->regs[CONTROL] & CONTROL_DM) == CONTROL_DM_POLLED) {
                    card->regs[AUXILIARY_STATUS] |= AUXILIARY_STATUS_DBR;
                } else {
                    delay(1);
                }
                break;

            case S_PHASE_COMMAND:
                if (sat && data_fifo_empty() && card->regs[COMMAND_PHASE] <= COMMAND_PHASE_CP_BYTES_0) {
                    sat_load_cdb();                     // Resume Select-and-Transfer
                }
                if (!data_fifo_empty()) {
                    uint32_t mask;
                    if (sat) {
                        mask = 0;
                    } else {
                        card->regs[AUXILIARY_STATUS] |= AUXILIARY_STATUS_DBR;
                        mask = (card->transfer_count == 0 && card->data_fifo_size == 1) ? S_ATN : 0;
                    }
                    set_scsi_state(INIT_XFR_WAIT_REQ);
                    delay(send_byte(0, mask));
                } else if (!sat) {
                    card->regs[AUXILIARY_STATUS] |= AUXILIARY_STATUS_DBR;
                }
                break;

            case S_PHASE_MSG_OUT:
                if (sat && data_fifo_empty()) {
                    data_fifo_push(get_msg_out());
                }
                if (!data_fifo_empty()) {
                    uint32_t mask;
                    if (sat) {
                        mask = S_ATN;
                    } else {
                        card->regs[AUXILIARY_STATUS] |= AUXILIARY_STATUS_DBR;
                        mask = (card->transfer_count == 0 && card->data_fifo_size == 1) ? S_ATN : 0;
                    }
                    set_scsi_state(INIT_XFR_WAIT_REQ);
                    delay(send_byte(0, mask));
                } else if (!sat) {
                    card->regs[AUXILIARY_STATUS] |= AUXILIARY_STATUS_DBR;
                }
                break;

            case S_PHASE_DATA_IN:
            case S_PHASE_STATUS:
            case S_PHASE_MSG_IN:
                if (polled_sat_data_in() ? data_fifo_empty() : !data_fifo_full()) {
                    if (card->drq_state) {
                        delay(1);                       // wait for the DMA to take the byte
                    } else {
                        if (sat && card->xfr_phase == S_PHASE_STATUS &&
                            card->regs[COMMAND_PHASE] == COMMAND_PHASE_TRANSFER_COUNT) {
                            card->regs[COMMAND_PHASE] = COMMAND_PHASE_RECEIVE_STATUS;   // resumed after data
                        }
                        bus_scsi_ctrl_wait(card->refid, S_REQ, S_REQ);
                        set_scsi_state((RECV_WAIT_REQ_1 << SUB_SHIFT) | INIT_XFR_RECV_BYTE_ACK);
                        step(false);
                    }
                }
                break;

            default:
                SCSI_DBG("%s: Invalid phase during INIT_XFR.\n", "SCSI");
                set_scsi_state(FINISHED);
                irq_fifo_push(sat ? (SCSI_STATUS_UNEXPECTED_PHASE | card->xfr_phase)
                                  : (SCSI_STATUS_TRANSFER_SUCCESS | card->xfr_phase));
                step(false);
                break;
            }
        }
        break;

    case INIT_XFR_WAIT_REQ:
        if (ctrl & S_REQ) {
            uint16_t next_state = card->scsi_state;
            const uint8_t new_phase = (ctrl & S_PHASE_MASK);
            const uint8_t old_phase = card->xfr_phase;
            uint8_t terminated = 0;                     // "terminated" interrupt to raise
            bool wait_dma = false;

            if (!sat) {
                if (cc == COMMAND_CC_TRANSFER_INFO) {
                    // Datasheet 7.5.6: completion is reported at the next REQ,
                    // once the count is exhausted or the phase has changed.
                    const bool out_phase = (old_phase == S_PHASE_DATA_OUT || old_phase == S_PHASE_COMMAND ||
                                            old_phase == S_PHASE_MSG_OUT);
                    // bytes written ahead by the host (DBR is up while a byte is in flight) are still in the FIFO
                    if (new_phase == old_phase &&
                        (card->transfer_count > 0 || (out_phase && !data_fifo_empty()))) {
                        next_state = INIT_XFR;
                    } else if (card->drq_state) {
                        wait_dma = true;
                    } else {
                        next_state = FINISHED;
                        irq_fifo_push(SCSI_STATUS_TRANSFER_SUCCESS | new_phase);
                    }
                } else {
                    SCSI_DBG("%s: Unhandled command in INIT_XFR_WAIT_REQ.\n", "SCSI");
                    next_state = FINISHED;
                }
            } else if (new_phase == old_phase) {
                switch (new_phase) {
                case S_PHASE_COMMAND:
                    if (!data_fifo_empty()) next_state = INIT_XFR;
                    else terminated = SCSI_STATUS_UNEXPECTED_PHASE | new_phase;
                    break;

                case S_PHASE_MSG_OUT:
                    terminated = SCSI_STATUS_UNEXPECTED_PHASE | new_phase;
                    break;

                case S_PHASE_MSG_IN:
                    next_state = INIT_XFR;
                    break;

                case S_PHASE_DATA_IN:
                case S_PHASE_DATA_OUT: {
                    // in DMA mode the bytes still waiting in the FIFO have not been counted yet
                    uint32_t pending = (new_phase == S_PHASE_DATA_IN &&
                                        (card->regs[CONTROL] & CONTROL_DM) != CONTROL_DM_POLLED) ? card->data_fifo_size : 0;
                    uint32_t remaining = (card->transfer_count > pending) ? card->transfer_count - pending : 0;
                    if (remaining > 0 || (new_phase == S_PHASE_DATA_OUT && !data_fifo_empty())) {
                        next_state = INIT_XFR;
                    } else {
                        card->regs[COMMAND_PHASE] = COMMAND_PHASE_TRANSFER_COUNT;
                        terminated = SCSI_STATUS_UNEXPECTED_PHASE | new_phase;
                    }
                    break;
                }

                default:
                    terminated = SCSI_STATUS_UNEXPECTED_PHASE | new_phase;
                    break;
                }
            } else {
                switch ((old_phase << 3) | new_phase) {
                case ((S_PHASE_MSG_OUT << 3) | S_PHASE_COMMAND):
                    sat_load_cdb();
                    next_state = INIT_XFR;
                    break;

                case ((S_PHASE_COMMAND << 3) | S_PHASE_DATA_OUT):
                case ((S_PHASE_COMMAND << 3) | S_PHASE_DATA_IN):
                    if (card->transfer_count > 0) next_state = INIT_XFR;
                    else terminated = SCSI_STATUS_UNEXPECTED_PHASE | new_phase;     // no data phase expected
                    break;

                case ((S_PHASE_COMMAND  << 3) | S_PHASE_STATUS):
                case ((S_PHASE_DATA_OUT << 3) | S_PHASE_STATUS):
                case ((S_PHASE_DATA_IN  << 3) | S_PHASE_STATUS):
                    if (card->drq_state) {
                        wait_dma = true;                // last byte not taken by the host yet
                    } else if (card->transfer_count > 0) {
                        // phase change before the Transfer Count reached zero: the
                        // register keeps the number of bytes NOT transferred
                        card->regs[COMMAND_PHASE] = COMMAND_PHASE_TRANSFER_COUNT;
                        terminated = SCSI_STATUS_UNEXPECTED_PHASE | new_phase;
                    } else {
                        card->regs[COMMAND_PHASE] = COMMAND_PHASE_RECEIVE_STATUS;
                        next_state = INIT_XFR;
                    }
                    break;

                case ((S_PHASE_COMMAND  << 3) | S_PHASE_MSG_IN):
                case ((S_PHASE_DATA_OUT << 3) | S_PHASE_MSG_IN):
                case ((S_PHASE_DATA_IN  << 3) | S_PHASE_MSG_IN):
                    if (card->drq_state) wait_dma = true;
                    else next_state = INIT_XFR;         // Save Data Pointer / Disconnect
                    break;

                case ((S_PHASE_STATUS << 3) | S_PHASE_MSG_IN):
                    next_state = INIT_XFR;
                    break;

                default:
                    SCSI_DBG("%s: Unhandled phase transition in INIT_XFR_WAIT_REQ.\n", "SCSI");
                    terminated = SCSI_STATUS_UNEXPECTED_PHASE | new_phase;
                    break;
                }
            }

            if (terminated) {
                irq_fifo_push(terminated);
                next_state = FINISHED;
            }
            if (wait_dma) {
                delay(1);                               // come back once the DMA has finished
            } else if (next_state != card->scsi_state) {
                set_scsi_state(next_state);
                card->xfr_phase = new_phase;
                step(false);
            }
        }
        break;

    case INIT_XFR_RECV_BYTE_ACK: {
        bool hold_ack = false;
        if (sat && card->xfr_phase == S_PHASE_MSG_IN) {
            const uint8_t cp = card->regs[COMMAND_PHASE];
            // every branch leaves this state, otherwise step() would loop on it
            switch (card->last_message) {
            case SM_COMMAND_COMPLETE:
                set_scsi_state(FINISHED);
                irq_fifo_push(SCSI_STATUS_SELECT_TRANSFER_SUCCESS);
                card->regs[COMMAND_PHASE] = COMMAND_PHASE_COMMAND_COMPLETE;
                break;

            case SM_SAVE_DATA_POINTER:
                if (cp < COMMAND_PHASE_STATUS_RECEIVED) {
                    set_scsi_state(FINISHED);
                    irq_fifo_push(SCSI_STATUS_SAVE_DATA_POINTERS);
                    card->regs[COMMAND_PHASE] = COMMAND_PHASE_SAVE_DATA_POINTER;
                    break;
                }
                // fall through
            case SM_DISCONNECT:
                if (card->last_message == SM_DISCONNECT && cp < COMMAND_PHASE_STATUS_RECEIVED) {
                    card->regs[COMMAND_PHASE] = COMMAND_PHASE_DISCONNECT_MESSAGE;
                    set_scsi_state(INIT_XFR_WAIT_REQ);   // wait for bus free
                    break;
                }
                // fall through
            default:
                // unexpected message: terminated, the message can be read from the Data register
                SCSI_DBG("%s: Unhandled MSG_IN %02x.\n", "SCSI", card->last_message);
                data_fifo_push(card->last_message);
                card->regs[AUXILIARY_STATUS] |= AUXILIARY_STATUS_DBR;
                set_scsi_state(FINISHED);
                irq_fifo_push(SCSI_STATUS_UNEXPECTED_PHASE | S_PHASE_MSG_IN);
                break;
            }
        } else if (!sat && cc == COMMAND_CC_TRANSFER_INFO &&
                   card->xfr_phase == S_PHASE_MSG_IN && card->transfer_count == 0) {
            // Transfer Info on Message-In: after the last byte ACK stays asserted
            // so the host can examine the message, then it issues Negate ACK
            // (or Assert ATN + Negate ACK).  Datasheet 6.2.20 / 7.4.5 / 7.5.6.
            hold_ack = true;
            set_scsi_state(FINISHED);
            irq_fifo_push(SCSI_STATUS_TRANSFER_INFO_MSG_IN);
        } else {
            set_scsi_state(INIT_XFR_WAIT_REQ);
        }
        if (!hold_ack) {
            bus_scsi_ctrl_write(card->refid, 0, S_ACK);
        }
        step(false);
        break;
    }

    default:
        SCSI_DBG("%s: Unhandled state in step.\n", "SCSI");
        break;
    }
}

static void _doFSA(SCSI_DEV *dev, bool timeout) {
    step(timeout);
}

//-------------------------------------------------
//  command validity (datasheet 7.1 command list: valid states)
//-------------------------------------------------
static bool command_valid_in_state(const uint8_t cc) {
    const uint8_t m = card->mode;
    switch (cc) {
    case COMMAND_CC_RESET:
    case COMMAND_CC_ABORT:
    case COMMAND_CC_SET_IDI:
        return true;
    case COMMAND_CC_ASSERT_ATN:
    case COMMAND_CC_NEGATE_ACK:
    case COMMAND_CC_TRANSFER_INFO:
        return m == MODE_I;
    case COMMAND_CC_DISCONNECT:
        return m == MODE_T || m == MODE_I;
    case COMMAND_CC_RESELECT:
    case COMMAND_CC_SELECT_ATN:
    case COMMAND_CC_SELECT:
    case COMMAND_CC_RESELECT_RECEIVE_DATA:
    case COMMAND_CC_RESELECT_SEND_DATA:
    case COMMAND_CC_WAIT_SELECT_RECEIVE_DATA:
        return m == MODE_D;
    case COMMAND_CC_SELECT_ATN_TRANSFER:
    case COMMAND_CC_SELECT_TRANSFER:
        return m == MODE_D || m == MODE_I;
    case COMMAND_CC_SEND_STATUS_COMMAND_COMPLETE:
    case COMMAND_CC_SEND_DISCONNECT_MESSAGE:
    case COMMAND_CC_RECEIVE_COMMAND:
    case COMMAND_CC_RECEIVE_DATA:
    case COMMAND_CC_RECEIVE_MESSAGE_OUT:
    case COMMAND_CC_RECEIVE_UNSPECIFIED_INFO_OUT:
    case COMMAND_CC_SEND_STATUS:
    case COMMAND_CC_SEND_DATA:
    case COMMAND_CC_SEND_MESSAGE_IN:
    case COMMAND_CC_SEND_UNSPECIFIED_INFO_IN:
        return m == MODE_T;
    case COMMAND_CC_TRANSLATE_ADDRESS:
        return m == MODE_D || m == MODE_T;
    default:
        return false;                       // not a 33C93A command
    }
}

// "Invalid command" interrupt (0x40), the command is not executed
static void command_rejected(void) {
    card->regs[AUXILIARY_STATUS] &= ~(AUXILIARY_STATUS_CIP | AUXILIARY_STATUS_BSY);
    irq_fifo_push(SCSI_STATUS_INVALID_COMMAND);
    update_irq();
}

//-------------------------------------------------
//  start_command
//-------------------------------------------------
static void start_command(void) {
    const uint8_t cc = card->regs[COMMAND] & COMMAND_CC;
    const bool level2 = (cc > COMMAND_CC_DISCONNECT && cc != COMMAND_CC_SET_IDI);

    // Command In Progress
    //  The CIP flag being set only means that the WD33C9x is
    //  *interpreting* the contents of the Command Register.
    //  It shouldn't actually be set.
    //card->regs[AUXILIARY_STATUS] |= AUXILIARY_STATUS_CIP;

    if (!command_valid_in_state(cc)) {
        SCSI_DBG("%s: Command %02x invalid in state %d\n", "SCSI", cc, card->mode);
        if (level2) {
            command_rejected();                 // Level I commands are simply ignored
        }
        return;
    }
    if (level2) {
        card->regs[AUXILIARY_STATUS] |= AUXILIARY_STATUS_BSY;
    }

    switch (cc) {
    case COMMAND_CC_RESET:
        SCSI_DBG("SCSI: Command Reset\n");
        bus_scsi_ctrl_write(card->refid, 0, S_ALL);
        bus_scsi_ctrl_wait(card->refid, S_SEL|S_BSY|S_RST, S_ALL);
        card->regs[OWN_ID] = card->own_id;
        memset(&card->regs[CONTROL], 0, SOURCE_ID - CONTROL + 1);      // registers 01..16
        card->regs[COMMAND] = 0;
        card->regs[AUXILIARY_STATUS] &= ~(AUXILIARY_STATUS_DBR | AUXILIARY_STATUS_LCI);
        card->mode = MODE_D;
        card->xfr_phase = 0;
        card->transfer_count = 0;
        card->req_seen = 0;
        delay_cancel();
        clear_drq();
        data_fifo_reset();
        irq_fifo_reset();
        irq_clear();
        set_scsi_state(FINISHED);
        irq_fifo_push((card->regs[OWN_ID] & OWN_ID_EAF) ? SCSI_STATUS_RESET_EAF : SCSI_STATUS_RESET);
        card->id = (card->regs[OWN_ID] & OWN_ID_SCSI_ID);
        bus->dev[0].id = card->id;
        step(false);
        break;

    case COMMAND_CC_ABORT:
        SCSI_DBG("SCSI: Command Abort\n");
        delay_cancel();
        clear_drq();
        data_fifo_reset();
        if (card->mode == MODE_I) {
            // stays connected as initiator, the aborted Transfer reports the requested phase
            const uint32_t ctrl = bus_scsi_ctrl_read();
            const uint8_t phase = (ctrl & S_REQ) ? (ctrl & S_PHASE_MASK) : card->xfr_phase;
            bus_scsi_ctrl_write(card->refid, 0, S_ACK);
            set_scsi_state(FINISHED);
            irq_fifo_push(SCSI_STATUS_TRANSFER_ABORTED | phase);
        } else {
            // disconnected: a Select in progress is abandoned, the bus is released
            bus_scsi_data_write(card->refid, 0);
            bus_scsi_ctrl_write(card->refid, 0, S_ALL);
            bus_scsi_ctrl_wait(card->refid, S_SEL|S_BSY|S_RST, S_ALL);
            card->mode = MODE_D;
            set_scsi_state(FINISHED);
            irq_fifo_push(SCSI_STATUS_SELECTION_ABORTED);
        }
        step(false);
        break;

    case COMMAND_CC_ASSERT_ATN:
        SCSI_DBG("SCSI: Command Assert ATN\n");
        bus_scsi_ctrl_write(card->refid, S_ATN, S_ATN);
        return;

    case COMMAND_CC_NEGATE_ACK:
        SCSI_DBG("SCSI: Command Negate ACK\n");
        bus_scsi_ctrl_write(card->refid, 0, S_ACK);
        return;

    case COMMAND_CC_DISCONNECT:
        SCSI_DBG("SCSI: Command Disconnect\n");
        bus_scsi_ctrl_write(card->refid, 0, S_ALL);
        bus_scsi_ctrl_wait(card->refid, S_SEL|S_BSY|S_RST, S_ALL);
        card->mode = MODE_D;
        card->req_seen = 0;
        delay_cancel();
        set_scsi_state(IDLE);
        card->regs[AUXILIARY_STATUS] &= ~(AUXILIARY_STATUS_CIP | AUXILIARY_STATUS_BSY);
        break;

    case COMMAND_CC_SELECT:
    case COMMAND_CC_SELECT_ATN:
        SCSI_DBG("SCSI: Command %s\n", select_strings[cc - COMMAND_CC_SELECT_ATN]);
        bus_scsi_ctrl_wait(card->refid, S_SEL|S_BSY|S_RST, S_SEL|S_BSY|S_RST);
        card->req_seen = 0;
        data_fifo_reset();
        set_scsi_state((ARB_WAIT_BUS_FREE << SUB_SHIFT) | DISC_SEL_ARBITRATION);
        step(false);
        break;

    case COMMAND_CC_SELECT_TRANSFER:
    case COMMAND_CC_SELECT_ATN_TRANSFER:
        SCSI_DBG("SCSI: Command %s\n", select_strings[cc - COMMAND_CC_SELECT_ATN]);
        data_fifo_reset();
        if (card->mode == MODE_D) {
            bus_scsi_ctrl_wait(card->refid, S_SEL|S_BSY|S_RST, S_SEL|S_BSY|S_RST);
            card->req_seen = 0;
            set_scsi_state((ARB_WAIT_BUS_FREE << SUB_SHIFT) | DISC_SEL_ARBITRATION);
            card->regs[COMMAND_PHASE] = COMMAND_PHASE_ZERO;
        } else {
            // Resume Select-and-Transfer: Command Phase register says where to restart
            set_scsi_state(INIT_XFR);
        }
        set_command_length(cc);
        load_transfer_count(true);
        step(false);
        break;

    case COMMAND_CC_TRANSLATE_ADDRESS:
        SCSI_DBG("SCSI: Command Translate Address\n");
        {
            const uint32_t total_sectors = card->regs[CDB_1];
            const uint32_t total_heads = card->regs[CDB_2];
            const uint32_t total_cylinders = ((uint32_t)card->regs[CDB_3] << 8) | card->regs[CDB_4];
            const uint32_t lba = ((uint32_t)card->regs[CDB_5] << 24) | ((uint32_t)card->regs[CDB_6] << 16) |
                                 ((uint32_t)card->regs[CDB_7] << 8)  | ((uint32_t)card->regs[CDB_8] << 0);

            SCSI_DBG("total_sectors=%02x, total_heads=%02x, total_cylinders=%04x, lba=%08x\n", total_sectors, total_heads, total_cylinders, lba);

            card->regs[AUXILIARY_STATUS] &= ~(AUXILIARY_STATUS_CIP | AUXILIARY_STATUS_BSY);

            if (total_sectors == 0 || total_heads == 0 || (lba / (total_sectors * total_heads)) >= total_cylinders) {
                // division overflow / logical address beyond the disk
                irq_fifo_push(SCSI_STATUS_LOGICAL_ADDRESS_TOO_LARGE);
            } else {
                const uint32_t cylinder = lba / (total_sectors * total_heads);
                const uint32_t rest = lba - cylinder * total_sectors * total_heads;
                const uint32_t head = rest / total_sectors;
                const uint32_t sector = rest % total_sectors;

                SCSI_DBG("-> cylinder=%04x, head=%02x, sector=%02x\n", cylinder, head, sector);

                card->regs[CDB_9] = sector;
                card->regs[CDB_10] = head;
                card->regs[CDB_11] = cylinder >> 8;
                card->regs[CDB_12] = cylinder >> 0;
                irq_fifo_push(SCSI_STATUS_TRANSLATE_SUCCESS);
            }
            update_irq();
        }
        break;

    case COMMAND_CC_TRANSFER_INFO:
        SCSI_DBG("SCSI: Command Transfer Info\n");
        card->regs[AUXILIARY_STATUS] &= ~AUXILIARY_STATUS_DBR;
        set_scsi_state(INIT_XFR);
        load_transfer_count(false);
        card->xfr_phase = (bus_scsi_ctrl_read() & S_PHASE_MASK);
        step(false);
        return;

    default:
        // valid for the chip but target-role / reselection commands are not emulated
        SCSI_DBG("%s: Command Unimplemented command: 0x%02x\n", "SCSI", cc);
        command_rejected();
        break;
    }
}

//-------------------------------------------------
//  indir_reg_r
//-------------------------------------------------
static uint8_t indir_reg_r(void)
{
    uint8_t ret;
    switch (card->addr) {
    case DATA: {
        if (!(card->regs[AUXILIARY_STATUS] & AUXILIARY_STATUS_DBR)) {
            // The processor, except in one case, should only
            // access the Data Register when the DBR bit in the
            // Auxiliary Status Register is true. The exception
            // occurs when the 33C93B is reselected while operating
            // in advanced mode; the processor must retrieve
            // the Identify message from the target by reading the
            // Data Register.
            SCSI_DBG("%s: The host should never access the data register without DBR set.\n", "SCSI");
        }
        bool was_full = data_fifo_full();
        ret = data_fifo_pop();
        SCSI_DBG("SCSI: read %s -> %02X\n", regnames[card->addr], ret);
        if (data_fifo_empty()) {
            card->regs[AUXILIARY_STATUS] &= ~AUXILIARY_STATUS_DBR;
            update_irq();                       // interrupt held while the byte was unread
        }
        if (was_full || (polled_sat_data_in() && data_fifo_empty()))
            step(false);                        // room again: acknowledge the next byte
        break;
    }

    default:
        if (card->addr == OWN_ID) {
            ret = card->own_id;
        } else if (card->addr == SOURCE_ID) {
            ret = card->regs[card->addr] & 0x7F;
        } else {
            ret = card->regs[card->addr];
        }

        // Clear IRQ when the SCSI Status Register is read
        if (card->addr == SCSI_STATUS) {
            irq_acknowledge();
        }
            SCSI_DBG("SCSI: read %s -> %02X\n", regnames[card->addr], ret);

        // No address increment on accesses to Command, Data, and Auxiliary Status Registers
        if (card->addr != COMMAND && card->addr != AUXILIARY_STATUS) {
            card->addr = (card->addr + 1) & REGS_MASK;
        }
        break;
    }

    return ret;
}

BYTE Scsi_Read(int reg) {
    card->active = true;                // a device may arm its timer
    if (reg & 1) {
        return indir_reg_r();
    } else {
        SCSI_DBG("SCSI: read AUX_STATUS (direct) -> %02X\n", card->regs[AUXILIARY_STATUS]);
        // HACK: push the interrupt flag after the fifo is empty to help cps3
        // return card->regs[AUXILIARY_STATUS] & 0x01 ? card->regs[AUXILIARY_STATUS] & 0x7f : card->regs[AUXILIARY_STATUS];
        return card->regs[AUXILIARY_STATUS];
    }
}

//-------------------------------------------------
//  indir_reg_w
//-------------------------------------------------
static void indir_reg_w(uint8_t data) {
    switch (card->addr) {
        case SCSI_STATUS:
        case QUEUE_TAG: // Only for 92/93 and 93A
        case INVALID_1B:
        case INVALID_1C:
        case INVALID_1D:
        case INVALID_1E:
        case AUXILIARY_STATUS:
            SCSI_DBG("SCSI: Write to read-only register address %d (data=%02x)\n", card->addr, data);
            break;

        case COMMAND: {
            const uint8_t cc = (data & COMMAND_CC);
#ifndef SCSI_NO_LCI
            // A command written while an interrupt is pending is ignored and
            // flagged with LCI (datasheet 6.2.1 / 6.2.20).  Reset and Abort
            // are always accepted so the host can always recover.
            if ((card->regs[AUXILIARY_STATUS] & AUXILIARY_STATUS_INT) &&
                cc != COMMAND_CC_RESET && cc != COMMAND_CC_ABORT) {
                SCSI_DBG("%s: Command %02x ignored: interrupt pending (LCI)\n", "SCSI", data);
                card->regs[AUXILIARY_STATUS] |= AUXILIARY_STATUS_LCI;
                break;
            }
#endif
            card->regs[AUXILIARY_STATUS] &= ~AUXILIARY_STATUS_LCI;

            if (cc == COMMAND_CC_SET_IDI) {
                card->regs[CONTROL] |= CONTROL_IDI;
                break;
            }

            if (cc > COMMAND_CC_DISCONNECT && (card->regs[AUXILIARY_STATUS] & AUXILIARY_STATUS_BSY)) {
                SCSI_DBG("%s: The host should never issue a Level II command when BSY is set.\n", "SCSI");
            }

            card->regs[COMMAND] = data;
            start_command();
        } break;

        case DATA:
            if (!(card->regs[AUXILIARY_STATUS] & AUXILIARY_STATUS_DBR)) {
                SCSI_DBG("%s: The host should never write the data register without DBR set.\n", "SCSI");
            }
            card->regs[AUXILIARY_STATUS] &= ~AUXILIARY_STATUS_DBR;
            data_fifo_push(data);
            decrement_transfer_count();
            step(false);
            break;

        default:
            if (card->addr == OWN_ID) {
                card->own_id = data;
            } else {
                card->regs[card->addr] = data;
            }
            SCSI_DBG("SCSI: write %s <- %02X\n", regnames[card->addr], data);
            card->addr = (card->addr + 1) & REGS_MASK;
            break;
    }
}

void Scsi_Write(int reg, BYTE data) {
    card->active = true;                // a device may arm its timer
    if (reg & 1) {
        indir_reg_w(data);
    } else {
        card->addr = data & REGS_MASK;
        SCSI_DBG("SCSI: write addr <- %02X\n", data);
    }
}

BYTE Scsi_ReadDMA(void) {
    card->active = true;                // a device may arm its timer
    const uint8_t ret = data_fifo_pop();
    decrement_transfer_count();
    clear_drq();
    return ret;
}

void Scsi_WriteDMA(BYTE data) {
    card->active = true;                // a device may arm its timer
    data_fifo_push(data);
    decrement_transfer_count();
    clear_drq();
}

// Now some Wd controller functs

void Scsi_Init(SCSI *ptr) {
    
    card = ptr;
//    scsi = &card->wd;
    bus = &card->bus;

//    memset(&System.Hp98265, 0, sizeof(System.Hp98265));
    
//    reset_card();
    
    card->refid = 0;
    card->id = 7;
    
    bus->dev[0].refid = card->refid;
    bus->dev[0].id = card->id;
    bus->dev[0].scsi_ctrl_changed = scsi_ctrl_changed;
    bus->dev[0].scsi_dev_doFSA = _doFSA;

    bus->dev_count = 1;                 // controller plugged
    fprintf(stderr, "SCSI: controller plugged %d device(s)\n", bus->dev_count);

    for (int i=1; i < 8; i++)
        bus->dev[i].id = -1;        // no dev

    card->active = true;            // Scsi_DoTimer recomputes the state on the first call
}


void Scsi_Connect(void) {
    card->active = true;                // a device may arm its timer
    for (int i=0; i < 7; i++) {
        switch (System.Io.ScsiLun[i]) {                            // add device
            default:
                break;
            case 1:                        // disc
                scsi_disk_init_device(bus, bus->dev_count++, i);        // plug a disk at id i, kind = 0
                break;
            case 2:                         // cd-rom
                scsi_cdrom_init_device(bus, bus->dev_count++, i);       // plug a cdrom at id i, kind = 1
                break;
            case 3:                         // QIC tape drive
                scsi_tape_init_device(bus, bus->dev_count++, i);       // plug a tape at id i, kind = 2
                break;
        }
    }
#ifdef DEBUG_SCSI
    SCSI_DBG("%08X: SCSI : init %d devices\n", CPU0->Cpu.PC, bus->dev_count);
#endif
}


static BYTE id_to_index(BYTE id) {
    for (int i=1; i < bus->dev_count; i++) {
        if (bus->dev[i].id == id) return i;
    }
    return 0;
}

bool Scsi_SetDevices(const char *param) {
    for(int i = 0; i < 7; i++) {
        System.Io.ScsiLun[i] = param[i] - '0';
    }
    Scsi_Connect();
    return true;
}

bool Scsi_SaveDevice(int lun) {
    bool ok = false;
    int index = id_to_index(lun);
    if (index && bus->dev[index].kind == 2) {                   // tape : already save, just close ?
    }
    if (index) {
        switch(bus->dev[index].kind) {
            case 0: // hd
                ok = scsi_disk_save(&bus->dev[index].disc);
                break;
            case 1: // cd, no use ...
                break;
            case 2: // tape done before should not happen
                break;
            default:
                break;
        }
    }
    return ok;
}

// load an image: hard disk and CD-ROM in RAM (copy) or mapped on the file (mmap, SCSIMODE:
// read / write for a disk, read only for a CD-ROM), tape always used through the file
bool Scsi_LoadDevice(int lun, const char *name) {
    int index = id_to_index(lun);
    if (index == 0 || lun < 0 || lun > 6)
        return false;
    SCSI_DEV *d = &bus->dev[index];
    switch (d->kind) {
        case 0: return scsi_disk_load(&d->disc, name, System.scsiMmap[lun]);
        case 1: return scsi_cdrom_load(&d->disc, name, System.scsiMmap[lun]);
        case 2: return scsi_tape_load(&d->tape, name, false);    // tape_load() opens and keeps the image file
        default: return false;
    }
}

// s94b: file of the snapshot the disk of the lun comes from (private mapping, never written), or NULL
const char *Scsi_SnapshotFile(int lun) {
    SCSI_BUS *bus = &System.Io.Scsi.bus;
    for (int i = 1; i < bus->dev_count; i++) {
        const SCSI_DEV *d = &bus->dev[i];
        if (d->id == lun && d->kind == 0 && d->disc.disk != NULL && d->disc.snapFile[0]) return d->disc.snapFile;
    }
    return NULL;
}

// true if the image of the lun is mapped on its file (mmap), false in RAM, tape or nothing
bool Scsi_DeviceMmap(int lun) {
    int index = (lun >= 0 && lun < 8) ? id_to_index(lun) : 0;
    if (index == 0 || bus->dev[index].kind > 1)
        return false;
    return bus->dev[index].disc.mmapUsed && bus->dev[index].disc.disk != NULL;
}

// end of the program (SDL_AppQuit, emulation stopped): mapped disks written back (msync) and
// unmapped, RAM images freed (not saved: Save in the UI), tape images truncated at the end of
// data and closed
void Scsi_Close(void) {
    if (bus == NULL)
        return;
    for (int i = 1; i < bus->dev_count; i++) {
        SCSI_DEV *d = &bus->dev[i];
        if (d->id < 0)
            continue;
        switch (d->kind) {
            case 0: scsi_disk_eject(&d->disc); break;
            case 1: scsi_cdrom_eject(&d->disc); break;
            case 2: scsi_tape_eject(&d->tape); break;
            default: break;
        }
    }
}

// type of the device actually attached to the bus (ScsiLun may hold a type chosen
// in the UI, taken into account at the next start-up)
int Scsi_DeviceType(int lun) {
    int index = (lun >= 0 && lun < 8) ? id_to_index(lun) : 0;
    if (index == 0)
        return 0;
    switch (bus->dev[index].kind) {
        case 0: return 1;               // disque
        case 1: return 2;               // cdrom
        case 2: return 3;               // bande
        default: return 0;
    }
}

char *Scsi_PathPtr(int lun, bool name) {
    int index = (lun >= 0 && lun < 8) ? id_to_index(lun) : 0;
    if (index) {
        return bus->dev[index].kind == 2 ? bus->dev[index].tape.name : bus->dev[index].disc.name;
    }
    return name ? "" : NULL;
}

//
// Called by Io_Service() after every instruction, but only while card->active
// (Io_Reschedule sets the device deadline to 0 then).
// card->active is set to true by every entry point (register access, DMA,
// reset, delay()) and recomputed here: it only goes back to false when no
// timer is armed any more.  The device timers (dev[].timer) are only
// armed from these entry points, so the behaviour is identical to
// a call on every instruction.
//
void Scsi_DoTimer(void) {
    if (card->delay) {
        card->delay--;
        if (card->delay == 0) {
#ifdef DEBUG_TIMER
            SCSI_DBG(" SCSI: delay elapsed\n");
#endif
            step(true);
        }
    }
    if (card->timeout) {
        card->timeout--;
        if (card->timeout == 0) {
#ifdef DEBUG_TIMER
            SCSI_DBG(" SCSI: timeout elapsed\n");
#endif
            step(true);
        }
    }
    for (int i = 1; i < bus->dev_count; i++) {
        if (bus->dev[i].timer) {
            bus->dev[i].timer--;
            if (bus->dev[i].timer == 0) {
#ifdef DEBUG_TIMER
                SCSI_DBG(" SCSI: dev%d timer elapsed\n", bus->dev[i].id);
#endif
                bus->dev[i].scsi_dev_doFSA(&bus->dev[i], true);
            }
        }
    }

    bool active = (card->delay != 0) || (card->timeout != 0);
    for (int i = 1; !active && i < bus->dev_count; i++) {
        if (bus->dev[i].timer) active = true;
    }
    card->active = active;
}
