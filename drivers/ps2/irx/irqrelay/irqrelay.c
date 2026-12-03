/*
 * irqrelay.irx - forward the IOP USB interrupt to Linux on the EE by SIF
 * command 0x20 (handled by handleRPCIRQ in arch/mips/ps2/sbcall.c).
 *
 * On "Deckard" consoles (IOP 3.x: SCPH-75000 and later) the path used by
 * Sony's modules (SIF SMFLAG + SBUS register 0xbf801450) never raises an
 * interrupt on the EE, so USB in Linux times out.  Same idea as
 * intrelay-rpc.irx from kernelloader (TGE).  Loaded by the kernel.
 *
 * With the argument "dev9" it only takes the DEV9 interrupt away from the
 * relay module of Sony's IOP image (BB.ELF), so that ps2sdk's ps2dev9,
 * loaded next, can own it (ps2dev9 does not check RegisterIntrHandler) and
 * SMAP interrupts reach smap.irx; it does not stay resident then.
 */
#include <irx.h>
#include <intrman.h>
#include <sifcmd.h>
#include <sifman.h>
#include <dmacman.h>
#include <loadcore.h>

IRX_ID("irqrelay", 1, 0);

#define IOP_IRQ_DEV9		13
#define IOP_IRQ_USB		22
#define SIF_CMD_INTERRUPT	0x20
#define EE_IRQ_SBUS_USB		42

typedef struct {
	SifCmdHeader_t hdr;
	u32 data[12];
} irq_cmd_t;

static irq_cmd_t cmd __attribute__((aligned(64)));

static int usb_handler(void *arg)
{
	(void)arg;
	cmd.data[0] = EE_IRQ_SBUS_USB;
	isceSifSendCmd(SIF_CMD_INTERRUPT, &cmd, sizeof(cmd), NULL, NULL, 0);
	return 1;
}

int _start(int argc, char *argv[])
{
	int st;
	const char *a = argc > 1 ? argv[1] : "";

	if (a[0] == 'd' && a[1] == 'e' && a[2] == 'v' && a[3] == '9' && !a[4]) {
		CpuSuspendIntr(&st);
		DisableIntr(IOP_IRQ_DEV9, NULL);
		ReleaseIntrHandler(IOP_IRQ_DEV9);
		CpuResumeIntr(st);
		return MODULE_NO_RESIDENT_END;
	}

	CpuSuspendIntr(&st);
	DisableIntr(IOP_IRQ_USB, NULL);
	ReleaseIntrHandler(IOP_IRQ_USB);
	if (RegisterIntrHandler(IOP_IRQ_USB, 1, usb_handler, NULL) != 0) {
		CpuResumeIntr(st);
		return MODULE_NO_RESIDENT_END;
	}
	/* OHCI bus master on: done by IOP DMACMAN, EE writes do not reach it */
	dmac_set_dpcr2(dmac_get_dpcr2() | 0x08000000);
	*(volatile u32 *)0xbf801680 = 1;
	EnableIntr(IOP_IRQ_USB);
	CpuResumeIntr(st);
	return MODULE_RESIDENT_END;
}
