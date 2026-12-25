#ifndef LOADER_H
#define LOADER_H
#include "kernel/types.h"

#define LOADER_MAX_FILE (256 * 1024)       /* legfeljebb ekkora programfajl toltheto be */

/* Program-keresesi ut a lemezen: ha a nev '/'-t tartalmaz, azt hasznalja; kulonben
   /bin/<nev>, /app/<nev>, /<nev> sorrendben az elso ELF fajlt. 0 vagy -hibakod. */
int loader_resolve(const char *name, char *path, u32 pathsz);

/* Egesz fajl beolvasasa a csatolt MonFS-bol kmalloc-olt pufferbe (a hivo kfree-eli). */
int loader_read_file(const char *path, u32 cap, u8 **buf, u32 *size);

/* Szkript (pl. /etc/autostart) soronkent: ures sorokat es '#' megjegyzeseket kihagyja;
   minden sort egy irhato masolatban ad at a callbacknek. A vegrehajtott sorok szamat adja. */
int script_run(const u8 *text, u32 len, void (*exec)(char *line));
#endif
