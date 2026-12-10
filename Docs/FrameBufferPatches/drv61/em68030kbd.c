/*
 * Copyright (c) 2026 hha0x617
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY THE AUTHOR ``AS IS'' AND ANY EXPRESS OR
 * IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES
 * OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED.
 * IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR ANY DIRECT, INDIRECT,
 * INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT
 * NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF
 * THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

/*
 * em68030kbd - Em68030 virtual keyboard driver for NetBSD
 *
 * Reads keyboard events from the EMKM input device at $FFFE9000.
 * Events use Linux KEY_* scancodes, which are translated to pckbd
 * (AT Set 1) scancodes for use with the standard wscons keymap.
 */

#include <sys/cdefs.h>
__KERNEL_RCSID(0, "$NetBSD$");

#include <sys/param.h>
#include <sys/device.h>
#include <sys/systm.h>
#include <sys/callout.h>

#include <machine/bus.h>
#include <mvme68k/dev/mainbus.h>

#include <dev/wscons/wsconsio.h>
#include <dev/wscons/wskbdvar.h>
#include <dev/wscons/wsksymdef.h>
#include <dev/wscons/wsksymvar.h>
#include <dev/pckbport/wskbdmap_mfii.h>

/* EMKM input device base (physical address) */
#define EMKM_BASE		0xFFFE9000
#define EMKM_SIZE		32

/* Register offsets */
#define EMKM_REG_MAGIC		0x00	/* uint32: 0x454D4B4D "EMKM" */
#define EMKM_REG_EVENT_COUNT	0x04	/* uint8: pending event count */
#define EMKM_REG_EVENT_TYPE	0x05	/* uint8: 1=key, 2=mouse-move, 3=mouse-btn */
#define EMKM_REG_EVENT_CODE	0x06	/* uint16: scancode (big-endian) */
#define EMKM_REG_EVENT_VALUE	0x08	/* int16: key=0/1, move=dx */
#define EMKM_REG_EVENT_VALUE2	0x0A	/* int16: move=dy */
#define EMKM_REG_EVENT_ACK	0x0C	/* write: dequeue front event */

#define EMKM_MAGIC_VALUE	0x454D4B4D	/* "EMKM" */
#define EMKM_EVENT_KEY		1
#define EMKM_EVENT_MOUSE_MOVE	2
#define EMKM_EVENT_MOUSE_BTN	3
#define EMKM_EVENT_WHEEL	4	/* VALUE = dz, VALUE2 = dw */

/* Provided by em68030mouse.c */
void	emmouse_button_input(uint16_t, int);
void	emmouse_move_input(int16_t, int16_t);
void	emmouse_wheel_input(int16_t, int16_t);

/* Poll interval in hz ticks (10ms = hz/100) */
#define EMKBD_POLL_INTERVAL	(hz / 100)

struct emkbd_softc {
	device_t sc_dev;
	bus_space_tag_t sc_bust;
	bus_space_handle_t sc_regh;
	device_t sc_wskbddev;
	int sc_enabled;
	struct callout sc_poll;
};


static int emkbd_match(device_t, cfdata_t, void *);
static void emkbd_attach(device_t, device_t, void *);

static int emkbd_enable(void *, int);
static void emkbd_set_leds(void *, int);
static int emkbd_ioctl(void *, u_long, void *, int, struct lwp *);

static void emkbd_poll(void *);

CFATTACH_DECL_NEW(emkbd, sizeof(struct emkbd_softc),
    emkbd_match, emkbd_attach, NULL, NULL);

static const struct wskbd_accessops emkbd_accessops = {
	.enable = emkbd_enable,
	.set_leds = emkbd_set_leds,
	.ioctl = emkbd_ioctl,
};

static struct wskbd_mapdata emkbd_mapdata = {
	.keydesc = pckbd_keydesctab,
	.layout = KB_US,
};

/*
 * Translate Linux KEY_* scancode to pckbd (AT Set 1) scancode.
 * Codes 1-88 are identical. Extended keys need translation.
 */
static u_int
emkbd_linux_to_pckbd(uint16_t code)
{

	if (code <= 88)
		return code;

	switch (code) {
	case 96:  return 156;	/* KEY_KPENTER */
	case 97:  return 157;	/* KEY_RIGHTCTRL */
	case 98:  return 181;	/* KEY_KPSLASH */
	case 99:  return 183;	/* KEY_SYSRQ */
	case 100: return 184;	/* KEY_RIGHTALT */
	case 102: return 199;	/* KEY_HOME */
	case 103: return 200;	/* KEY_UP */
	case 104: return 201;	/* KEY_PAGEUP */
	case 105: return 203;	/* KEY_LEFT */
	case 106: return 205;	/* KEY_RIGHT */
	case 107: return 207;	/* KEY_END */
	case 108: return 208;	/* KEY_DOWN */
	case 109: return 209;	/* KEY_PAGEDOWN */
	case 110: return 210;	/* KEY_INSERT */
	case 111: return 211;	/* KEY_DELETE */
	case 119: return 127;	/* KEY_PAUSE */
	case 125: return 219;	/* KEY_LEFTMETA */
	case 126: return 220;	/* KEY_RIGHTMETA */
	case 127: return 221;	/* KEY_COMPOSE */
	default:  return 0;
	}
}

/*
 * Read and dequeue one event from the EMKM FIFO.
 * Returns -1 if the FIFO is empty, 0 if the event was not a key (mouse
 * events are forwarded to emmouse, unknown types and unmapped keys are
 * dropped), or the pckbd scancode of a key event.
 * Sets *press to 1 for press, 0 for release.
 */
static int
emkbd_read_event(bus_space_tag_t bust, bus_space_handle_t regh, int *press)
{
	uint8_t count, type;
	uint16_t code, value;
	u_int pckbd_code;

	count = bus_space_read_1(bust, regh, EMKM_REG_EVENT_COUNT);
	if (count == 0)
		return -1;

	type = bus_space_read_1(bust, regh, EMKM_REG_EVENT_TYPE);
	code = bus_space_read_2(bust, regh, EMKM_REG_EVENT_CODE);
	value = bus_space_read_2(bust, regh, EMKM_REG_EVENT_VALUE);
	bus_space_write_1(bust, regh, EMKM_REG_EVENT_ACK, 0);

	if (type == EMKM_EVENT_MOUSE_BTN) {
		/* Forward button events to mouse driver */
		emmouse_button_input(code, (int)value);
		return 0;
	}

	if (type == EMKM_EVENT_MOUSE_MOVE) {
		/* Forward move deltas to relative mouse driver */
		int16_t dx = (int16_t)value;
		int16_t dy = (int16_t)bus_space_read_2(bust, regh,
		    EMKM_REG_EVENT_VALUE2);
		emmouse_move_input(dx, dy);
		return 0;
	}

	if (type == EMKM_EVENT_WHEEL) {
		/* Forward wheel steps (wscons signs) to the mouse driver */
		int16_t dz = (int16_t)value;
		int16_t dw = (int16_t)bus_space_read_2(bust, regh,
		    EMKM_REG_EVENT_VALUE2);
		emmouse_wheel_input(dz, dw);
		return 0;
	}

	if (type != EMKM_EVENT_KEY) {
		/* Skip unknown event types */
		return 0;
	}

	pckbd_code = emkbd_linux_to_pckbd(code);
	if (pckbd_code == 0)
		return 0;

	*press = (value != 0) ? 1 : 0;
	return (int)pckbd_code;
}

static int
emkbd_match(device_t parent, cfdata_t cf, void *aux)
{
	struct mainbus_attach_args *ma = aux;

	if (strcmp(ma->ma_name, "emkbd") != 0)
		return 0;

	return 1;
}

static void
emkbd_attach(device_t parent, device_t self, void *aux)
{
	struct emkbd_softc *sc = device_private(self);
	struct mainbus_attach_args *ma = aux;
	struct wskbddev_attach_args wska;
	bus_space_handle_t regh;
	uint32_t magic;
	int error;

	sc->sc_dev = self;
	sc->sc_bust = ma->ma_bust;

	error = bus_space_map(ma->ma_bust, EMKM_BASE, EMKM_SIZE, 0, &regh);
	if (error) {
		aprint_error(": can't map registers (error %d)\n", error);
		return;
	}
	sc->sc_regh = regh;

	magic = bus_space_read_4(ma->ma_bust, regh, EMKM_REG_MAGIC);
	if (magic != EMKM_MAGIC_VALUE) {
		aprint_error(": bad magic 0x%08x (expected 0x%08x)\n",
		    magic, EMKM_MAGIC_VALUE);
		bus_space_unmap(ma->ma_bust, regh, EMKM_SIZE);
		return;
	}

	aprint_normal(": Em68030 keyboard\n");

	/* Set up polling callout */
	callout_init(&sc->sc_poll, 0);
	callout_setfunc(&sc->sc_poll, emkbd_poll, sc);
	sc->sc_enabled = 1;
	callout_schedule(&sc->sc_poll, EMKBD_POLL_INTERVAL);

	/* Attach wskbd (not as console — serial remains console) */
	wska.console = 0;
	wska.keymap = &emkbd_mapdata;
	wska.accessops = &emkbd_accessops;
	wska.accesscookie = sc;

	sc->sc_wskbddev = config_found(self, &wska, wskbddevprint,
	    CFARGS(.iattr = "wskbddev"));
}

/*
 * Callout handler: poll the EMKM device for key events.
 *
 * The FIFO also carries the mouse events (forwarded to emmouse), so it is
 * drained at most 64 events per tick, whatever their type, and the callout
 * keeps running while the keyboard is disabled: only the key events are
 * dropped then.
 */
static void
emkbd_poll(void *arg)
{
	struct emkbd_softc *sc = arg;
	int code;
	int press;
	int processed = 0;

	while (processed < 64) {
		code = emkbd_read_event(sc->sc_bust, sc->sc_regh, &press);
		if (code < 0)
			break;		/* FIFO empty */
		processed++;
		if (code == 0)
			continue;	/* mouse event or dropped key */

		if (sc->sc_enabled && sc->sc_wskbddev != NULL) {
			wskbd_input(sc->sc_wskbddev,
			    press ? WSCONS_EVENT_KEY_DOWN :
			    WSCONS_EVENT_KEY_UP, (u_int)code);
		}
	}

	callout_schedule(&sc->sc_poll, EMKBD_POLL_INTERVAL);
}

/*
 * wskbd accessops
 */
static int
emkbd_enable(void *cookie, int on)
{
	struct emkbd_softc *sc = cookie;

	/*
	 * Ignored: the polling callout always runs (the FIFO also carries the
	 * mouse events) and the keys are always given to wskbd_input(), which
	 * drops them when nobody listens.  wskbd disables the keyboard when a
	 * direct open (X on /dev/wskbd0) is closed, although the wsdisplay mux
	 * still uses it: the console then got no more keys after X exited.
	 */
	(void)sc;
	(void)on;

	return 0;
}

static void
emkbd_set_leds(void *cookie, int leds)
{

	/* No LED support */
}

static int
emkbd_ioctl(void *cookie, u_long cmd, void *data, int flag, struct lwp *l)
{

	switch (cmd) {
	case WSKBDIO_GTYPE:
		*(int *)data = WSKBD_TYPE_PC_AT;
		return 0;
	case WSKBDIO_SETLEDS:
		return 0;
	case WSKBDIO_GETLEDS:
		*(int *)data = 0;
		return 0;
	}

	return EPASSTHROUGH;
}
