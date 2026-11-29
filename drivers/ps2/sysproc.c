/*
 *  linux/drivers/ps2/ps2sysproc.c
 *
 *	Copyright (C) 2001  Sony Computer Entertainment Inc.
 *
 * This file is subject to the terms and conditions of the GNU General
 * Public License Version 2. See the file "COPYING" in the main
 * directory of this archive for more details.
 *
 * $Id: sysproc.c,v 1.1.2.3 2002/10/03 06:07:11 inamoto Exp $
 */


#include <linux/module.h>
#include <linux/proc_fs.h>
#include <linux/init.h>
#include <linux/types.h>
#include <linux/kernel.h>
#define INIT_PROC	(1<< 3)
static int init_flags;

/* sysvers */
#include <asm/mipsregs.h>
#include <asm/addrspace.h>
#include <asm/ps2/bootinfo.h>
#include <asm/ps2/romver.h>

/* sysconf */
#include <asm/ps2/sysconf.h>
extern int ps2_pccard_present;

#include "sysvers.h"

static const char *ver_ps1drv_rom, *ver_dvd_id, *ver_dvd_rom;
static char ver_bootrom[32];
static char ver_dvd_rom_buf[36];



static int proc_calc_metrics(char *page, char **start, off_t off,
				 int count, int *eof, int len)
{
	if (len <= off+count) *eof = 1;
	*start = page + off;
	len -= off;
	if (len>count) len = count;
	if (len<0) len = 0;
	return len;
}


static const char *ee_chip_desc(unsigned int ee_rev, unsigned int gs_rev)
{
	switch (ee_rev) {
	case 0x14: return "CXD9542GB";
	case 0x20: return "CXD9615GB";
	case 0x30:
	case 0x31: return "CXD9708GB/CXD9832GB";
	case 0x42:
		if (gs_rev == 0x1c) return "CXD9797GB/CXD9833GB";
		if (gs_rev == 0x1d) return "CXD2953AGB";
		return "Unknown";
	case 0x43: return "CXD2976GB";
	default:   return "Unknown";
	}
}

static const char *iop_chip_desc(unsigned int iop_rev, unsigned int ee_rev)
{
	switch (iop_rev) {
	case 0x15: return "CXD9553GB";
	case 0x1f: return "CXD9619GB";
	case 0x20: return "CXD9660GB";
	case 0x21: return "CXD9697GP/CXD9732GP";
	case 0x22: return "CXD9783GP";
	case 0x24: return "CXD9798GP/CXD9799GP";
	case 0x30: return (ee_rev == 0x43) ? "combined with EE" : "CXD9796GP/CXD9209GP";
	default:   return "Unknown";
	}
}

static const char *mechacon_chip_desc(unsigned int revision)
{
	if (revision >= 0x050000) {
		revision &= 0xfffeff; /* Retail and debug chips are identical */
		if (revision != 0x050607)
			revision &= 0xffff00; /* Mexico unit is unique */
	}
	switch (revision) {
	case 0x010200: return "CXP101064-605R/CXP102064-001R";
	case 0x010300: return "CXP101064-602R";
	case 0x010900: return "CXP102064-751R";
	case 0x02040a: return "CXP102064-651R";
	case 0x020501:
	case 0x020502:
	case 0x020503: return "CXP102064-702R";
	case 0x020701:
	case 0x020702:
	case 0x020703: return "CXP102064-703R";
	case 0x020900:
	case 0x020901:
	case 0x020902:
	case 0x020903:
	case 0x020904: return "CXP102064-704R";
	case 0x020d00: return "CXP102064-752R";
	case 0x020d80:
	case 0x020d81:
	case 0x020d82:
	case 0x020d01:
	case 0x020d02:
	case 0x020d03:
	case 0x020d04:
	case 0x020d05: return "CXP102064-705R";
	case 0x010700: return "CXP102064-003R/-009R";
	case 0x010780: return "CXP102064-009R";
	case 0x010800: return "CXP102064-002R";
	case 0x020000: return "CXP102064-004R";
	case 0x020200: return "CXP102064-005R";
	case 0x020600:
	case 0x020800: return "CXP102064-006R";
	case 0x020c00: return "CXP102064-007R";
	case 0x020e00: return "CXP102064-008R";
	case 0x020401: return "CXP102064-101R";
	case 0x020601: return "CXP102064-102R";
	case 0x020c01: return "CXP102064-103R";
	case 0x020e01: return "CXP102064-104R";
	case 0x020402: return "CXP102064-201R";
	case 0x020602: return "CXP102064-202R";
	case 0x020c02: return "CXP102064-203R";
	case 0x020e02: return "CXP102064-204R";
	case 0x020403: return "CXP102064-301R";
	case 0x020603: return "CXP102064-302R";
	case 0x020c03: return "CXP102064-303R";
	case 0x020e03: return "CXP102064-304R";
	case 0x030200: return "CXP103049-001GG";
	case 0x030600: return "CXP103049-002GG";
	case 0x030800: return "CXP103049-003GG";
	case 0x030001: return "CXP103049-101GG";
	case 0x030201: return "CXP103049-102GG";
	case 0x030601: return "CXP103049-103GG";
	case 0x030002: return "CXP103049-201GG";
	case 0x030202: return "CXP103049-202GG";
	case 0x030602: return "CXP103049-203GG";
	case 0x030003: return "CXP103049-301GG";
	case 0x030203: return "CXP103049-302GG";
	case 0x030603: return "CXP103049-303GG";
	case 0x030404: return "CXP103049-401GG";
	case 0x030604: return "CXP103049-402GG";
	case 0x030804: return "CXP103049-403GG";
	case 0x030605: return "CXP103049-501GG";
	case 0x050000: return "CXR706080-101GG";
	case 0x050200: return "CXR706080-102GG";
	case 0x050400: return "CXR706080-103GG";
	case 0x050600: return "CXR706080-104GG";
	case 0x050c00: return "CXR706080-105GG/CXR706F080-1GG";
	case 0x050607: return "CXR706080-106GG";
	case 0x050800: return "CXR706080-701GG";
	case 0x050a00: return "CXR706080-702GG";
	case 0x050e00: return "CXR706080-703GG";
	case 0x060000: return "CXR716080-101GG";
	case 0x060200: return "CXR716080-102GG";
	case 0x060400: return "CXR716080-103GG";
	case 0x060600: return "CXR716080-104GG";
	case 0x060800: return "CXR716080-105GG";
	case 0x060a00: return "CXR716080-106GG";
	case 0x060c00: return "CXR726080-301GB";
	default:       return "Unknown";
	}
}

static const char *model_id_desc(u16 id)
{
	switch (id) {
	case 0xd200: return "DTL-H10000";
	case 0xd201: return "SCPH-10000";
	case 0xd202: return "SCPH-15000/18000";
	case 0xd203: return "SCPH-30001";
	case 0xd204: return "SCPH-30002/R";
	case 0xd205: return "SCPH-30003/R";
	case 0xd206: return "SCPH-30004/R";
	case 0xd207: return "DTL-H30001";
	case 0xd208: return "DTL-H30002";
	case 0xd209: return "COH-H30000";
	case 0xd20a: return "SCPH-18000";
	case 0xd20b: return "COH-H31000";
	case 0xd20c: return "SCPH-30000";
	case 0xd20d: return "DTL-H30000";
	case 0xd20e: return "COH-H31100";
	case 0xd20f: return "SCPH-35001 GT";
	case 0xd210: return "SCPH-35002 GT";
	case 0xd211: return "SCPH-35003 GT";
	case 0xd212: return "SCPH-35004 GT";
	case 0xd213: return "SCPH-35000 GT";
	case 0xd214: return "SCPH-30001/R";
	case 0xd215: return "SCPH-30005 R";
	case 0xd216: return "SCPH-30006 R";
	case 0xd217: return "SCPH-39000";
	case 0xd218: return "SCPH-39001";
	case 0xd219: return "SCPH-39002";
	case 0xd21a: return "SCPH-39003";
	case 0xd21b: return "SCPH-39004";
	case 0xd21c: return "SCPH-30007 R";
	case 0xd21d: return "SCPH-37000 L";
	case 0xd21e: return "SCPH-37000 B";
	case 0xd21f: return "SCPH-39008";
	case 0xd220: return "SCPH-39000 TB";
	case 0xd221: return "SCPH-39000 RC";
	case 0xd222: return "SCPH-39006";
	case 0xd223: return "SCPH-39005";
	case 0xd224: return "SCPH-39007";
	case 0xd225: return "DTL-H10100";
	case 0xd226: return "DTL-H30100";
	case 0xd227: return "DTL-H30101";
	case 0xd228: return "DTL-H30102";
	case 0xd229: return "DTL-H30105";
	case 0xd22a: return "SCPH-39000 S";
	case 0xd22b: return "SCPH-39000 AQ";
	case 0xd22c: return "SCPH-39000 SA";
	case 0xd22d: return "SCPH-39010/N";
	case 0xd301: return "DTL-H50000";
	case 0xd302: return "DTL-H50001";
	case 0xd303: return "DTL-H50002";
	case 0xd304: return "DTL-H50009";
	case 0xd31e: return "DTL-H70002";
	case 0xd31f: return "DTL-H70011S";
	case 0xd322: return "DTL-H75000";
	case 0xd323: return "DTL-H77000";
	case 0xd324: return "DTL-H79000";
	case 0xd325: return "DTL-H90000";
	case 0xd326: return "DTL-H90000";
	case 0xd380: return "DESR-7000";
	case 0xd381: return "DESR-5000";
	case 0xd382: return "DESR-7100";
	case 0xd383: return "DESR-5100";
	case 0xd384: return "DESR-5100/S";
	case 0xd385: return "DESR-7500";
	case 0xd386: return "DESR-5500";
	case 0xd387: return "DESR-7700";
	case 0xd388: return "DESR-5700";
	case 0xd401: return "SCPH-50001/N";
	case 0xd402: return "SCPH-50010/N";
	case 0xd403: return "SCPH-50000";
	case 0xd404: return "SCPH-50000 MB/NH";
	case 0xd405: return "SCPH-50002";
	case 0xd406: return "SCPH-50003";
	case 0xd407: return "SCPH-50004";
	case 0xd408: return "SCPH-50002 SS";
	case 0xd409: return "SCPH-50003 SS";
	case 0xd40a: return "SCPH-50004 SS";
	case 0xd40b: return "SCPH-50001";
	case 0xd40c: return "SCPH-50005/N";
	case 0xd40d: return "SCPH-50006";
	case 0xd40e: return "SCPH-50007";
	case 0xd40f: return "SCPH-50008";
	case 0xd411: return "SCPH-50000 NB";
	case 0xd412: return "SCPH-50000 TSS";
	case 0xd413: return "SCPH-55000 GU";
	case 0xd414: return "SCPH-55000 GT";
	case 0xd415: return "SCPH-50009 SS";
	case 0xd416: return "SCPH-50003 AQ";
	case 0xd417: return "SCPH-55005 GT/N";
	case 0xd418: return "SCPH-55006 GT";
	case 0xd419: return "SCPH-55007 GT";
	case 0xd41a: return "SCPH-50008 SS";
	case 0xd41b: return "SCPH-50004 AQ";
	case 0xd41c: return "SCPH-50005 SS/N";
	case 0xd41d: return "SCPH-50005 AQ/N";
	case 0xd41e: return "SCPH-50000 CW";
	case 0xd41f: return "SCPH-50000 SA";
	case 0xd420: return "SCPH-50004 SS";
	case 0xd422: return "SCPH-50002 SS";
	case 0xd423: return "SCPH-50003 SS";
	case 0xd424: return "SCPH-50000 PW";
	case 0xd425: return "SCPH-50011";
	case 0xd426: return "SCPH-70004";
	case 0xd427: return "SCPH-70003";
	case 0xd428: return "SCPH-70002";
	case 0xd429: return "SCPH-70011";
	case 0xd42a: return "SCPH-70012";
	case 0xd42b: return "SCPH-70000";
	case 0xd42c: return "SCPH-70005";
	case 0xd42d: return "SCPH-70006";
	case 0xd42e: return "SCPH-70007";
	case 0xd42f: return "SCPH-70000 GT";
	case 0xd430: return "SCPH-70008";
	case 0xd431: return "SCPH-70002 SS";
	case 0xd432: return "SCPH-70003 SS";
	case 0xd433: return "SCPH-70004 SS";
	case 0xd434: return "SCPH-70008 SS";
	case 0xd435: return "SCPH-70001";
	case 0xd436: return "SCPH-70010";
	case 0xd437: return "SCPH-70000 CW";
	case 0xd438: return "SCPH-70003 SS";
	case 0xd439: return "SCPH-70000 SS";
	case 0xd43a: return "SCPH-70008 SS";
	case 0xd43b: return "SCPH-75001";
	case 0xd43c: return "SCPH-75002";
	case 0xd43d: return "SCPH-75003";
	case 0xd43e: return "SCPH-75004";
	case 0xd43f: return "SCPH-75000 SSS";
	case 0xd440: return "SCPH-75002 SS";
	case 0xd441: return "SCPH-75003 SS";
	case 0xd442: return "SCPH-75004 SS";
	case 0xd443: return "SCPH-75000";
	case 0xd444: return "SCPH-75000 CW";
	case 0xd445: return "SCPH-75006";
	case 0xd446: return "SCPH-75007";
	case 0xd447: return "SCPH-75005";
	case 0xd448: return "SCPH-75010";
	case 0xd449: return "SCPH-75000 FF";
	case 0xd44c: return "SCPH-75008";
	case 0xd44d: return "SCPH-75008 SS";
	case 0xd44e: return "SCPH-77001";
	case 0xd44f: return "SCPH-77002";
	case 0xd450: return "SCPH-77003";
	case 0xd451: return "SCPH-77004";
	case 0xd452: return "SCPH-77002 SS";
	case 0xd453: return "SCPH-77003 SS";
	case 0xd454: return "SCPH-77004 SS";
	case 0xd455: return "SCPH-77000";
	case 0xd456: return "SCPH-77000 CW";
	case 0xd457: return "SCPH-77005";
	case 0xd458: return "SCPH-77006";
	case 0xd459: return "SCPH-77007";
	case 0xd45a: return "SCPH-77008";
	case 0xd45b: return "SCPH-77010";
	case 0xd45c: return "SCPH-77008 SS";
	case 0xd45d: return "SCPH-77001 SS";
	case 0xd45e: return "SCPH-77003 PK";
	case 0xd45f: return "SCPH-77004 PK";
	case 0xd460: return "SCPH-77008 PK";
	case 0xd461: return "SCPH-77000 SS";
	case 0xd462: return "SCPH-77000 PK";
	case 0xd464: return "SCPH-77002 PK";
	case 0xd465: return "SCPH-79001";
	case 0xd466: return "SCPH-79000";
	case 0xd467: return "SCPH-79000 CW";
	case 0xd468: return "SCPH-79002";
	case 0xd469: return "SCPH-79001 SS";
	case 0xd46a: return "SCPH-79005";
	case 0xd46b: return "SCPH-79006";
	case 0xd46c: return "SCPH-79007";
	case 0xd46d: return "SCPH-79000 SS";
	case 0xd46e: return "SCPH-79003";
	case 0xd46f: return "SCPH-79004";
	case 0xd470: return "SCPH-79010";
	case 0xd471: return "SCPH-79003 SS";
	case 0xd472: return "SCPH-79004 SS";
	case 0xd473: return "SCPH-79008";
	case 0xd474: return "SCPH-79001 CW";
	case 0xd475: return "SCPH-90000";
	case 0xd476: return "SCPH-90000 CW";
	case 0xd477: return "SCPH-90000 SS";
	case 0xd478: return "SCPH-90006";
	case 0xd479: return "SCPH-90006 CW";
	case 0xd47a: return "SCPH-90006 SS";
	case 0xd47b: return "SCPH-90005";
	case 0xd47c: return "SCPH-90005 CW";
	case 0xd47d: return "SCPH-90005 SS";
	case 0xd47e: return "SCPH-90007";
	case 0xd47f: return "SCPH-90007 CW";
	case 0xd480: return "SCPH-90007 SS";
	case 0xd481: return "SCPH-90001";
	case 0xd482: return "SCPH-90001 SS";
	case 0xd483: return "SCPH-90004";
	case 0xd484: return "SCPH-90004 SS";
	case 0xd485: return "SCPH-90002";
	case 0xd486: return "SCPH-90003";
	case 0xd487: return "SCPH-90005 CR";
	case 0xd488: return "SCPH-90006 CR";
	case 0xd489: return "SCPH-90007 CR";
	case 0xd48a: return "SCPH-90010";
	case 0xd48b: return "SCPH-90000 CR";
	case 0xd48c: return "SCPH-90008";
	case 0xd48d: return "SCPH-90008 SS";
	case 0xd48e: return "SCPH-90008 CR";
	case 0xd48f: return "PX300-1";
	case 0xd490: return "PX300-2";
	case 0xd491: return "SCPH-90010 CR";
	default:     return NULL;
	}
}

int get_ps2sysvers(char *page, char **start, off_t off,
				 int count, int *eof, void *data)
{
        int len;
        u8 mv[4];
        u8 cid[8];
        u32 serial;
        u16 model_id;
        const char *model_name;
        unsigned int ee_rev, gs_rev, mecha_rev;
        int iop_rev;
        char ver_mechacon[64];
        char ver_serial[16];
        char ver_ee[48];
        char ver_iop[48];

        if (ps2_mechacon_version(mv) == 0) {
                mecha_rev = ((unsigned int)mv[1] << 16) |
                            ((unsigned int)mv[2] << 8) |
                            (unsigned int)(mv[0] & 0x7f);
                sprintf(ver_mechacon, "%d.%02d_%x (%s)",
                        mv[1], mv[2], mv[0] & 0x7f,
                        mechacon_chip_desc(mecha_rev));
        } else {
                ver_mechacon[0] = '\0';
        }

        model_name = ps2_bootinfo->ver_model;
        if (ps2_console_id(cid) == 0) {
                const char *by_id;
                model_id = (u16)cid[0] | ((u16)cid[1] << 8);
                by_id = model_id_desc(model_id);
                if (by_id != NULL)
                        model_name = by_id;
                serial = ((u32)cid[6] << 16) | ((u32)cid[5] << 8) | (u32)cid[4];
                if (serial != 0)
                        sprintf(ver_serial, "%07u", serial);
                else
                        strcpy(ver_serial, "-");
        } else {
                strcpy(ver_serial, "-");
        }

        ee_rev = read_32bit_cp0_register(CP0_PRID) & 0xff;
        gs_rev = (unsigned int)((*(volatile u64 *)KSEG1ADDR(0x12001000) >> 16) & 0xff);
        sprintf(ver_ee, "%u.%02u (%s)", ee_rev >> 4, ee_rev & 0xf,
                ee_chip_desc(ee_rev, gs_rev));

        if (ps2_iop_revision(&iop_rev) == 0)
                sprintf(ver_iop, "%u.%02u (%s)", (iop_rev >> 4) & 0xf, iop_rev & 0xf,
                        iop_chip_desc((unsigned int)iop_rev, ee_rev));
        else
                strcpy(ver_iop, "-");

	sprintf(page,
		"MODELNAME=\"%s\"\n"
		"PS1DRVROMVERSION=\"%s\"\n"
		"PS1DRVHDDVERSION=\"%s\"\n"
		"PS1DRVPATH=\"%s\"\n"
		"VM=\"%s\"\n"
		"RB=\"%s\"\n"
		"DVDIDCHAR=\"%s\"\n"
		"DVDROMVERSION=\"%s\"\n"
		"DVDHDDVERSION=\"%s\"\n"
		"DVDPATH=\"%s\"\n"
		"MECHACON=\"%s\"\n"
		"BOOTROM=\"%s\"\n"
		"SERIAL=\"%s\"\n"
		"EE=\"%s\"\n"
		"IOP=\"%s\"\n",
		model_name,
		ver_ps1drv_rom,
		ps2_bootinfo->ver_ps1drv_hdd,
		ps2_bootinfo->ver_ps1drv_path,
		ps2_bootinfo->ver_vm,
		ps2_bootinfo->ver_rb,
		ver_dvd_id,
		ver_dvd_rom,
		ps2_bootinfo->ver_dvd_hdd,
		ps2_bootinfo->ver_dvd_path,
		ver_mechacon,
		ver_bootrom,
		ver_serial,
		ver_ee,
		ver_iop);
	
	len = strlen(page);
	return proc_calc_metrics(page, start, off, count, eof, len);
}


int get_ps2sysconf(char *page, char **start, off_t off,
				 int count, int *eof, void *data)
{
        int len;
        int tvmode = ps2_eegs_tvmode();

        if (tvmode < 0)
                tvmode = 0;

	sprintf(page,
		"EXDEVICE=0x%04x\n"
		"RGBYC=%d\n"
		"SPDIF=%d\n"
		"ASPECT=%d\n"
		"LANGUAGE=%d\n"
		"TIMEZONE=%d\n"
		"SUMMERTIME=%d\n"
		"DATENOTATION=%d\n"
		"TIMENOTATION=%d\n"
		"TVMODE=%d\n",
		ps2_pccard_present,
		ps2_sysconf->video,
		ps2_sysconf->spdif,
		ps2_sysconf->aspect,
		ps2_sysconf->language,
		ps2_sysconf->timezone,
		ps2_sysconf->summertime,
		ps2_sysconf->datenotation,
		ps2_sysconf->timenotation,
		tvmode);

	len = strlen(page);
	return proc_calc_metrics(page, start, off, count, eof, len);
}


int __init ps2sysproc_init(void)
{
	ver_ps1drv_rom = ps2_bootinfo->ver_ps1drv_rom;
	ver_dvd_id = ps2_bootinfo->ver_dvd_id;
	ver_dvd_rom = ps2_bootinfo->ver_dvd_rom;
	ps2sysvers_fixup(&ver_ps1drv_rom, &ver_dvd_id, &ver_dvd_rom);
	if (ps2_rom_read_version(0, "ROMVER", ver_bootrom, sizeof(ver_bootrom)))
		ver_bootrom[0] = '\0';
	else {
		char extinfo[24];
		if (strlen(ver_bootrom) > 6 &&
		    !ps2_rom_read_extinfo(0, extinfo, sizeof(extinfo))) {
			char tmp[32];
			sprintf(tmp, "%.6s (%s)", ver_bootrom, extinfo);
			strncpy(ver_bootrom, tmp, sizeof(ver_bootrom) - 1);
			ver_bootrom[sizeof(ver_bootrom) - 1] = '\0';
		}
	}
	if (ver_dvd_rom != NULL && *ver_dvd_rom != '\0' &&
	    strcmp(ver_dvd_rom, "na") != 0) {
		char extinfo[24];
		if (!ps2_rom_read_extinfo(1, extinfo, sizeof(extinfo))) {
			sprintf(ver_dvd_rom_buf, "%.12s (%s)", ver_dvd_rom, extinfo);
			ver_dvd_rom = ver_dvd_rom_buf;
		}
	}

#ifdef CONFIG_PROC_FS
	create_proc_read_entry("ps2sysvers", 0, 0, get_ps2sysvers, NULL);
	create_proc_read_entry("ps2sysconf", 0, 0, get_ps2sysconf, NULL);
	init_flags |= INIT_PROC;
#endif
	return 0;
}

void
ps2sysproc_cleanup(void)
{
#ifdef CONFIG_PROC_FS
	if (init_flags & INIT_PROC)
		remove_proc_entry("ps2sysvers", NULL);
		remove_proc_entry("ps2sysconf", NULL);
	init_flags &= ~INIT_PROC;
#endif
}

module_init(ps2sysproc_init);
module_exit(ps2sysproc_cleanup);

MODULE_AUTHOR("Sony Computer Entertainment Inc.");
MODULE_DESCRIPTION("PlayStation 2 System proc");
MODULE_LICENSE("GPL");

