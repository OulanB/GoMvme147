//
//  snapshot.h
//  Mvme147
//
//  s94 (C2): machine snapshots, see snapshot.c.
//

#ifndef SNAPSHOT_H
#define SNAPSHOT_H

#include <stdbool.h>
#include <stddef.h>

typedef enum { SNAP_SAVE, SNAP_CHECK, SNAP_LOAD } SNAP_MODE;
typedef struct SNAP SNAP;

// Both to be called with the emulation paused (System_Pause), or by the emulation thread itself
// between two slices. msg: result or error, one line. name: "name" (~/MVME/Snapshots/name) or a path.
bool Snapshot_Save(const char *name, char *msg, size_t msgSize);
bool Snapshot_Load(const char *name, char *msg, size_t msgSize);

// For the modules that keep a state in static variables: the same function saves, checks (size
// only, nothing written) and loads, according to the mode.
SNAP_MODE Snapshot_Mode(const SNAP *s);
void Snapshot_Data(SNAP *s, const char *tag, void *data, size_t size);          // required section
bool Snapshot_Optional(SNAP *s, const char *tag, void *data, size_t size);      // false: not in the file

void Io_Snapshot(SNAP *s);          // io.c: MK48T02 time
void Lance_Snapshot(SNAP *s);       // lance.c: host poll timer
void Serials_Snapshot(SNAP *s);     // serial.c: level given to the PCC
void Fb_Snapshot(SNAP *s);          // fb.c: palette, EMKM state
void Net_Snapshot(SNAP *s);         // net.c: host frames dropped on load
void Trace_Snapshot(SNAP *s);       // system.c: TRACE_HASH counters

#endif /* SNAPSHOT_H */
