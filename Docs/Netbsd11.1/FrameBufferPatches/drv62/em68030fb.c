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
 * em68030fb - Em68030 virtual framebuffer driver for NetBSD
 *
 * Reads framebuffer parameters from EMFB control registers at $FFFE8000
 * and attaches as a genfb(4) device for wscons(4) integration.
 *
 * VRAM resides in main RAM (above kernel-visible memory) and is mapped
 * into kernel virtual address space via iomap().
 *
 * 8 bpp: the palette is loaded through the PAL_INDEX / PAL_R / PAL_G / PAL_B
 * registers (genfb colormap callback): genfb loads its default palette at
 * attach time and WSDISPLAYIO_PUTCMAP (X11 wsfb, PseudoColor) reaches the
 * hardware.  In 16 and 32 bpp the palette registers are ignored.
 */

#include <sys/cdefs.h>
__KERNEL_RCSID(0, "$NetBSD$");

#include <sys/param.h>
#include <sys/device.h>
#include <sys/systm.h>

#include <uvm/uvm_extern.h>

#include <machine/bus.h>
#include <machine/cpu.h>
#include <mvme68k/dev/mainbus.h>

#include <dev/wscons/wsconsio.h>
#include <dev/wscons/wsdisplayvar.h>
#include <dev/wsfb/genfbvar.h>

#include <prop/proplib.h>

/* EMFB control register base (physical address) */
#define EMFB_BASE	0xFFFE8000
#define EMFB_SIZE	64

/* Register offsets */
#define EMFB_REG_MAGIC		0x00	/* uint32: 0x454D4642 "EMFB" */
#define EMFB_REG_WH		0x04	/* uint32: [31:16]=width, [15:0]=height */
#define EMFB_REG_BS		0x08	/* uint32: [31:24]=bpp, [15:0]=stride */
#define EMFB_REG_VRAM_BASE	0x0C	/* uint32: VRAM physical address */
#define EMFB_REG_VRAM_SIZE	0x10	/* uint32: VRAM size in bytes */
#define EMFB_REG_ENABLE		0x14	/* uint8: 1=on, 0=off */
#define EMFB_REG_PAL_INDEX	0x20	/* uint8: palette index (write) */
#define EMFB_REG_PAL_R		0x21	/* uint8: red (write) */
#define EMFB_REG_PAL_G		0x22	/* uint8: green (write) */
#define EMFB_REG_PAL_B		0x23	/* uint8: blue (write), index + 1 */

#define EMFB_MAGIC_VALUE	0x454D4642	/* "EMFB" */

struct genfb_emfb_softc {
	struct genfb_softc sc_gen;
	bus_space_tag_t sc_bust;
	bus_space_handle_t sc_regh;
	paddr_t sc_vram_phys;
	size_t sc_vram_size;
	struct genfb_colormap_callback sc_gcc;	/* 8 bpp palette */
};

static int genfb_emfb_match(device_t, cfdata_t, void *);
static void genfb_emfb_attach(device_t, device_t, void *);
static int genfb_emfb_ioctl(void *, void *, u_long, void *, int,
    struct lwp *);
static paddr_t genfb_emfb_mmap(void *, void *, off_t, int);
static void genfb_emfb_set_mapreg(void *, int, int, int, int);

CFATTACH_DECL_NEW(genfb_emfb, sizeof(struct genfb_emfb_softc),
    genfb_emfb_match, genfb_emfb_attach, NULL, NULL);

static struct genfb_ops emfb_genfb_ops = {
	.genfb_ioctl = genfb_emfb_ioctl,
	.genfb_mmap = genfb_emfb_mmap,
};

static int
genfb_emfb_match(device_t parent, cfdata_t cf, void *aux)
{
	struct mainbus_attach_args *ma = aux;

	if (strcmp(ma->ma_name, "genfb") != 0)
		return 0;

	return 1;
}

static void
genfb_emfb_attach(device_t parent, device_t self, void *aux)
{
	struct genfb_emfb_softc *sc = device_private(self);
	struct mainbus_attach_args *ma = aux;
	prop_dictionary_t dict = device_properties(self);
	bus_space_handle_t regh;
	uint32_t magic, wh, bs, vram_base, vram_size;
	int width, height, bpp, stride;
	void *fbaddr;
	int error;

	sc->sc_gen.sc_dev = self;
	sc->sc_bust = ma->ma_bust;

	/* Map EMFB control registers */
	error = bus_space_map(ma->ma_bust, EMFB_BASE, EMFB_SIZE, 0, &regh);
	if (error) {
		aprint_error(": can't map registers (error %d)\n", error);
		return;
	}
	sc->sc_regh = regh;

	/* Validate magic */
	magic = bus_space_read_4(ma->ma_bust, regh, EMFB_REG_MAGIC);
	if (magic != EMFB_MAGIC_VALUE) {
		aprint_error(": bad magic 0x%08x (expected 0x%08x)\n",
		    magic, EMFB_MAGIC_VALUE);
		bus_space_unmap(ma->ma_bust, regh, EMFB_SIZE);
		return;
	}

	/* Read framebuffer parameters */
	wh = bus_space_read_4(ma->ma_bust, regh, EMFB_REG_WH);
	bs = bus_space_read_4(ma->ma_bust, regh, EMFB_REG_BS);
	vram_base = bus_space_read_4(ma->ma_bust, regh, EMFB_REG_VRAM_BASE);
	vram_size = bus_space_read_4(ma->ma_bust, regh, EMFB_REG_VRAM_SIZE);

	width  = (wh >> 16) & 0xFFFF;
	height = wh & 0xFFFF;
	bpp    = (bs >> 24) & 0xFF;
	stride = bs & 0xFFFF;

	sc->sc_vram_phys = (paddr_t)vram_base;
	sc->sc_vram_size = (size_t)vram_size;

	aprint_normal(": Em68030 framebuffer %dx%dx%d\n", width, height, bpp);
	aprint_normal_dev(self, "stride=%d vram=0x%lx size=0x%lx\n",
	    stride, (unsigned long)vram_base, (unsigned long)vram_size);

	/* Map VRAM into kernel virtual address space */
	{
		vaddr_t va;
		vsize_t mapsize = round_page(vram_size);
		vsize_t off;

		va = uvm_km_alloc(kernel_map, mapsize, 0, UVM_KMF_VAONLY);
		if (va == 0) {
			aprint_error_dev(self, "can't alloc VA for VRAM\n");
			bus_space_unmap(ma->ma_bust, regh, EMFB_SIZE);
			return;
		}
		for (off = 0; off < mapsize; off += PAGE_SIZE) {
			pmap_kenter_pa(va + off,
			    (paddr_t)vram_base + off,
			    VM_PROT_READ | VM_PROT_WRITE, 0);
		}
		pmap_update(pmap_kernel());
		fbaddr = (void *)va;
	}
	aprint_normal_dev(self, "vram mapped at %p\n", fbaddr);

	/* Set genfb properties */
	prop_dictionary_set_uint32(dict, "width", (uint32_t)width);
	prop_dictionary_set_uint32(dict, "height", (uint32_t)height);
	prop_dictionary_set_uint32(dict, "depth", (uint32_t)bpp);
	prop_dictionary_set_uint32(dict, "linebytes", (uint32_t)stride);
	prop_dictionary_set_uint64(dict, "address",
	    (uint64_t)vram_base);
	prop_dictionary_set_uint64(dict, "virtual_address",
	    (uint64_t)(uintptr_t)fbaddr);
	prop_dictionary_set_bool(dict, "is_console", false);

	/* Palette registers (used by genfb in 8 bpp only) */
	sc->sc_gcc.gcc_cookie = sc;
	sc->sc_gcc.gcc_set_mapreg = genfb_emfb_set_mapreg;
	prop_dictionary_set_uint64(dict, "cmap_callback",
	    (uint64_t)(uintptr_t)&sc->sc_gcc);

	genfb_init(&sc->sc_gen);

	if (sc->sc_gen.sc_private == NULL) {
		aprint_error_dev(self, "genfb_init failed\n");
		bus_space_unmap(ma->ma_bust, regh, EMFB_SIZE);
		return;
	}

	genfb_attach(&sc->sc_gen, &emfb_genfb_ops);
}

static int
genfb_emfb_ioctl(void *v, void *vs, u_long cmd, void *data, int flag,
    struct lwp *l)
{

	switch (cmd) {
	case WSDISPLAYIO_GTYPE:
		*(u_int *)data = WSDISPLAY_TYPE_UNKNOWN;
		return 0;
	}

	return EPASSTHROUGH;
}

static paddr_t
genfb_emfb_mmap(void *v, void *vs, off_t offset, int prot)
{
	struct genfb_softc *gsc = v;
	struct genfb_emfb_softc *sc = (struct genfb_emfb_softc *)gsc;

	if (offset < 0 || (size_t)offset >= sc->sc_vram_size)
		return (paddr_t)-1;

	return m68k_btop(sc->sc_vram_phys + (paddr_t)offset);
}

/*
 * Load one palette entry: index, then red, green, blue (the index is
 * incremented by the hardware after blue).  The four writes must not be
 * interleaved with another update.
 */
static void
genfb_emfb_set_mapreg(void *cookie, int idx, int r, int g, int b)
{
	struct genfb_emfb_softc *sc = cookie;
	int s;

	s = splhigh();
	bus_space_write_1(sc->sc_bust, sc->sc_regh, EMFB_REG_PAL_INDEX, idx);
	bus_space_write_1(sc->sc_bust, sc->sc_regh, EMFB_REG_PAL_R, r);
	bus_space_write_1(sc->sc_bust, sc->sc_regh, EMFB_REG_PAL_G, g);
	bus_space_write_1(sc->sc_bust, sc->sc_regh, EMFB_REG_PAL_B, b);
	splx(s);
}
