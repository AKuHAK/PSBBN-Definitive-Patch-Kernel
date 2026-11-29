/*
 *  PlayStation 2 ROM files and MECHACON region parameters
 *
 *  This file is subject to the terms and conditions of the GNU General
 *  Public License Version 2. See the file "COPYING" in the main
 *  directory of this archive for more details.
 */
#ifndef __ASM_PS2_ROMVER_H
#define __ASM_PS2_ROMVER_H

/*
 * Read the version file name ("ROMVER", "DVDIDR", ...) of rom0: (rom 0) or
 * rom1: (rom 1) into buf, up to its first control character.  Returns 0,
 * or -ENOENT (no such file) or -ENODEV (no ROM1).
 */
extern int ps2_rom_read_version(int rom, const char *name, char *buf, int len);

/*
 * Read the build timestamp from rom0:EXTINFO (first token after the 16-byte
 * header, e.g. "20030822-152237"). Returns 0, or -ENOENT/-ENODEV on error.
 */
extern int ps2_rom_read_extinfo(int rom, char *buf, int len);

/*
 * Region parameters of the MECHACON, read once and kept.  Slim consoles
 * (MECHACON 6.0 and later) only; others get -ENODEV.  Takes the CDVD lock
 * and sleeps.
 */
#define PS2_REGION_PARAMS	13
#define PS2_REGION_OSD		3	/* OSD region letter of rom0:OSDVER */
#define PS2_REGION_OSDLANG	4	/* its default language, "eng" etc. */
#define PS2_REGION_DVD		8	/* DVD player region letter */
extern int ps2_region_params(u8 *params);

/*
 * MECHACON version from S-command 0x03:00 (4 bytes: region/status, major,
 * minor, system type), read once and kept. Takes the CDVD lock and sleeps.
 */
extern int ps2_mechacon_version(u8 *ver);

/*
 * Console ID (8 bytes) from S-command 0x03:45 (ModelID in bytes 0..1,
 * serial number in bytes 4..6).
 */
extern int ps2_console_id(u8 *cid);
extern int ps2_console_serial(u32 *serial);

/*
 * IOP CP0 PRId revision (low 8 bits), read once via a tiny non-resident IRX.
 */
extern int ps2_iop_revision(int *rev);

/*
 * TV system from MECHACON Config 0 (EEGS) Block 1.
 * Returns 1 for PAL, 0 for NTSC, or negative errno on error.
 */
extern int ps2_eegs_tvmode(void);

#endif /* __ASM_PS2_ROMVER_H */
