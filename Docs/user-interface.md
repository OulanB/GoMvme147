# GoMvme147: configuration user interface (ui.c, microui + SDL rendering)

History: rewritten 2026-11-26 (s11-s14), reorganised by kind of setting 2026-11-30 (s53), tiling and widths adjusted, console dump added (s54), framebuffer row in Board (s59), SCSI mmap checkbox and more framebuffer modes (s65), RTC base 1970 (s75), Linux window (s82), Keyboard window (s83), CPUs and threads (s96, s98). Settings reference: configuration-guide.md section 1.1. Framebuffer window (F11): framebuffer.md.

## Windows (s53)
One window per kind of setting; every configuration keyword is reachable except BRAM (written by Save Config, shown by the debugger).

| Window | Content | Applied |
|---|---|---|
| Board | CPU frequency (list 16-400 MHz), Turbo, FPU 68881/68882, Power-up test; RAM (8/16/32 MB) and VME RAM (0-512 MB, 1, 2, 3 GB) on one row (s59); FB row: framebuffer mode (none, 640x480x8, 800x600x8, 1024x768x8, 1152x900x8, 1280x1024x8, then 1024x768, 1152x722, 1280x720, 1280x1024 (16 only), 1728x1084 in 16 bpp, and 1024x768, 1152x722, 1280x720, 1728x1084 in 32 bpp) and the "(R) reset on exit" mark for RAM, VME RAM, FPU, FB and CPUs; "CPUs" (1 to 16, NCPU, s96) and the "threads" checkbox (SMP_THREADS, s98: one host thread per CPU) | on exit; RAM, VME RAM, FPU, FB, CPUs: reset; threads: at once |
| Firmware | ROM bank 1 / 2: path field, Load… (dialog), Clear, size loaded or "empty (FF)"; RTC year base button cycling 1968 (NetBSD) / 1970 (Linux) / 1900 (OS-9) (s75); Sync with host clock | ROM: reset (Bus_LoadRoms in System_Restart); RTC base on exit, clock rewritten when synchronised |
| SCSI | per lun: type popup, type ("Cdrom (S)" when a change is pending, the path column then says what is plugged now), Save, Load, "mmap" checkbox for disks and CD-ROMs (SCSIMODE, s65; "mmap (S)" while it differs from the mode of the loaded image; nothing for tapes), image path | image on exit if the type is unchanged; type at the next start; mmap at the next load (start, Load Config; Load applies the checkbox at once). Switching a disk from RAM to mmap: Save first, the RAM copy is dropped |
| Serial ports | rate, SDL Backspace -> DEL (CTRLH), per port SDL / pty / link | on exit (Terminal_Reconfigure) |
| Network | information: network/prefix, gateway, DNS, guest address (fixed), slirp running/off, pending changes; host name, TCP forwards, UDP forwards (`h:g[,h:g…]` or `none`) | next start |
| Debugger | Map (SYMBOLS): path, Load…, Clear; Dump (DUMP_CONSOLE): path, File… (save dialog), Clear; symbol count and dump state | on exit (Dbg_LoadSymbols / Dbg_ClearSymbols, Terminal_SetDump) |
| Linux (s82, closed by default) | LINUX_KERNEL (path, Load…, Clear, then `ELF 68k, x MB, entry …` or the error), LINUX_INITRD, LINUX_CMDLINE, LINUX_MEM_MAX (all, 16 MB … 3 GB), LINUX_BOOT checkbox, "Boot now" (armed like RESET: reset on exit, then Linux once) | on exit, used at the next reset |
| Keyboard (s83, closed by default) | PASTE_RATE (unlimited, 25 … 800 characters/s), guest keyboard layout (KEYMAP: host, us, us-mac, fr, fr-mac, s85), "Symbolic typing" checkbox (KEY_INPUT, s85; "(needs a guest layout)" with host), paste in progress (bytes, %) and Cancel | on exit |
| Session | config file; Save Config, Save As, Load Config, Windows… (show/hide the others); RESET, ABORT, Lock layout, Default layout; status line | — |

Marks: (R) applied by a reset (armed automatically), (S) at the next start. Refused values (host name, forward lists, map file) keep the previous value; the reason goes to the status line and stderr.

## Layout
- Windows are movable (title bar), resizable (corner), scrollable and closable (Session excepted). Default tiling of the 800x600 window in `ui_win[]` at the top of ui.c (s54): Session (415 wide) | Board, SCSI, Serial ports | Network, Firmware | Debugger (left column 470, right column 315); about 24 px per row of controls. Board keeps 4 rows in s59 (RAM and VME RAM share a row: widths 85, 55, 110, rest), so the tiling is unchanged.
- Lock layout: positions and sizes are restored every frame (title drag cancelled, MU_OPT_NORESIZE). Default layout: tiling restored and every window reopened (also when locked).
- The layout is not saved: each start uses the default tiling.
- microui notes: window titles are the container ids (never change them at run time); `ui_cnt[]` is fetched with mu_get_container at root level each frame (ids inside a popup would differ); buttons with the same label in one window need mu_push_id.
- Console dump (s54): `Terminal_SetDump(&System.TermA, path)` closes the current file and creates the new one ("wt"); called by Terminal_Init for SCC1 A, by ui_apply and after Load Config, emulation paused; Terminal_Send writes each byte and flushes at each newline.
- File dialogs for ROM banks (8, 9), symbols (10) and the console dump (11, save dialog): the SDL callback may run on another thread, so `ui_set_path` stores the path with an atomic flag and `ui_do` copies it into the field (main thread).

## Operation
- ui_fill (System -> UI) on entry and after Load Config (ui.reload); ui_apply (UI -> System) under System_Pause on exit and before a save; main.c sets System.turbo = ui.turbo on exit (turbo forced off while the UI is shown).
- TRACE_MODE: ui_apply keeps the values of the loaded configuration file (since s84) and forces turbo off, no framebuffer, disks in RAM copy and serial ports on SDL only.
- RESET armed = done on exit: System_Restart = Bus_LoadRoms, initSystem (Fb_Layout, then RAM + VRAM reallocated only if the total size changes), Io_Patch, Io_Reset (PCC, VMEchip, SCC; time base, MK48T02 and BRAM kept), Pcc_PowerUp(puTest), System_Reset (Fb_Reset, CPU, LANCE, SCSI).
- SCSI: Scsi_DeviceType(lun) = type plugged; System.Io.ScsiLun = type chosen (next start); System.scsiNextPath[lun] = image chosen for a lun whose type changes; saveSystemConfig writes the plugged image if the type is unchanged, otherwise scsiNextPath.
- Load Config at run time (ui_load_config): System.cfgRuntime -> SCSIBUS does not rebuild the bus; LUNn reloads an image only if the plugged type matches and the path changes; terminals reconfigured; network changes wait for the next start (Net_ConfigCheck); then freqChange + System_Restart.

## Other windows and keys
- F10 debugger window, F11 framebuffer window (s59), F12 turbo. Event routing in SDL_AppEvent: Dbg_Event, then Fb_Event (every event of the framebuffer window goes to the guest, except F10 / F11 / F12, Ctrl+Alt+G and Ctrl+Shift+V), then the main window.

## ABORT and RESET (s13, s14, validated 2026-11-26)
- PCC register 0x24: IEN 0x08, ABS 0x40 = button state, ACK/INT 0x80 = interrupt active, write 1 to acknowledge. Pcc_Abort(pressed): press = INT + Io_Int on the edge, filtered by IEN; release = ABS only; writing 0x80 drops the line. UI ABORT = press, released by a second click or on exit.
- Under 147Bug ABORT stops the autoboot ("Exception: Abort", vector 0x42); under NetBSD with DDB it enters ddb; RESET under NetBSD returns to the 147Bug prompt.
- PURESET (PCC 0x29 bit 1): Pcc_PowerUp(test) at start-up and on RESET (Power-up test box, PUTEST line).

## Bugs fixed in the 2026-11-26 pass (s11-s14)
Lun 6 menu wrote lun 1; SCSI type change and Load buttons inoperative; RESET / RAM change without pause or CPU reset; Save Config wrote TURBO 0; text boxes without SDL_StartTextInput and key_map indexed by scancode; FPU line ignored after initSystem; window title frozen during the UI; RAM sizes overflowing int from 2 GB; RESET under NetBSD ending in HALT (Io_Reset added).

## Leads
- Hot rebuild of the SCSI bus (Scsi_Connect adds without removing).
- Shared Ethernet between emulators (UDP multicast engine compatible with QEMU `-netdev socket,mcast=`).
