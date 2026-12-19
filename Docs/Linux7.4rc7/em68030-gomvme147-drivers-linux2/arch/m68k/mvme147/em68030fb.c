// SPDX-License-Identifier: GPL-2.0-only
/*
 * em68030fb - Em68030 / GoMvme147 virtual framebuffer (simplefb), built in
 *
 * Registers a simple-framebuffer platform device from the EMFB control
 * registers at $FFFE8000 (same registers in the Em68030 and GoMvme147
 * emulators). The simplefb driver (CONFIG_FB_SIMPLE) does the rest.
 *
 * Based on em68030fb.c of Em68030-Guest-Linux, Copyright (C) 2026 hha0x617.
 * GoMvme147 changes (2026-12-17):
 *  - built into the kernel (arch/m68k/mvme147), MVME147 only;
 *  - EMFB probed with hwreg_present(): without a framebuffer the emulator
 *    answers $FFFE8000 with a bus error, which must not oops the boot;
 *  - 8 bpp refused: it is a palette mode in GoMvme147, simplefb has no
 *    such format (use 16 or 32 bpp);
 *  - 32 bpp declared x8r8g8b8 (the top byte is ignored by the emulator).
 */

#include <linux/init.h>
#include <linux/platform_device.h>
#include <linux/platform_data/simplefb.h>
#include <linux/io.h>

#include <asm/setup.h>
#include <asm/hwtest.h>

#define EMFB_BASE  0xFFFE8000
#define EMFB_MAGIC 0x454D4642  /* "EMFB" */

static struct simplefb_platform_data em68030fb_pdata;
static struct resource em68030fb_res;

static struct platform_device em68030fb_dev = {
	.name          = "simple-framebuffer",
	.id            = 0,
	.num_resources = 1,
	.resource      = &em68030fb_res,
	.dev.platform_data = &em68030fb_pdata,
};

static int __init em68030fb_init(void)
{
	/*
	 * $FFFE8000 is inside the MVME147 transparent translation of
	 * $E0000000-$FFFFFFFF (head.S): no ioremap needed.
	 */
	volatile void __iomem *regs = (volatile void __iomem *)EMFB_BASE;
	u32 magic, vbase, vsize;
	u16 width, height, stride;
	u8 bpp;

	if (!MACH_IS_MVME147)
		return -ENODEV;
	if (!hwreg_present((volatile void *)EMFB_BASE))
		return -ENODEV;			/* no virtual framebuffer */

	magic = ioread32be(regs + 0x00);
	if (magic != EMFB_MAGIC)
		return -ENODEV;

	width  = ioread16be(regs + 0x04);
	height = ioread16be(regs + 0x06);
	bpp    = ioread8(regs + 0x08);
	stride = ioread16be(regs + 0x0A);
	vbase  = ioread32be(regs + 0x0C);
	vsize  = ioread32be(regs + 0x10);

	switch (bpp) {
	case 16:
		em68030fb_pdata.format = "r5g6b5";	/* big-endian RGB565 */
		break;
	case 32:
		em68030fb_pdata.format = "x8r8g8b8";	/* big-endian xRGB */
		break;
	default:
		pr_warn("em68030fb: %u bpp not supported (palette), use 16 or 32\n",
			bpp);
		return -ENODEV;
	}
	em68030fb_pdata.width  = width;
	em68030fb_pdata.height = height;
	em68030fb_pdata.stride = stride;

	em68030fb_res.start = vbase;
	em68030fb_res.end   = vbase + vsize - 1;
	em68030fb_res.flags = IORESOURCE_MEM;

	pr_info("em68030fb: %ux%u %ubpp stride=%u @ 0x%08x (%u bytes)\n",
		width, height, bpp, stride, vbase, vsize);

	return platform_device_register(&em68030fb_dev);
}
device_initcall(em68030fb_init);
