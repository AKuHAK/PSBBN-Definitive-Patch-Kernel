/*
 * deckard.c - USB and Ethernet on "Deckard" consoles (IOP 3.x: SCPH-75000
 * and later), where the IOP is a PowerPC that emulates the R3000.
 *
 * Sony's IOP modules raise EE interrupts through SIF SMFLAG and the SBUS
 * register 0xbf801450; on Deckard that never reaches the EE, so USB
 * transfers time out.  Sony's boot loader also does not report DEV9 there
 * (bootinfo pccard_type is 0), so the EE SMAP driver is not used.
 *
 * Here, only on Deckard:
 *  - irqrelay.irx sends the IOP USB interrupt as SIF command 0x20, which
 *    handleRPCIRQ() (arch/mips/ps2/sbcall.c) turns into IRQ_SBUS_USB;
 *  - ps2sdk's ps2dev9, netman and smap run Ethernet on the IOP, and
 *    smapnm.irx connects them to drivers/ps2/smaprpc.c by SIF RPC; it also
 *    forwards ATA interrupts (handleRPCIRQ unmasks them again).
 * Both images are built from source with ps2sdk (see irx/README).
 */
#include <linux/kernel.h>
#include <linux/errno.h>
#include <linux/init.h>
#include <linux/module.h>
#include <asm/ps2/sifdefs.h>

#include "deckard_irx.h"

extern int ps2_iop_revision(int *rev);
extern int ps2_load_module_buffer(const void *buf, int size,
				  const char *args, int arglen, int *modres);

/*
 * Test builds (make vmlinux DECKARD_TEST=1) take the Deckard path on any
 * console or in PCSX2: IOP Ethernet and the USB IRQ relay, no EE SMAP.
 */
#ifdef DECKARD_TEST
int ps2_deckard_test = 1;
#else
int ps2_deckard_test;
#endif

int ps2_is_deckard(void)
{
	int rev;

	if (ps2_deckard_test)
		return 1;
	return ps2_iop_revision(&rev) == 0 && ((rev >> 4) & 0xf) >= 3;
}

static int deckard_load(const char *name, const unsigned char *image,
			int size)
{
	int rv, modres = -1;

	rv = ps2_load_module_buffer(image, size, NULL, 0, &modres);
	if (rv < 0 || (modres & 3) == 1) {
		printk(KERN_ERR "deckard: %s not loaded (%d, %d)\n", name, rv,
		       modres);
		return rv < 0 ? rv : -EIO;
	}
	printk(KERN_INFO "deckard: loaded %s (IOP module %d)\n", name, rv);
	return 0;
}

/* Called by usb-ohci-ps2.c before the controller is attached */
int ps2_deckard_usb_setup(void)
{
	static int done;

	if (done || !ps2_is_deckard())
		return 0;
	done = 1;
	return deckard_load("irqrelay.irx", irx_irqrelay, sizeof(irx_irqrelay));
}

/* Called by smaprpc.c when the loader reported no DEV9 */
int ps2_deckard_smap_setup(void)
{
	static int status = 1;

	if (status != 1)
		return status;
	if (!ps2_is_deckard())
		return status = -ENODEV;
	/*
	 * ps2dev9 from BB.ELF's IOP image does not stay resident on Deckard.
	 * Ethernet then runs on ps2sdk's own stack: ps2dev9, NETMAN and SMAP
	 * (which knows the PHYs of the later slims), with smapnm.irx speaking
	 * the smaprpc protocol to drivers/ps2/smaprpc.c.  kernelloader's
	 * smaprpc.irx sent DHCP requests on a SCPH-77004 but never got a frame
	 * back.  A module already present just does not stay resident twice.
	 */
	/*
	 * The relay module of BB.ELF's IOP image owns the DEV9 interrupt and
	 * ps2dev9 does not check RegisterIntrHandler: without this, SMAP
	 * interrupts never reach smap.irx (no receive, transmit stalls).
	 */
	{
		int rv, modres = 0;

		rv = ps2_load_module_buffer(irx_irqrelay, sizeof(irx_irqrelay),
					    "dev9", 5, &modres);
		printk(KERN_INFO "deckard: DEV9 interrupt released (%d, %d)\n",
		       rv, modres);
	}
	deckard_load("ps2dev9.irx", irx_ps2dev9, sizeof(irx_ps2dev9));
	if ((status = deckard_load("netman.irx", irx_netman,
				   sizeof(irx_netman))) ||
	    (status = deckard_load("smap.irx", irx_smap, sizeof(irx_smap))))
		return status;
	return status = deckard_load("smapnm.irx", irx_smapnm,
				     sizeof(irx_smapnm));
}

EXPORT_SYMBOL(ps2_deckard_test);
EXPORT_SYMBOL(ps2_is_deckard);
EXPORT_SYMBOL(ps2_deckard_usb_setup);
EXPORT_SYMBOL(ps2_deckard_smap_setup);
