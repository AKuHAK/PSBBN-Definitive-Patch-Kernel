/*
 *  PlayStation 2 ROM files and MECHACON region parameters
 *
 *  Small files of rom0: and rom1: (versions, regions) as the IOP's ROM
 *  driver would return them: the EE reads both ROMs directly.  The
 *  MECHACON of slim consoles (6.0 and later) keeps region parameters that
 *  the OSD uses to pick per-region ROM files; they are read with
 *  S-command 0x36 through the S-command RPC service of CDVDFSV.
 *
 *  This file is subject to the terms and conditions of the GNU General
 *  Public License Version 2. See the file "COPYING" in the main
 *  directory of this archive for more details.
 */

#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/sched.h>
#include <linux/string.h>
#include <linux/mm.h>
#include <linux/errno.h>
#include <linux/completion.h>
#include <asm/addrspace.h>
#include <asm/io.h>
#include <asm/semaphore.h>
#include <asm/ps2/sifdefs.h>
#include <asm/ps2/siflock.h>
#include <asm/ps2/loadfile.h>
#include <asm/ps2/romver.h>

#define ROM0_BASE	0x1fc00000
#define ROM1_BASE	0x1e000000
#define ROM_SIZE	0x400000
#define ROMDIR_SCAN	0x4000
#define SSBUS_DEV1_ADDR	0x1f801400	/* where the IOP bus maps ROM1 */

#define SCMD_RPC_ID	0x80000593	/* CDVDFSV S-command service */
#define SCMD_APPLY	11		/* sceCdApplySCmd() */
#define SCMD_MV		0x03		/* subcommand 0: MECHACON version */
#define MV_MAJOR	1		/* reply: status, major, minor, ... */
#define SCMD_REGION	0x36		/* region parameters, MECHACON 6.0+ */
#define SCMD_OPEN_CFG	0x40		/* MECHACON OpenConfig */
#define SCMD_READ_CFG	0x41		/* MECHACON ReadConfig */
#define SCMD_CLOSE_CFG	0x43		/* MECHACON CloseConfig */
#define SCMD_CONSOLE_ID	0x45		/* MECHACON ReadConsoleID */
#define SCMD_STAT_ERR	0x80
#define SCMD_RETRY	5

struct scmd_arg {
	u8	cmd;
	u8	pad;
	u16	insize;
	u8	in[16];
};

struct romdir_ent {
	char	name[10];
	u16	extinfo;
	u32	size;
};

static ps2sif_clientdata_t scmd_cd;

/* Copy len bytes at ROM offset off, reading the ROM by 32-bit words */
static void rom_read(unsigned long base, u32 off, void *buf, int len)
{
	volatile u32 *p = (volatile u32 *)KSEG1ADDR(base + (off & ~3));
	u8 *d = buf;
	int i = 0, k = off & 3;
	u32 w;

	while (i < len) {
		w = *p++;
		for (; k < 4 && i < len; k++)
			d[i++] = (w >> (8 * k)) & 0xff;
		k = 0;
	}
}

/*
 * Find a ROM file.  The directory starts with the entry "RESET", whose
 * size is the offset of the directory; files follow in directory order,
 * each aligned to 16 bytes.
 */
static int rom_find(unsigned long base, const char *name, u32 *offp,
		    u32 *sizep)
{
	struct romdir_ent ent;
	u32 dir, off, i;

	for (dir = 0; dir < ROMDIR_SCAN; dir += 16) {
		rom_read(base, dir, &ent, sizeof(ent));
		if (!memcmp(ent.name, "RESET\0\0\0\0", 10) && ent.size == dir)
			break;
	}
	if (dir >= ROMDIR_SCAN)
		return -ENOENT;
	off = 0;
	for (i = 0; i < ROMDIR_SCAN / 16; i++) {
		rom_read(base, dir + i * 16, &ent, sizeof(ent));
		if (ent.name[0] == '\0' || off + ent.size > ROM_SIZE)
			break;
		if (!strncmp(ent.name, name, sizeof(ent.name))) {
			*offp = off;
			*sizep = ent.size;
			return 0;
		}
		off += (ent.size + 15) & ~15;
	}
	return -ENOENT;
}

/* Read a version file up to its first control character, as the loader */
static int rom_read_version(unsigned long base, const char *name, char *buf,
			    int len)
{
	u32 off, size;
	int i, n;

	if (rom_find(base, name, &off, &size))
		return -ENOENT;
	n = size < len - 1 ? size : len - 1;
	rom_read(base, off, buf, n);
	for (i = 0; i < n; i++)
		if (buf[i] < 0x20 || buf[i] > 0x7e)
			break;
	buf[i] = '\0';
	return i ? 0 : -ENOENT;
}

static void scmd_rpcend(void *arg)
{
	complete((struct completion *)arg);
}

static int scmd_bind(void)
{
	struct completion compl;
	int i, rv;

	if (scmd_cd.serve != 0)
		return 0;

	for (i = 0; i < 50; i++) {
		init_completion(&compl);
		memset(&scmd_cd, 0, sizeof(scmd_cd));
		rv = ps2sif_bindrpc(&scmd_cd, SCMD_RPC_ID, SIF_RPCM_NOWAIT,
				    scmd_rpcend, &compl);
		if (rv < 0)
			return -EIO;
		wait_for_completion(&compl);
		if (scmd_cd.serve != 0)
			return 0;
		set_current_state(TASK_UNINTERRUPTIBLE);
		schedule_timeout(HZ / 50);
	}
	return -ENODEV;
}

/*
 * Send S-command cmd to the MECHACON; out receives its 16-byte reply.
 * arg and out are in the page allocator's memory, which the IOP reaches
 * by DMA.  CDVD lock held, service bound.
 */
static int scmd_apply(struct scmd_arg *arg, u8 *out, int cmd, const void *in,
		      int insize)
{
	struct completion compl;
	int rv;

	memset(arg, 0, sizeof(*arg));
	arg->cmd = cmd;
	arg->insize = insize;
	if (insize)
		memcpy(arg->in, in, insize);
	dma_cache_wback_inv((unsigned long)arg, sizeof(*arg));
	dma_cache_wback_inv((unsigned long)out, 16);
	init_completion(&compl);
	do {
		rv = ps2sif_callrpc(&scmd_cd, SCMD_APPLY, SIF_RPCM_NOWAIT,
				    arg, sizeof(*arg), out, 16,
				    scmd_rpcend, &compl);
	} while (rv == -E_SIF_PKT_ALLOC || rv == -SIF_RPCE_SENDP);
	if (rv)
		return -EIO;
	wait_for_completion(&compl);
	dma_cache_inv((unsigned long)out, 16);
	return 0;
}

static int scmd_apply_retry(struct scmd_arg *arg, u8 *out, int cmd,
			    const void *in, int insize)
{
	int i;

	for (i = 0; i < SCMD_RETRY; i++) {
		if (scmd_apply(arg, out, cmd, in, insize))
			return -EIO;
		if (!(out[0] & SCMD_STAT_ERR))
			return 0;
	}
	return -EIO;
}

int ps2_rom_read_version(int rom, const char *name, char *buf, int len)
{
	if (rom == 0)
		return rom_read_version(ROM0_BASE, name, buf, len);
	if (*(volatile u32 *)KSEG1ADDR(SSBUS_DEV1_ADDR) != ROM1_BASE)
		return -ENODEV;
	return rom_read_version(ROM1_BASE, name, buf, len);
}

EXPORT_SYMBOL(ps2_rom_read_version);

int ps2_rom_read_extinfo(int rom, char *buf, int len)
{
	unsigned long base;
	u32 off, size;
	u8 raw[64];
	int i, n;

	if (len <= 1)
		return -EINVAL;
	if (rom == 0)
		base = ROM0_BASE;
	else {
		if (*(volatile u32 *)KSEG1ADDR(SSBUS_DEV1_ADDR) != ROM1_BASE)
			return -ENODEV;
		base = ROM1_BASE;
	}
	if (rom_find(base, "EXTINFO", &off, &size) || size <= 16)
		return -ENOENT;
	n = size - 16;
	if (n > (int)sizeof(raw))
		n = sizeof(raw);
	rom_read(base, off + 16, raw, n);
	for (i = 0; i < n && i < len - 1; i++) {
		if (raw[i] < 0x20 || raw[i] > 0x7e || raw[i] == ',')
			break;
		buf[i] = raw[i];
	}
	buf[i] = '\0';
	return i ? 0 : -ENOENT;
}

EXPORT_SYMBOL(ps2_rom_read_extinfo);

int ps2_region_params(u8 *params)
{
	static DECLARE_MUTEX(sem);
	static u8 cache[PS2_REGION_PARAMS];
	static int status = 1;		/* 1: not read yet */
	static const u8 mv_sub = 0;
	ps2sif_lock_t *lock;
	struct scmd_arg *arg;
	unsigned long page;
	u8 *out;
	int rv;

	down(&sem);
	if (status != 1)
		goto out;
	status = -ENODEV;
	if ((lock = ps2sif_getlock(PS2LOCK_CDVD)) == NULL)
		goto out;
	if ((page = __get_free_page(GFP_KERNEL)) == 0) {
		status = 1;		/* try again later */
		goto out;
	}
	arg = (struct scmd_arg *)page;
	out = (u8 *)page + 64;

	ps2sif_lock(lock, "romver");
	if (scmd_bind() == 0 &&
	    scmd_apply_retry(arg, out, SCMD_MV, &mv_sub, 1) == 0 &&
	    out[MV_MAJOR] >= 6 &&
	    scmd_apply_retry(arg, out, SCMD_REGION, NULL, 0) == 0) {
		memcpy(cache, out + 1, sizeof(cache));
		status = 0;
	}
	ps2sif_unlock(lock);
	free_page(page);
 out:
	if ((rv = status) == 0)
		memcpy(params, cache, sizeof(cache));
	up(&sem);
	return rv == 1 ? -ENOMEM : rv;
}

EXPORT_SYMBOL(ps2_region_params);

int ps2_mechacon_version(u8 *ver)
{
	static DECLARE_MUTEX(sem);
	static u8 cache[4];
	static int status = 1;		/* 1: not read yet */
	static const u8 mv_sub = 0;
	ps2sif_lock_t *lock;
	struct scmd_arg *arg;
	unsigned long page;
	u8 *out;
	int rv;

	down(&sem);
	if (status != 1)
		goto out;
	status = -ENODEV;
	if ((lock = ps2sif_getlock(PS2LOCK_CDVD)) == NULL)
		goto out;
	if ((page = __get_free_page(GFP_KERNEL)) == 0) {
		status = 1;		/* try again later */
		goto out;
	}
	arg = (struct scmd_arg *)page;
	out = (u8 *)page + 64;

	ps2sif_lock(lock, "mechaver");
	if (scmd_bind() == 0 &&
	    scmd_apply_retry(arg, out, SCMD_MV, &mv_sub, 1) == 0) {
		memcpy(cache, out, 4);
		status = 0;
	}
	ps2sif_unlock(lock);
	free_page(page);
 out:
	if ((rv = status) == 0)
		memcpy(ver, cache, 4);
	up(&sem);
	return rv == 1 ? -ENOMEM : rv;
}

EXPORT_SYMBOL(ps2_mechacon_version);

int ps2_console_id(u8 *cid)
{
	static DECLARE_MUTEX(sem);
	static u8 cache[8];
	static int status = 1;		/* 1: not read yet */
	static const u8 cid_sub = SCMD_CONSOLE_ID;
	ps2sif_lock_t *lock;
	struct scmd_arg *arg;
	unsigned long page;
	u8 *out;
	int rv;

	down(&sem);
	if (status != 1)
		goto out;
	status = -ENODEV;
	if ((lock = ps2sif_getlock(PS2LOCK_CDVD)) == NULL)
		goto out;
	if ((page = __get_free_page(GFP_KERNEL)) == 0) {
		status = 1;
		goto out;
	}
	arg = (struct scmd_arg *)page;
	out = (u8 *)page + 64;

	ps2sif_lock(lock, "conserial");
	if (scmd_bind() == 0 &&
	    scmd_apply_retry(arg, out, SCMD_MV, &cid_sub, 1) == 0) {
		memcpy(cache, out + 1, 8);
		status = 0;
	}
	ps2sif_unlock(lock);
	free_page(page);
 out:
	if ((rv = status) == 0)
		memcpy(cid, cache, 8);
	up(&sem);
	return rv == 1 ? -ENOMEM : rv;
}

EXPORT_SYMBOL(ps2_console_id);

int ps2_console_serial(u32 *serial)
{
	u8 cid[8];
	int rv;

	rv = ps2_console_id(cid);
	if (rv == 0)
		*serial = ((u32)cid[6] << 16) | ((u32)cid[5] << 8) | (u32)cid[4];
	return rv;
}

EXPORT_SYMBOL(ps2_console_serial);

/* Minimal ET_IOP_REL IRX: _start returns ((CP0_PRId & 0xff) << 2) | 1 */
static const u8 iop_prid_irx[188] = {
	0x7f, 0x45, 0x4c, 0x46, 0x01, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x80, 0xff, 0x08, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x34, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x01, 0x10, 0x00, 0x00, 0x34, 0x00, 0x20, 0x00, 0x02, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x80, 0x00, 0x00, 0x70, 0x98, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x24, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00,
	0x04, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x18, 0x00, 0x00, 0x00, 0x18, 0x00, 0x00, 0x00, 0x07, 0x00, 0x00, 0x00,
	0x10, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x78, 0x02, 0x40, 0x00, 0x00, 0x00, 0x00, 0xff, 0x00, 0x42, 0x30, 0x80, 0x10, 0x02, 0x00,
	0x08, 0x00, 0xe0, 0x03, 0x01, 0x00, 0x42, 0x34, 0xff, 0xff, 0xff, 0xff, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x18, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x01, 0x01, 0x69, 0x6f, 0x70, 0x5f, 0x70, 0x72, 0x69, 0x64, 0x00, 0x00,
};

int ps2_iop_revision(int *rev)
{
	static DECLARE_MUTEX(sem);
	static int cache;
	static int status = 1;
	int modres = 0;
	int rv;

	down(&sem);
	if (status == 1) {
		rv = ps2_load_module_buffer(iop_prid_irx, sizeof(iop_prid_irx),
					    NULL, 0, &modres);
		if (rv >= 0 && (modres & 3) == 1) {
			cache = (modres >> 2) & 0xff;
			status = 0;
		} else {
			status = rv < 0 ? rv : -EIO;
		}
	}
	if ((rv = status) == 0)
		*rev = cache;
	up(&sem);
	return rv;
}

EXPORT_SYMBOL(ps2_iop_revision);

static int scmd_close_cfg(struct scmd_arg *arg, u8 *out)
{
	int i;

	for (i = 0; i < 20; i++) {
		if (scmd_apply(arg, out, SCMD_CLOSE_CFG, NULL, 0))
			return -EIO;
		if (out[0] == 0)
			return 0;
		if (out[0] == 1) {
			set_current_state(TASK_UNINTERRUPTIBLE);
			schedule_timeout(1);
			continue;
		}
		return -EIO;
	}
	return -EIO;
}

int ps2_eegs_tvmode(void)
{
	static DECLARE_MUTEX(sem);
	static int status = 1;		/* 1: not read yet */
	static int tvmode = 0;
	static const u8 open_in[3] = { 0, 0, 2 }; /* read, config 0, 2 blocks */
	ps2sif_lock_t *lock;
	struct scmd_arg *arg;
	unsigned long page;
	u8 *out;
	u8 blk1[16];
	int rv;

	down(&sem);
	if (status != 1)
		goto out;
	status = -ENODEV;
	if ((lock = ps2sif_getlock(PS2LOCK_CDVD)) == NULL)
		goto out;
	if ((page = __get_free_page(GFP_KERNEL)) == 0) {
		status = 1;		/* try again later */
		goto out;
	}
	arg = (struct scmd_arg *)page;
	out = (u8 *)page + 64;

	ps2sif_lock(lock, "eegs");
	if (scmd_bind() == 0) {
		if (scmd_apply(arg, out, SCMD_OPEN_CFG, open_in, sizeof(open_in)) == 0) {
			if (out[0] != 0) {
				scmd_close_cfg(arg, out);
				scmd_apply(arg, out, SCMD_OPEN_CFG, open_in, sizeof(open_in));
			}
			if (out[0] == 0) {
				/* Block 0 */
				scmd_apply(arg, out, SCMD_READ_CFG, NULL, 0);
				/* Block 1 (TV system in bytes 4-5) */
				if (scmd_apply(arg, out, SCMD_READ_CFG, NULL, 0) == 0) {
					memcpy(blk1, out, 16);
					tvmode = ((blk1[4] & 0xC0) || (blk1[5] & 0x10)) ? 1 : 0;
					status = 0;
					printk(KERN_INFO "ps2eegs: TV mode %s (blk1=%02x %02x %02x %02x %02x %02x ... %02x)\n",
					       tvmode ? "PAL" : "NTSC",
					       blk1[0], blk1[1], blk1[2], blk1[3], blk1[4], blk1[5], blk1[15]);
				}
				scmd_close_cfg(arg, out);
			}
		}
	}
	ps2sif_unlock(lock);
	free_page(page);
 out:
	rv = (status == 0) ? tvmode : (status == 1 ? -ENOMEM : status);
	up(&sem);
	return rv;
}

EXPORT_SYMBOL(ps2_eegs_tvmode);
