// SPDX-License-Identifier: GPL-2.0-only
/*
 * em68030input - Em68030 / GoMvme147 virtual keyboard and mouse, built in
 *
 * Reads input events from the EMKM registers at $FFFE9000 (same registers
 * in the Em68030 and GoMvme147 emulators) and reports them to the input
 * subsystem. Three devices:
 *   - keyboard (Linux KEY_* codes from the emulator);
 *   - tablet: absolute position, buttons (X Window System / libinput);
 *   - mouse: relative moves, buttons, wheel (gpm, X).
 * The FIFO is polled at 100 Hz (the emulator raises no interrupt).
 *
 * Based on em68030input.c of Em68030-Guest-Linux, Copyright (C) 2026 hha0x617.
 * GoMvme147 changes (2026-12-17):
 *  - built into the kernel (arch/m68k/mvme147), MVME147 only;
 *  - EMKM probed with hwreg_present(): without a framebuffer the emulator
 *    answers $FFFE9000 with a bus error, which must not oops the boot;
 *  - wheel events (type 4, GoMvme147 s68): value = vertical steps
 *    (wscons convention, < 0 up), value2 = horizontal steps (> 0 right),
 *    reported as REL_WHEEL (> 0 up) and REL_HWHEEL on the mouse device;
 *  - at most MAX_EVENTS_PER_POLL events taken per poll, the rest stays in the
 *    emulator FIFO, and a larger evdev buffer for the keyboard: a host paste
 *    gives 4 key events per character, each followed by a SYN; with the default
 *    64-event evdev client buffer, a paste of 8 characters or more overflowed it
 *    (SYN_DROPPED) and X / libinput dropped the keys.
 */

#include <linux/init.h>
#include <linux/input.h>
#include <linux/io.h>
#include <linux/timer.h>
#include <linux/jiffies.h>

#include <asm/setup.h>
#include <asm/hwtest.h>

#define EMKM_BASE    0xFFFE9000
#define EMKM_MAGIC   0x454D4B4D  /* "EMKM" */

/* Register offsets */
#define REG_MAGIC        0x00
#define REG_EVENT_COUNT  0x04
#define REG_EVENT_TYPE   0x05
#define REG_EVENT_CODE   0x06
#define REG_EVENT_VALUE  0x08
#define REG_EVENT_VALUE2 0x0A
#define REG_EVENT_ACK    0x0C
#define REG_MOUSE_ABS_X  0x14
#define REG_MOUSE_ABS_Y  0x16
#define REG_SCREEN_W     0x1C
#define REG_SCREEN_H     0x1E

/* Event types */
#define EVENT_KEY        1
#define EVENT_MOUSE_MOVE 2
#define EVENT_MOUSE_BTN  3
#define EVENT_WHEEL      4

#define POLL_INTERVAL_MS 10	/* 100 Hz */
#define MAX_EVENTS_PER_POLL 32	/* 3200 events/s, about 800 pasted characters/s */
#define KBD_EVENTS_HINT  64	/* evdev buffer: 8 x 64 = 512 events (256 keys) */

static volatile void __iomem *regs;
static struct input_dev *kbd_dev;
static struct input_dev *tablet_dev;	/* absolute coordinates for X/libinput */
static struct input_dev *mouse_dev;	/* relative coordinates and wheel */
static struct timer_list poll_timer;
static u16 screen_w, screen_h;
static u16 last_abs_x, last_abs_y;

static void em68030input_poll(struct timer_list *t)
{
	int count, i;
	u8 type;
	u16 code, abs_x, abs_y;
	s16 value, value2;

	count = ioread8(regs + REG_EVENT_COUNT);
	if (count > MAX_EVENTS_PER_POLL)
		count = MAX_EVENTS_PER_POLL;	/* the rest: next poll */
	for (i = 0; i < count; i++) {
		type   = ioread8(regs + REG_EVENT_TYPE);
		code   = ioread16be(regs + REG_EVENT_CODE);
		value  = (s16)ioread16be(regs + REG_EVENT_VALUE);
		value2 = (s16)ioread16be(regs + REG_EVENT_VALUE2);

		iowrite8(0, regs + REG_EVENT_ACK);

		switch (type) {
		case EVENT_KEY:
			input_report_key(kbd_dev, code, value);
			input_sync(kbd_dev);
			break;

		case EVENT_MOUSE_MOVE:		/* value = dx, value2 = dy */
			input_report_rel(mouse_dev, REL_X, value);
			input_report_rel(mouse_dev, REL_Y, value2);
			input_sync(mouse_dev);
			break;

		case EVENT_MOUSE_BTN:
			input_report_key(tablet_dev, code, value);
			input_sync(tablet_dev);
			input_report_key(mouse_dev, code, value);
			input_sync(mouse_dev);
			break;

		case EVENT_WHEEL:		/* mouse device only: no double scroll in X */
			if (value)
				input_report_rel(mouse_dev, REL_WHEEL, -value);
			if (value2)
				input_report_rel(mouse_dev, REL_HWHEEL, value2);
			input_sync(mouse_dev);
			break;

		default:
			break;
		}
	}

	abs_x = ioread16be(regs + REG_MOUSE_ABS_X);
	abs_y = ioread16be(regs + REG_MOUSE_ABS_Y);
	if (abs_x != last_abs_x || abs_y != last_abs_y) {
		input_report_abs(tablet_dev, ABS_X, abs_x);
		input_report_abs(tablet_dev, ABS_Y, abs_y);
		input_sync(tablet_dev);
		last_abs_x = abs_x;
		last_abs_y = abs_y;
	}

	mod_timer(&poll_timer, jiffies + msecs_to_jiffies(POLL_INTERVAL_MS));
}

static struct input_dev * __init em68030input_alloc(const char *name,
						    const char *phys, u16 product)
{
	struct input_dev *dev = input_allocate_device();

	if (!dev)
		return NULL;
	dev->name = name;
	dev->phys = phys;
	dev->id.bustype = BUS_HOST;
	dev->id.vendor  = 0x454D;	/* "EM" */
	dev->id.product = product;
	dev->id.version = 1;
	return dev;
}

static int __init em68030input_init(void)
{
	int err, i;

	if (!MACH_IS_MVME147)
		return -ENODEV;
	if (!hwreg_present((volatile void *)EMKM_BASE))
		return -ENODEV;			/* no framebuffer: no EMKM */

	regs = (volatile void __iomem *)EMKM_BASE;	/* inside the $E0000000 TT */
	if (ioread32be(regs + REG_MAGIC) != EMKM_MAGIC)
		return -ENODEV;

	screen_w = ioread16be(regs + REG_SCREEN_W);
	screen_h = ioread16be(regs + REG_SCREEN_H);

	/* keyboard: KEY_ESC (1) .. KEY_UNKNOWN (240) only; BTN_* codes would make
	 * udev/libinput take it for a mouse */
	kbd_dev = em68030input_alloc("Em68030 Virtual Keyboard", "em68030/input0", 0x4B42);
	if (!kbd_dev)
		return -ENOMEM;
	set_bit(EV_KEY, kbd_dev->evbit);
	set_bit(EV_REP, kbd_dev->evbit);
	kbd_dev->hint_events_per_packet = KBD_EVENTS_HINT;
	for (i = 1; i <= 240; i++)
		set_bit(i, kbd_dev->keybit);
	err = input_register_device(kbd_dev);
	if (err)
		goto free_kbd;

	/* tablet: absolute position and buttons */
	tablet_dev = em68030input_alloc("Em68030 Virtual Tablet", "em68030/input1", 0x5442);
	if (!tablet_dev) {
		err = -ENOMEM;
		goto unreg_kbd;
	}
	set_bit(EV_KEY, tablet_dev->evbit);
	set_bit(EV_ABS, tablet_dev->evbit);
	set_bit(BTN_LEFT,   tablet_dev->keybit);
	set_bit(BTN_RIGHT,  tablet_dev->keybit);
	set_bit(BTN_MIDDLE, tablet_dev->keybit);
	input_set_abs_params(tablet_dev, ABS_X, 0, screen_w - 1, 0, 0);
	input_set_abs_params(tablet_dev, ABS_Y, 0, screen_h - 1, 0, 0);
	err = input_register_device(tablet_dev);
	if (err)
		goto free_tablet;

	/* mouse: relative moves, buttons, wheel */
	mouse_dev = em68030input_alloc("Em68030 Virtual Mouse", "em68030/input2", 0x4D53);
	if (!mouse_dev) {
		err = -ENOMEM;
		goto unreg_tablet;
	}
	set_bit(EV_KEY, mouse_dev->evbit);
	set_bit(EV_REL, mouse_dev->evbit);
	set_bit(BTN_LEFT,   mouse_dev->keybit);
	set_bit(BTN_RIGHT,  mouse_dev->keybit);
	set_bit(BTN_MIDDLE, mouse_dev->keybit);
	set_bit(REL_X, mouse_dev->relbit);
	set_bit(REL_Y, mouse_dev->relbit);
	set_bit(REL_WHEEL,  mouse_dev->relbit);
	set_bit(REL_HWHEEL, mouse_dev->relbit);
	err = input_register_device(mouse_dev);
	if (err)
		goto free_mouse;

	timer_setup(&poll_timer, em68030input_poll, 0);
	mod_timer(&poll_timer, jiffies + msecs_to_jiffies(POLL_INTERVAL_MS));

	pr_info("em68030input: keyboard + tablet + mouse registered (%ux%u)\n",
		screen_w, screen_h);
	return 0;

free_mouse:
	input_free_device(mouse_dev);
unreg_tablet:
	input_unregister_device(tablet_dev);
	goto unreg_kbd;
free_tablet:
	input_free_device(tablet_dev);
unreg_kbd:
	input_unregister_device(kbd_dev);
	return err;
free_kbd:
	input_free_device(kbd_dev);
	return err;
}
device_initcall(em68030input_init);
