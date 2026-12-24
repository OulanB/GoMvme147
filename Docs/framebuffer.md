# GoMvme147: framebuffer, keyboard and mouse (s59-s64, s68, s79, drivers drv59-drv62, 2026-12-17)

Virtual display and input devices with the same registers as the Em68030 emulator (hha0x617, FramebufferDevice / InputDevice), for the NetBSD guest drivers of Em68030-Guest-NetBSD (`em68030fb.c`, `em68030kbd.c`, `em68030mouse.c` + kernel patches) and the Linux guest drivers of Em68030-Guest-Linux (built-in versions for GoMvme147: see linux-on-mvme147.md, section "Framebuffer console"). Emulator code: fb.c / fb.h, with small hooks in bus.c, mem30.c, system.c, main.c, ui.c. Validated 2026-12-03: NetBSD 11.1 kernel O2SFB (O2S + framebuffer drivers + SYSV IPC), console login on ttyE0, Xorg (wsfb) with ctwm, xterm, xclock, xeyes, in 1024x768x8 and 1024x768x16, French Mac keyboard, absolute mouse, host clipboard paste. Mouse wheel (vertical and horizontal) added in s68 / drv62, validated 2026-12-11. Linux 7.4 (simplefb + fbcon, 1024x768x16) validated 2026-12-17; progressive paste (s79) the same day.

## 1. Emulator

### Configuration
- `FRAMEBUFFER none` (default, also forced in TRACE_MODE) or `FRAMEBUFFER WxHxD`, e.g. `FRAMEBUFFER 1024x768x8`. W multiple of 8 (64-4096), H 64-4096, D = 8 (palette), 16 (RGB565 big-endian) or 32 (xRGB big-endian). Invalid value: message on stderr, none. Linux (simplefb) needs 16 or 32 bpp.
- UI: Board window, "FB …" row with a list of modes (none, 640x480x8 … 1280x1024x8; 1024x768, 1152x722, 1280x720, 1280x1024, 1728x1084 in 16 bpp; 1024x768, 1152x722, 1280x720, 1728x1084 in 32 bpp, s65). X in 32 bpp: `DefaultDepth 24` / `Depth 24` (24 bits of colour in 32-bit pixels; `Depth 32` gives "Weight given (000) is inconsistent with the depth (32)"). A change arms a reset (VRAM reallocated). RAM and VME RAM share one row; the "(R) reset on exit" mark of the FB row covers RAM, VME RAM, FPU and FB.
- stderr at start: `System want …` then `Framebuffer 1024x768x8 at 30000000-300BFFFF` (with 32 MB + 736 MB of RAM).

### Memory
- System fields: `fbEnabled`, `fbWidth`, `fbHeight`, `fbDepth`, `fbStride`, `fbSize`, `fbBase`, `fbEnd` (computed by Fb_Layout from initSystem).
- `fbBase` = `ramMax` rounded up to 1 MB (equal to ramMax with the UI sizes: memory stays contiguous). One allocation `malloc(fbEnd)`: the VRAM is the end of `System.ram`, in 68k byte order (8 bpp: byte at fbBase + n = pixel n). VRAM cleared when allocated, not on reset.
- `ramMax`, Io_Patch and the BRAM sizes are unchanged: the VRAM is invisible to 147Bug and to the guest memory sizing (NetBSD still reports 768 MB; the Linux loader gives Linux at most ramMax, so the VRAM stays outside its memory).
- Bus: the VRAM behaves like VME RAM, i.e. bus error (VMEchip lbto) when the VMEchip forbids VME accesses (`master_addr_mod == 0x80`). Branches added after the RAM test in ReadMEM30NOMMU / WriteMEM30NOMMU / GetPtrMEM30NOMMU / ReadPtrMEM30NOMMU.
- Dirty flag: `Fb_Dirty` is set by every VRAM write and by palette or ENABLE writes, and cleared by Fb_Draw before the conversion. Since s63 the VRAM is in the write page cache like the RAM, but its entries carry the tag bit `PC30_VRAM` (0x10, same mechanism as the debugger's `PC30_WATCH`): the inline put30 never matches them (no cost on the normal path), putData30 finds them with pc30_lookup_w, writes like a cache hit (no MMU walk, same cycles) and sets `Fb_Dirty`. Writes that miss the cache go through WriteMEM30NOMMU, which sets the flag too. (s59-s62: VRAM excluded from the write cache, every write through the full path.)
- Dirty granules (s86, B5): every VRAM write also marks its 1 KB granule(s) in `Fb_DirtyMap` (one byte per KB, `Fb_MarkDirty`: a shift and two byte stores, in putData30 and WriteMEM30NOMMU); palette, ENABLE and reset set `Fb_FullDirty`. Fb_Draw converts only the rows of the marked granules, in bands (rows closer than 16 merged, one `SDL_LockTexture` rectangle per band); a granule is cleared before its rows are converted, so a write made meanwhile is seen at the next pass. Checked against a full conversion (random writes, 8 / 16 / 32 bpp, up to 1728x1084: identical texture); a text cursor blink converts 16 rows instead of the whole screen. `#define FB_STATS` in fb.c prints the rows converted per second. 8 bpp (s86b): the ARGB lookup table `lut8[256]` is updated entry by entry by the palette register writes (and Fb_Reset), no longer rebuilt at each conversion (now once per band).
- Disabled framebuffer: fbSize 0, fbEnd = ramMax, I/O window not decoded (bus error as before): emulation identical, TRACE_MODE hash unchanged. Guest drivers must probe (NetBSD badaddr, Linux `hwreg_present()`).

### Registers (decoded only when enabled; local I/O, not gated by the VME rule)

EMFB, FFFE8000 (64 bytes): 00 MAGIC "EMFB"; 04 WIDTH.w; 06 HEIGHT.w; 08 BPP.b; 0A STRIDE.w; 0C VRAM_BASE.l; 10 VRAM_SIZE.l; 14 ENABLE.b (RW, 1 after reset); 20 PAL_INDEX; 21 R; 22 G; 23 B (index incremented after B). Default palette: grey ramp (as Em68030), restored by System_Reset.

EMKM, FFFE9000 (32 bytes): 00 MAGIC "EMKM"; 04 EVENT_COUNT (clamped 255); 05 EVENT_TYPE (1 key, 2 move, 3 button, 4 wheel since s68); 06 CODE.w (Linux KEY_* / BTN_*; 0 for move and wheel); 08 VALUE.w (0/1, dx, or wheel dz); 0A VALUE2.w (dy, or wheel dw); 0C EVENT_ACK (write); 10 IRQ_ENABLE (stored, no interrupt); 11 IRQ_STATUS; 14/16 MOUSE_ABS_X/Y; 18 MOUSE_MODE (stored); 1C/1E screen size. Wheel values use the wscons signs: dz < 0 up, > 0 down; dw < 0 left, > 0 right (signed steps, clamped to ±127). Type 4 is an extension of this emulator: the original Em68030 drivers skip it (unknown type); the GoMvme147 Linux and NetBSD drivers handle it.

Accesses of 2 or 4 bytes are split into bytes in increasing address order (a long write at $20 sets index, R, G, B). The guest drivers poll at 100 Hz (callout / timer): no interrupt is wired.

### Window (F11)
- F11 in the main window or in the framebuffer window shows / hides it (created at the first F11; closing it hides it). F10 (debugger) and F12 (turbo) keep working in it. "Framebuffer: disabled" on stderr if FRAMEBUFFER none.
- Rendering in the main thread (SDL_AppIterate), about 30 Hz: the VRAM is converted to an ARGB8888 texture (8 bpp through a 256-entry table built from the palette) only when `Fb_Dirty` is set or after expose / resize / show, but the window is presented at every pass (s62): macOS dims a window whose content is not presented for about 3 s. Resizable window, letterboxed scaling. ENABLE 0: black.
- A restart that changes the size recreates the texture and resizes the window; a restart to `none` hides it.
- The host cursor is hidden while it is over the window and shown again when it leaves or when the window is hidden (s60): the guest draws its own cursor.

### Keyboard and mouse
- Keys: SDL scancode (USB HID usage, physical position) -> Linux KEY_* (table in fb.c: letters, digits, punctuation, F1-F12, editing keys, arrows, keypad, 102ND, modifiers, GUI = META, Application = COMPOSE). em68030kbd sends codes <= 88 as AT set 1 and maps the extended ones. The physical position is sent: the guest chooses the layout (section 2.4; Linux: console-setup). SDL auto-repeat ignored (the guest repeats). Focus lost: every pressed key released in the guest.
- Mouse: each move updates MOUSE_ABS_X/Y (window -> framebuffer coordinates, clamped) and pushes a move event with the delta (relative wsmouse, gpm). Buttons left / right / middle -> BTN_LEFT 0x110 / BTN_RIGHT 0x111 / BTN_MIDDLE 0x112.
- Wheel (s68, `mouse_wheel` in fb.c): `SDL_EVENT_MOUSE_WHEEL` -> event type 4. The pointer position is updated first (outside grab), so X scrolls the window under the cursor. Fractional values (trackpads) are accumulated until a whole step. SDL y > 0 (up) gives dz = -y; SDL x gives dw = x. By default the guest scrolls like the host, macOS "natural" scrolling included; `#define FB_WHEEL_PHYSICAL` (fb.c, commented out) sends the physical direction of the wheel instead (SDL `direction` FLIPPED undone). Wheel events are dropped like moves when the FIFO is nearly full.
- Ctrl+Alt+G: grab the mouse (SDL relative mode, deltas from xrel/yrel, absolute position accumulated); again or focus lost to release; shown in the window title.
- Ctrl+Shift+V: paste the host clipboard (UTF-8) as key events; pressed keys are released first. Since s64 each character becomes the key + Shift / Option (sent as right Alt = AltGr) that types it in the **host** layout (`SDL_GetScancodeFromKey`), so the guest must use the same layout as the host (fr / mac on a French Mac; on Linux, AltGr = "Both Alt keys"); US table as fallback for ASCII; characters that need a dead key on the host (ê, ë…) are skipped (count on stderr). Before s64 a US table was used: wrong characters with an AZERTY guest. Validated host -> NetBSD and host -> Linux.
- s85 (A9): `KEYMAP us | us-mac | fr | fr-mac` (Keyboard window) replaces the host layout by a table of the **guest** layout (fb.c `km_*`): the paste works whatever the host layout, and the accented letters without a direct key are typed with the dead key ^ or ¨ followed by the letter (ê = ^ + e, Ë = ¨ + Shift+E). The fr-mac table is the one of the NetBSD mapfile of section 2.3 (and the Linux remap of linux-on-mvme147.md); fr is XKB `fr`; € µ ² have no key in fr-mac. `KEYMAP host` (default) keeps the s64 behaviour.
- s85: `KEY_INPUT symbolic` (with a guest KEYMAP): the window takes the characters from SDL text input (host layout and host dead keys applied by the host) and types them with the guest table, so a US host keyboard can type on an AZERTY guest and the reverse. Shift and Alt are not forwarded (the table sets them), Ctrl and Cmd are; Ctrl/Cmd + a character key sends the guest key of that character; keys without text stay physical (Shift added when held). `KEY_INPUT physical` (default): key positions, as before.
- Since s79 the paste is fed progressively: the text is kept, and each main loop pass (Fb_Draw) pushes as many characters as the FIFO takes (2 to 6 events each, 64 entries kept free); no size limit (sbic.c, 60 KB, exact under Linux and NetBSD). Ctrl+Shift+V again during a paste cancels it (`paste cancelled after N characters`); the rest is dropped if the window goes away. Before s79 the whole text was pushed at once and cut at about 1 600 characters (`paste truncated … (event FIFO full)`).
- Event FIFO: 4096 entries, single producer (main thread) / single consumer (emulation thread), SDL atomics; moves and wheel steps dropped when fewer than 64 entries are free.

## 2. NetBSD guest

### 2.1 Kernel O2SFB
- Base: the O2S configuration + the Em68030-Guest-NetBSD patches (files.mvme68k, mainbus entries emkbd / emmouse / genfb, `INTIOTOP147` extended to 0xFFFEA000, majors.ws) and the three drivers.
- Add System V IPC (MIT-SHM of X11):
  ```
  options SYSVMSG
  options SYSVSEM
  options SYSVSHM
  ```
- dmesg: `emkbd0 … wskbd0 at emkbd0 mux 1`, `emmouse0 … wsmouse0 / wsmouse1 at emmouse0 mux 0`, `genfb0 at mainbus0 …: Em68030 framebuffer 1024x768x8`, `genfb0: stride=1024 vram=0x30000000 size=0xc0000`, `wsdisplay0 at genfb0 kbdmux 1`. The "address 0xfffe0000" printed by mainbus is cosmetic.

### 2.2 Driver changes (drv59-drv62, relative to Em68030-Guest-NetBSD)
| File | Change | Why |
|---|---|---|
| em68030fb.c | genfb colormap callback (`cmap_callback` property, `genfb_emfb_set_mapreg` writes PAL_INDEX / R / G / B under splhigh) | 8 bpp: genfb loads its r3g3b2 palette at attach (console in colour) and WSDISPLAYIO_PUTCMAP from X reaches the hardware; no effect in 16 / 32 bpp |
| em68030mouse.c | open counter shared by the absolute and the relative wsmouse; the poll callout stops only when the last one is closed | X probes `/dev/wsmouse` (open + close of the mux, hence of wsmouse1): the close stopped the absolute position polling and the X cursor moved only on clicks |
| em68030kbd.c | `emkbd_read_event` returns -1 for an empty FIFO; up to 64 events per tick whatever their type; the poll callout always runs; enable / disable ignored | the FIFO also carries the mouse events: only one mouse event per tick was handled and the following keys waited; disabling the keyboard stopped the mouse buttons too |
| em68030kbd.c (drv62) | event type 4 (`EMKM_EVENT_WHEEL`): VALUE = dz, VALUE2 = dw, forwarded to `emmouse_wheel_input()` | mouse wheel |
| em68030mouse.c (drv62) | `emmouse_wheel_input(dz, dw)`: `wsmouse_input()` on wsmouse0 with the current absolute position (flags ABSOLUTE_X / ABSOLUTE_Y, z and w as deltas) and on wsmouse1 (DELTA); wscons emits `DELTA_Z` / `DELTA_W` | mouse wheel; X reads only wsmouse0, so no step is counted twice |

### 2.3 Device nodes and console login
MAKEDEV of mvme68k does not know wscons (no `wscons`, `wskbd`, `wsmux` targets): create the nodes by hand (majors of the majors.ws patch):
```sh
cd /dev
mknod ttyE0 c 210 0
mknod wskbd0 c 211 0
mknod wsmouse0 c 212 0
mknod wsmouse1 c 212 1
mknod wsmux0 c 213 0
mknod wsmux1 c 213 1
chmod 666 ttyE0 wskbd0 wsmouse0 wsmouse1 wsmux0 wsmux1
ln -sf wsmux1 wskbd          # keyboard mux (wskbd0 "mux 1", wsdisplay0 "kbdmux 1")
ln -sf wsmux0 wsmouse        # mouse mux (wsmouse0/1 "mux 0")
```
The minor of a wsmux is the mux number: wsmux1 is the keyboard mux, wsmux0 the mouse mux (the Em68030 setup table says the reverse). Login on the framebuffer: in `/etc/ttys`, `ttyE0 "/usr/libexec/getty Pc" vt100 on secure`, then `kill -HUP 1`. Console keyboard layout: wscons has no Mac variant; start from `fr` and redefine the keys that differ on an Apple AZERTY keyboard with a mapfile, `/etc/wscons.mac-fr` (validated 2026-12-03, including `@ #` and `< >`):
```
keycode 41 = at numbersign
keycode 6 = parenleft 5 braceleft bracketleft
keycode 7 = section 6
keycode 9 = exclam 8
keycode 12 = parenright degree braceright bracketright
keycode 13 = minus underscore
keycode 27 = dollar asterisk
keycode 43 = grave sterling
keycode 53 = equal plus
keycode 38 = l L notsign bar
keycode 52 = colon slash division backslash
keycode 49 = n N asciitilde
```
Columns: key, Shift, right Option (AltGr), right Option + Shift. In `/etc/wscons.conf`: `encoding fr` and `mapfile /etc/wscons.mac-fr`; `/etc/rc.d/wscons` only reads it with **`wscons=YES` in /etc/rc.conf**. Test without reboot: `wsconsctl -k -w encoding=fr; while read l; do wsconsctl -k -w map+="$l"; done < /etc/wscons.mac-fr`.

Accented letters: the shell (libedit) rejects bytes >= 0x80 with a bell when no locale is set (all terminals). In `~/.profile`:
```sh
case "$(tty)" in
/dev/ttyE*) export LC_CTYPE=fr_FR.ISO8859-1 ;;   # wscons: keyboard and font in Latin-1
*)          export LC_CTYPE=fr_FR.UTF-8 ;;        # pty (screen, ssh): UTF-8 host terminal
esac
```
The SDL serial terminals of the emulator send the Latin-1 byte of the key but display `?` for characters >= 0x80 (`map_char` of term_core.c).

### 2.4 X11
- The NetBSD 11.1 mvme68k release has no Xorg server: `/usr/X11R7/bin/X` is a link to **Xvfb** (memory-only server: it runs, clients connect, nothing reaches the screen, no Xorg.0.log).
- **Retained setup (2026-12-03)**: the `xserver.tgz` set of **NetBSD 11.1 hp300** (same m68k ABI, Xorg 1.21.1.25 built against the 11.1 libraries, setuid root, X -> Xorg, wsfb and mouse modules 11.1): `cd / && tar -xzpf xserver.tgz`; then put back **only `kbd_drv.so` of Em68030-Guest-NetBSD** (built for 1.21.1.14, 29 KB, loads in 1.21.1.25: XInput ABI 24.4): `tar -xzpf xserver-wsfb-mvme68k*.tgz ./usr/X11R7/lib/modules/drivers/kbd_drv.so`.
- Why not the kbd driver of the hp300 set (292 KB, also in luna68k): it builds its keymap from wscons (`Using keysyms via WSKBDIO_GETMAP`) with keycodes = wscons code + 8 (Up 208, Down 216, Right 213, Left 211); the server fails to load the XKB map (`Error loading keymap …/server-0.xkm`, US layout), and `setxkbmap -model pc105` then breaks every extended key (arrows, Cmd, right Option, Home/End/PgUp/PgDn/Ins/Del, right Ctrl, KP Enter) because pc105 / xfree86 expects Up = 98. The Em68030 driver translates to the xfree86 keycodes: `fr` / `mac` loads from xorg.conf, no setxkbmap. The mac68k kbd_drv.so (29 KB) may be equivalent (not tried).
- Earlier attempt (works too): the complete Em68030 package (Xorg 1.21.1.14 built on NetBSD 10) needs `libcrypto.so.15` from the NetBSD 10.1 mvme68k base set (`./usr/lib/libcrypto.so.15*`; 11.1 has .16, both coexist) and `chown root:wheel /usr/X11R7/bin/Xorg && chmod 4711 /usr/X11R7/bin/Xorg`.
- If a `~/.xinitrc` is used, it replaces /etc/X11/xinit/xinitrc and X stops when it ends: finish it with `exec` of the window manager, or `exec /bin/sh /etc/X11/xinit/xinitrc`.
- `/etc/hosts`: `127.0.0.1 mvme147` and `::1 mvme147`, otherwise xauth fails (`bad display name "mvme147:0"`).
- `/etc/X11/xorg.conf` (Depth must match FRAMEBUFFER, otherwise "specified depth … doesn't match framebuffer depth"):
  ```
  Section "ServerFlags"
      Option "AutoAddDevices" "false"
  EndSection
  Section "ServerLayout"
      Identifier   "Layout0"
      Screen       "Screen0"
      InputDevice  "Keyboard0" "CoreKeyboard"
      InputDevice  "Mouse0"    "CorePointer"
  EndSection
  Section "InputDevice"
      Identifier  "Keyboard0"
      Driver      "kbd"
      Option      "Protocol"   "wskbd"
      Option      "Device"     "/dev/wskbd"
      Option      "XkbModel"   "pc105"
      Option      "XkbLayout"  "fr"
      Option      "XkbVariant" "mac"
  EndSection
  Section "InputDevice"
      Identifier  "Mouse0"
      Driver      "mouse"
      Option      "Protocol" "wsmouse"
      Option      "Device"   "/dev/wsmouse0"
      Option      "ZAxisMapping" "4 5 6 7"
  EndSection
  Section "Device"
      Identifier  "Card0"
      Driver      "wsfb"
      Option      "device"   "/dev/ttyE0"
      Option      "HWCursor" "false"
      Option      "ShadowFB" "false"
  EndSection
  Section "Screen"
      Identifier  "Screen0"
      Device      "Card0"
      DefaultDepth 8
      SubSection "Display"
          Depth   8
          Modes   "1024x768"
      EndSubSection
  EndSection
  ```
- Keyboard through the mux `/dev/wskbd`, never `/dev/wskbd0`: a direct open of wskbd0 detaches it from the keyboard mux of wsdisplay and the close does not reattach it, so the ttyE0 console had no keyboard after X exited. Recovery: `wsmuxctl -f /dev/wsmux1 -a wskbd0` (`-l` lists the members).
- Mouse: `/dev/wsmouse0` (absolute, alone), not the mux `/dev/wsmouse`, which would mix it with the relative wsmouse1.
- Wheel (drv62): `Option "ZAxisMapping" "4 5 6 7"` makes xf86-input-mouse turn dz < 0 / > 0 into buttons 4 / 5 (up / down) and dw < 0 / > 0 into buttons 6 / 7 (left / right): xterm scrollback, browsers, etc. Check with `xev` (ButtonPress 4 / 5). Without the option the wheel steps are ignored by X.
- `ShadowFB false` (validated 2026-12-03): X draws directly in the VRAM instead of a copy in RAM followed by a copy to the framebuffer; the VRAM is as fast as the RAM here (s63). The log shows `Option "ShadowFB" "false"` and no `shadow` module.
  Measured with x11perf, 16 bpp, s63 (per second, shadow -> no shadow): 100x100 rectangle 3 800 -> 3 960 (+4 %); Char16 k14 34 800 -> 44 500 (+28 %); scroll 500x500 522 -> 486 (-7 %); copy window to window 500x500 507 -> 475 (-6 %); PutImage 100x100 906 -> 1 010 (+11 %). Text, the common case, gains most; copies inside the VRAM lose a little (every VRAM write goes through putData30, not the inline put30, and the shadow update may partly fall outside the x11perf timing). Kept: ShadowFB false (also saves the 1.5 MB shadow copy).
- First test: `Xorg :0 -retro &` (grey stipple and X cursor), then `startx`.
- Harmless messages: `(EE) wskbd: open /dev/wskbd: Device busy` (config/wscons probe of the mux already opened by Keyboard0), `xauth: file … does not exist` (first start), `xkbcomp … Couldn't lookup keysym`, `xinit: XFree86_VT property unexpectedly has 0 items` (wsfb has no VT), `(WW) Falling back to old probe method for wsfb`, `XDG_RUNTIME_DIR is invalid` (some clients; `export XDG_RUNTIME_DIR=/tmp/runtime-$USER; mkdir -p -m 700 $XDG_RUNTIME_DIR`).

## 3. Related fixes (same session)
- serial.c (s61, s62): the RTS/CTS flow control towards the guest applies only while DTR is asserted. When NetBSD halts it drops DTR and RTS (WR5 EA -> 68) and leaves WR1 / WR3 as they are; 147Bug drives neither, so its keyboard (SDL and pty) was blocked after `shutdown -h now`.
- system.c: `System want … ` line ends with a newline (the framebuffer line no longer splits it).
- mem30.c (s63): `pc30_lookup_w` returns the flags of the entry (`PC30_WATCH`, `PC30_VRAM`) instead of a bool.
- main.c (s67): the SDL terminals of Serial 1-3 were created as ADM terminals (kind 2, from the CP/M emulator): no CSI parsing (`13CK` on backspace, `29D`) and ADM cursor key codes. The four terminals are now VT100 (see configuration-guide.md, known pitfalls).

## 4. Open points
- SDL terminals: a VT100 terminal that receives `ESC [ ? 2 l` (DECANM) switches to VT52 mode and stays there (`ESC [` then printed as text, e.g. `6;1H` under top); screen on the pty is not affected. Recovery: `printf '\033<'` in that terminal. The program that sends it is not identified yet (`fprintf` in csi_mode case 2, or `LC_ALL=C grep -ao $'\e\\[?[0-9;]*[hl]' console_dump.txt | sort | uniq -c`).
- IRQ of EMKM not implemented (polling drivers).

## 5. Validation
1. FRAMEBUFFER none: TRACE_MODE hash identical to the reference (to confirm).
2. 147Bug: `md FFFE8000` (EMFB magic), `md FFFE9000`; keyboard back at the prompt after `shutdown -h now`.
3. NetBSD O2SFB: dmesg as in 2.1, login on ttyE0, `Xorg :0 -retro`, startx with ctwm / xterm / xclock / xeyes, 8 and 16 bpp, cursor follows without clicks, console keyboard back after X exits, no dimming.
4. 2026-12-03 evening: hp300 Xorg 1.21.1.25 + Em68030 kbd_drv.so, ShadowFB false, 16 bpp, fr / mac with arrows, Cmd and Option, accents in X, paste host -> guest in AZERTY; wscons console in fr + mac mapfile.
5. 2026-12-11 (s68, drv62): mouse wheel in X with `ZAxisMapping "4 5 6 7"`, validated by the user.
6. 2026-12-17 (s79): paste of sbic.c (60 KB) exact on the NetBSD ttyE0 console and on the Linux fbcon console (`cat - > file`, Linux about 5x faster).
