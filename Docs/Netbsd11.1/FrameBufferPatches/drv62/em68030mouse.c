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
 * em68030mouse - Em68030 virtual mouse driver for NetBSD
 *
 * Reads absolute mouse position from EMKM registers at $FFFE9000.
 * Button events are delivered by em68030kbd via emmouse_button_input().
 * Reports absolute coordinates for X Window System compatibility.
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
#include <dev/wscons/wsmousevar.h>

/* EMKM input device base (physical address) — shared with em68030kbd */
#define EMKM_BASE		0xFFFE9000
#define EMKM_SIZE		32

/* Register offsets */
#define EMKM_REG_MAGIC		0x00
#define EMKM_REG_MOUSE_ABS_X	0x14	/* uint16: absolute X (big-endian) */
#define EMKM_REG_MOUSE_ABS_Y	0x16	/* uint16: absolute Y (big-endian) */
#define EMKM_REG_SCREEN_WIDTH	0x1C	/* uint16: screen width */
#define EMKM_REG_SCREEN_HEIGHT	0x1E	/* uint16: screen height */

#define EMKM_MAGIC_VALUE	0x454D4B4D

/* Linux button codes from EMKM FIFO */
#define BTN_LEFT		0x110
#define BTN_RIGHT		0x111
#define BTN_MIDDLE		0x112

/* Poll interval (same as keyboard: 10ms) */
#define EMMOUSE_POLL_INTERVAL	(hz / 100)

struct emmouse_softc {
	device_t sc_dev;
	bus_space_tag_t sc_bust;
	bus_space_handle_t sc_regh;
	device_t sc_wsmousedev;		/* absolute (for X) */
	device_t sc_wsmousedev_rel;	/* relative (for gpm) */
	int sc_enabled;
	int sc_opencnt;		/* open wsmouse devices (absolute + relative) */
	struct callout sc_poll;
	uint16_t sc_last_x;
	uint16_t sc_last_y;
	uint32_t sc_buttons;	/* wsmouse button bitmask */
};

/* Prototypes for cross-driver calls from em68030kbd.c */
void	emmouse_button_input(uint16_t, int);
void	emmouse_move_input(int16_t, int16_t);
void	emmouse_wheel_input(int16_t, int16_t);

/* Global pointer for emkbd to deliver button events */
static struct emmouse_softc *emmouse_instance;

static int emmouse_match(device_t, cfdata_t, void *);
static void emmouse_attach(device_t, device_t, void *);

static int emmouse_enable(void *);
static int emmouse_ioctl(void *, u_long, void *, int, struct lwp *);
static void emmouse_disable(void *);
static int emmouse_rel_ioctl(void *, u_long, void *, int, struct lwp *);

static void emmouse_poll(void *);

CFATTACH_DECL_NEW(emmouse, sizeof(struct emmouse_softc),
    emmouse_match, emmouse_attach, NULL, NULL);

/* Absolute mouse (for X Window System) */
static const struct wsmouse_accessops emmouse_accessops = {
	.enable = emmouse_enable,
	.ioctl = emmouse_ioctl,
	.disable = emmouse_disable,
};

/* Relative mouse (for gpm) */
static const struct wsmouse_accessops emmouse_rel_accessops = {
	.enable = emmouse_enable,
	.ioctl = emmouse_rel_ioctl,
	.disable = emmouse_disable,
};

/*
 * Called by emkbd when a mouse button event (type 3) is read from FIFO.
 * code: Linux BTN_* code, value: 1=press, 0=release
 */
void
emmouse_button_input(uint16_t code, int value)
{
	struct emmouse_softc *sc = emmouse_instance;
	uint32_t bit;
	uint16_t x, y;

	if (sc == NULL)
		return;

	switch (code) {
	case BTN_LEFT:   bit = 0x01; break;	/* wscons bit 0 = left */
	case BTN_MIDDLE: bit = 0x02; break;	/* wscons bit 1 = middle */
	case BTN_RIGHT:  bit = 0x04; break;	/* wscons bit 2 = right */
	default: return;
	}

	if (value)
		sc->sc_buttons |= bit;
	else
		sc->sc_buttons &= ~bit;

	/* Report button change to absolute device */
	if (sc->sc_wsmousedev != NULL) {
		x = bus_space_read_2(sc->sc_bust, sc->sc_regh,
		    EMKM_REG_MOUSE_ABS_X);
		y = bus_space_read_2(sc->sc_bust, sc->sc_regh,
		    EMKM_REG_MOUSE_ABS_Y);
		wsmouse_input(sc->sc_wsmousedev, sc->sc_buttons,
		    (int)x, (int)y, 0, 0,
		    WSMOUSE_INPUT_ABSOLUTE_X | WSMOUSE_INPUT_ABSOLUTE_Y);
	}

	/* Report button change to relative device */
	if (sc->sc_wsmousedev_rel != NULL) {
		wsmouse_input(sc->sc_wsmousedev_rel, sc->sc_buttons,
		    0, 0, 0, 0, WSMOUSE_INPUT_DELTA);
	}
}

/*
 * Called by emkbd when a mouse move event (type 2) is read from FIFO.
 * dx, dy: signed pixel deltas
 */
void
emmouse_move_input(int16_t dx, int16_t dy)
{
	struct emmouse_softc *sc = emmouse_instance;

	if (sc == NULL || sc->sc_wsmousedev_rel == NULL)
		return;

	wsmouse_input(sc->sc_wsmousedev_rel, sc->sc_buttons,
	    (int)dx, (int)dy, 0, 0, WSMOUSE_INPUT_DELTA);
}

/*
 * Called by emkbd when a wheel event (type 4) is read from FIFO.
 * dz: vertical steps, < 0 up, > 0 down; dw: horizontal steps, < 0 left,
 * > 0 right (wscons convention: X maps them to buttons 4 5 6 7 with
 * ZAxisMapping). Both are deltas, also on the absolute device.
 */
void
emmouse_wheel_input(int16_t dz, int16_t dw)
{
	struct emmouse_softc *sc = emmouse_instance;
	uint16_t x, y;

	if (sc == NULL || (dz == 0 && dw == 0))
		return;

	if (sc->sc_wsmousedev != NULL) {
		x = bus_space_read_2(sc->sc_bust, sc->sc_regh,
		    EMKM_REG_MOUSE_ABS_X);
		y = bus_space_read_2(sc->sc_bust, sc->sc_regh,
		    EMKM_REG_MOUSE_ABS_Y);
		wsmouse_input(sc->sc_wsmousedev, sc->sc_buttons,
		    (int)x, (int)y, (int)dz, (int)dw,
		    WSMOUSE_INPUT_ABSOLUTE_X | WSMOUSE_INPUT_ABSOLUTE_Y);
	}

	if (sc->sc_wsmousedev_rel != NULL) {
		wsmouse_input(sc->sc_wsmousedev_rel, sc->sc_buttons,
		    0, 0, (int)dz, (int)dw, WSMOUSE_INPUT_DELTA);
	}
}

static int
emmouse_match(device_t parent, cfdata_t cf, void *aux)
{
	struct mainbus_attach_args *ma = aux;

	if (strcmp(ma->ma_name, "emmouse") != 0)
		return 0;

	return 1;
}

static void
emmouse_attach(device_t parent, device_t self, void *aux)
{
	struct emmouse_softc *sc = device_private(self);
	struct mainbus_attach_args *ma = aux;
	struct wsmousedev_attach_args wsma;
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
		aprint_error(": bad magic 0x%08x\n", magic);
		bus_space_unmap(ma->ma_bust, regh, EMKM_SIZE);
		return;
	}

	aprint_normal(": Em68030 mouse\n");

	sc->sc_buttons = 0;
	sc->sc_opencnt = 0;
	sc->sc_last_x = 0;
	sc->sc_last_y = 0;
	emmouse_instance = sc;

	/* Set up polling callout */
	callout_init(&sc->sc_poll, 0);
	callout_setfunc(&sc->sc_poll, emmouse_poll, sc);
	sc->sc_enabled = 1;
	callout_schedule(&sc->sc_poll, EMMOUSE_POLL_INTERVAL);

	/* Attach absolute wsmouse (for X Window System) */
	wsma.accessops = &emmouse_accessops;
	wsma.accesscookie = sc;
	sc->sc_wsmousedev = config_found(self, &wsma, wsmousedevprint,
	    CFARGS(.iattr = "wsmousedev"));

	/* Attach relative wsmouse (for gpm) */
	wsma.accessops = &emmouse_rel_accessops;
	wsma.accesscookie = sc;
	sc->sc_wsmousedev_rel = config_found(self, &wsma, wsmousedevprint,
	    CFARGS(.iattr = "wsmousedev"));
}

/*
 * Poll absolute position registers and report if changed.
 */
static void
emmouse_poll(void *arg)
{
	struct emmouse_softc *sc = arg;
	uint16_t x, y;

	x = bus_space_read_2(sc->sc_bust, sc->sc_regh,
	    EMKM_REG_MOUSE_ABS_X);
	y = bus_space_read_2(sc->sc_bust, sc->sc_regh,
	    EMKM_REG_MOUSE_ABS_Y);

	if (x != sc->sc_last_x || y != sc->sc_last_y) {
		sc->sc_last_x = x;
		sc->sc_last_y = y;

		if (sc->sc_wsmousedev != NULL) {
			wsmouse_input(sc->sc_wsmousedev, sc->sc_buttons,
			    (int)x, (int)y, 0, 0,
			    WSMOUSE_INPUT_ABSOLUTE_X |
			    WSMOUSE_INPUT_ABSOLUTE_Y);
		}
	}

	if (sc->sc_enabled)
		callout_schedule(&sc->sc_poll, EMMOUSE_POLL_INTERVAL);
}

/*
 * enable / disable are shared by the absolute and the relative wsmouse,
 * and each open of the wsmux (/dev/wsmouse) enables then disables both:
 * the polling stops only when the last open device is closed (before,
 * the close of one device stopped the absolute position updates of the
 * other, e.g. X's probe of /dev/wsmouse).
 */
static int
emmouse_enable(void *cookie)
{
	struct emmouse_softc *sc = cookie;
	int s;

	s = splhigh();
	sc->sc_opencnt++;
	if (!sc->sc_enabled) {
		sc->sc_enabled = 1;
		callout_schedule(&sc->sc_poll, EMMOUSE_POLL_INTERVAL);
	}
	splx(s);
	return 0;
}

static void
emmouse_disable(void *cookie)
{
	struct emmouse_softc *sc = cookie;
	int s;

	s = splhigh();
	if (sc->sc_opencnt > 0)
		sc->sc_opencnt--;
	if (sc->sc_opencnt == 0) {
		sc->sc_enabled = 0;
		callout_stop(&sc->sc_poll);
	}
	splx(s);
}

static int
emmouse_ioctl(void *cookie, u_long cmd, void *data, int flag, struct lwp *l)
{

	switch (cmd) {
	case WSMOUSEIO_GTYPE:
		*(u_int *)data = WSMOUSE_TYPE_TPANEL;
		return 0;
	}

	return EPASSTHROUGH;
}

static int
emmouse_rel_ioctl(void *cookie, u_long cmd, void *data, int flag,
    struct lwp *l)
{

	switch (cmd) {
	case WSMOUSEIO_GTYPE:
		*(u_int *)data = WSMOUSE_TYPE_PS2;
		return 0;
	}

	return EPASSTHROUGH;
}
