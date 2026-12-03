/*
 * smapnm.irx - Ethernet for Linux on the EE through ps2sdk's NETMAN + SMAP.
 *
 * Speaks the protocol of kernelloader's smaprpc.irx, which the kernel driver
 * drivers/ps2/smaprpc.c expects:
 *   SIF RPC 0x0815e000: 1 = send frame, 2 = set EE receive ring
 *                       {phys addr, size}, 3 = get MAC (at word 1);
 *   SIF command 7:      received frame {payload EE addr, size}, the frame
 *                       itself DMA'd to the EE ring with the command.
 * Unlike smaprpc.irx it does not drive the hardware itself: ps2sdk's
 * smap.irx does, and knows the PHYs of all slims (SCPH-75000 and later
 * included).  Load ps2dev9.irx, netman.irx, smap.irx, then this module.
 *
 * ps2dev9 owns the DEV9 interrupt then, so ATA interrupts (a disk on the
 * same SPEED chip: fat consoles, PCSX2) are forwarded to the EE here as
 * SIF command 0x20 for IRQ_SBUS_PCIC.  The ATA mask bits are cleared until
 * the EE has handled the interrupt; handleRPCIRQ (sbcall.c) sets them again.
 */
#include <irx.h>
#include <dev9.h>
#include <intrman.h>
#include <loadcore.h>
#include <netman.h>
#include <sifcmd.h>
#include <sifman.h>
#include <stdio.h>
#include <sysclib.h>
#include <thbase.h>

IRX_ID("smapnm", 1, 0);

#define SMAP_BIND_RPC_ID	0x0815e000
#define SMAP_CMD_SEND		1
#define SMAP_CMD_SET_BUFFER	2
#define SMAP_CMD_GET_MAC_ADDR	3
#define SIF_SMAP_RECEIVE	0x07

#define FRAME_SIZE	1536	/* multiple of 64 */
#define NR_RX		16
#define NR_TX		16
#define EE_ALIGN	64

#define SIF_CMD_INTERRUPT	0x20
#define EE_IRQ_SBUS_PCIC	41
#define SPD_INTR_ATA		0x0003	/* ATA0 | ATA1 */

typedef struct {
	SifCmdHeader_t header;
	u32 payload;
	u32 size;
	u32 padding[10];
} smap_message_t;

struct rxbuf {
	int used;		/* owned by NETMAN or waiting for DMA */
	int dmaid;		/* SIF DMA still reading it, 0 if none */
	unsigned int len;
	u8 data[FRAME_SIZE] __attribute__((aligned(64)));
};

static struct rxbuf rx[NR_RX] __attribute__((aligned(64)));
static smap_message_t rxmsg[NR_RX] __attribute__((aligned(64)));

static u8 tx[NR_TX][FRAME_SIZE] __attribute__((aligned(64)));
static unsigned int txlen[NR_TX];
static volatile unsigned int tx_head, tx_tail;	/* head: next free */

static volatile u32 ee_buffer, ee_buffer_pos, ee_buffer_size;

static SifRpcDataQueue_t rpc_queue __attribute__((aligned(64)));
static SifRpcServerData_t rpc_server __attribute__((aligned(64)));
static u32 rpc_buffer[2048] __attribute__((aligned(64)));

static struct {
	SifCmdHeader_t hdr;
	u32 data[12];
} ata_cmd __attribute__((aligned(64)));

/* Called by ps2dev9's interrupt dispatcher for the ATA bits */
static int ata_intr(int flag)
{
	if (flag)
		return 0;		/* card change, not an ATA interrupt */
	dev9IntrDisable(SPD_INTR_ATA);
	ata_cmd.data[0] = EE_IRQ_SBUS_PCIC;
	isceSifSendCmd(SIF_CMD_INTERRUPT, &ata_cmd, sizeof(ata_cmd), NULL,
		       NULL, 0);
	return 1;
}

/* --- NETMAN protocol stack --------------------------------------------- */

static void LinkStateUp(void)
{
	printf("smapnm: link up\n");
}

static void LinkStateDown(void)
{
	printf("smapnm: link down\n");
}

static void *AllocRxPacket(unsigned int size, void **payload)
{
	int i, st;

	if (size > FRAME_SIZE)
		return NULL;
	CpuSuspendIntr(&st);
	for (i = 0; i < NR_RX; i++) {
		struct rxbuf *b = &rx[i];

		if (b->used && b->dmaid && sceSifDmaStat(b->dmaid) < 0)
			b->used = b->dmaid = 0;	/* DMA to the EE done */
		if (!b->used) {
			b->used = 1;
			b->dmaid = 0;
			b->len = size;
			*payload = b->data;
			CpuResumeIntr(st);
			return b;
		}
	}
	CpuResumeIntr(st);
	return NULL;			/* NETMAN drops the frame */
}

static void FreeRxPacket(void *packet)
{
	struct rxbuf *b = packet;

	b->dmaid = 0;
	b->used = 0;
}

/* Hand a received frame to the EE: DMA into its ring plus command 7 */
static void EnQRxPacket(void *packet)
{
	struct rxbuf *b = packet;
	smap_message_t *m = &rxmsg[b - rx];
	unsigned int id;

	if (ee_buffer_size == 0) {
		FreeRxPacket(b);
		return;
	}
	if (ee_buffer_pos + b->len > ee_buffer_size)
		ee_buffer_pos = 0;
	m->payload = ee_buffer + ee_buffer_pos;
	m->size = b->len;
	if (QueryIntrContext())
		id = isceSifSendCmd(SIF_SMAP_RECEIVE, m, sizeof(*m), b->data,
				    (void *)m->payload, b->len);
	else
		id = sceSifSendCmd(SIF_SMAP_RECEIVE, m, sizeof(*m), b->data,
				   (void *)m->payload, b->len);
	ee_buffer_pos = (ee_buffer_pos + b->len + EE_ALIGN - 1) & ~(EE_ALIGN - 1);
	if (id == 0)
		FreeRxPacket(b);
	else
		b->dmaid = id;		/* freed in AllocRxPacket once done */
}

static int NextTxPacket(void **payload)
{
	if (tx_tail == tx_head)
		return 0;
	*payload = tx[tx_tail];
	return txlen[tx_tail];
}

static void DeQTxPacket(void)
{
	if (tx_tail != tx_head)
		tx_tail = (tx_tail + 1) % NR_TX;
}

static struct NetManNetProtStack stack = {
	&LinkStateUp,
	&LinkStateDown,
	&AllocRxPacket,
	&FreeRxPacket,
	&EnQRxPacket,
	&NextTxPacket,
	&DeQTxPacket,
	NULL,
	NULL
};

/* --- RPC from the EE ---------------------------------------------------- */

static void send_frame(const void *data, unsigned int size)
{
	unsigned int next;
	int st;

	if (size == 0 || size > FRAME_SIZE)
		return;
	CpuSuspendIntr(&st);
	next = (tx_head + 1) % NR_TX;
	if (next == tx_tail) {		/* queue full: drop, TCP resends */
		CpuResumeIntr(st);
		return;
	}
	memcpy(tx[tx_head], data, size);
	txlen[tx_head] = size;
	tx_head = next;
	CpuResumeIntr(st);
	NetManNetIFXmit();
}

static void *rpc_handler(int command, void *buffer, int size)
{
	u32 *buf = buffer;
	u32 offset;
	int ret = 0;

	switch (command) {
	case SMAP_CMD_SEND:
		send_frame(buffer, size);
		break;
	case SMAP_CMD_SET_BUFFER:
		ee_buffer_size = 0;	/* no frames while it changes */
		ee_buffer = buf[0];
		ee_buffer_pos = 0;
		if (buf[1] > 0) {
			offset = (EE_ALIGN - (ee_buffer & (EE_ALIGN - 1))) &
				 (EE_ALIGN - 1);
			ee_buffer += offset;
			ee_buffer_size = buf[1] - offset;
		}
		break;
	case SMAP_CMD_GET_MAC_ADDR:
		memset(&buf[1], 0, 8);
		if (NetManIoctl(NETMAN_NETIF_IOCTL_ETH_GET_MAC, NULL, 0,
				&buf[1], 6) < 0)
			ret = -1;
		break;
	default:
		ret = -1;
		break;
	}
	buf[0] = ret;
	return buffer;
}

static void rpc_thread(void *arg)
{
	(void)arg;
	sceSifInitRpc(0);
	sceSifSetRpcQueue(&rpc_queue, GetThreadId());
	sceSifRegisterRpc(&rpc_server, SMAP_BIND_RPC_ID, (SifRpcFunc_t)rpc_handler,
			  rpc_buffer, NULL, NULL, &rpc_queue);
	sceSifRpcLoop(&rpc_queue);
}

int _start(int argc, char *argv[])
{
	iop_thread_t t;
	int th;

	(void)argc;
	(void)argv;
	dev9RegisterIntrCb(0, ata_intr);
	dev9RegisterIntrCb(1, ata_intr);
	dev9IntrEnable(SPD_INTR_ATA);
	if (NetManRegisterNetworkStack(&stack) != 0) {
		printf("smapnm: NETMAN refused the stack\n");
		return MODULE_NO_RESIDENT_END;
	}
	t.attr = TH_C;
	t.option = 0;
	t.thread = rpc_thread;
	t.stacksize = 0x1000;
	t.priority = 40;
	if ((th = CreateThread(&t)) < 0 || StartThread(th, NULL) < 0) {
		NetManUnregisterNetworkStack();
		return MODULE_NO_RESIDENT_END;
	}
	return MODULE_RESIDENT_END;
}
