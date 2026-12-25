#include "kernel/kit.h"
#include "kernel/diskmgr.h"
#include "kernel/monfs.h"
#include "drivers/ata.h"
#include "lib/kstring.h"
#include "lib/kprintf.h"

extern void *memset(void *d, int c, u32 n);
extern void *memcpy(void *d, const void *s, u32 n);

struct mbr_part_entry {
    u8  boot_flag;
    u8  chs_start[3];
    u8  part_type;
    u8  chs_end[3];
    u32 lba_start;
    u32 lba_len;
} __attribute__((packed));

static void next_token(const char **p, char *out, int max_len) {
    while (**p == ' ') (*p)++;
    int i = 0;
    while (**p && **p != ' ' && i < max_len - 1) {
        out[i++] = *(*p)++;
    }
    out[i] = 0;
}

static void format_target_label(char *buf, int max_len, int d_idx, int p_no) {
    const struct disk_entry *d = diskmgr_get(d_idx);
    if (!d) { buf[0] = 0; return; }
    int i = 0;
    for (int k = 0; d->id_name[k] && i + 1 < max_len; k++) buf[i++] = d->id_name[k];
    if (p_no > 0 && i + 2 < max_len) {
        buf[i++] = 'p';
        buf[i++] = (char)('0' + p_no);
    }
    buf[i] = 0;
}

static int create_mbr_partition_mb(int disk_idx, u32 size_mb) {
    const struct disk_entry *d = diskmgr_get(disk_idx);
    if (!d || d->backend != DISK_BE_ATA || size_mb == 0) return -1;

    u8 mbr[512];
    if (ata_read_sectors(d->ata_idx, 0, 1, mbr) != 0) return -1;

    if (mbr[510] != 0x55 || mbr[511] != 0xAA) {
        memset(mbr, 0, sizeof(mbr));
        mbr[510] = 0x55;
        mbr[511] = 0xAA;
    }

    struct mbr_part_entry *ents = (struct mbr_part_entry *)(mbr + 0x1BE);
    int free_slot = -1;
    u32 next_start_lba = 2048u;

    for (int i = 0; i < 4; i++) {
        if (ents[i].part_type != 0 && ents[i].lba_len > 0) {
            u32 end_lba = ents[i].lba_start + ents[i].lba_len;
            if (end_lba > next_start_lba) {
                next_start_lba = (end_lba + 7u) & ~7u;
            }
        } else if (free_slot < 0) {
            free_slot = i;
        }
    }

    if (free_slot < 0) return -2;

    u32 want_sectors = (size_mb * 2048u) & ~7u;
    if (want_sectors < 64u) want_sectors = 64u;
    if ((u64)next_start_lba + want_sectors > d->total_sectors) return -3;

    memset(&ents[free_slot], 0, sizeof(ents[free_slot]));
    ents[free_slot].part_type = 0x6D;
    ents[free_slot].lba_start = next_start_lba;
    ents[free_slot].lba_len   = want_sectors;
    mbr[510] = 0x55;
    mbr[511] = 0xAA;

    if (ata_write_sectors(d->ata_idx, 0, 1, mbr) != 0) return -1;
    diskmgr_refresh_fs_info(disk_idx);
    return free_slot + 1;
}

static void cmd_meghalytoinfo(const char *arg) {
    (void)arg;
    int cnt = diskmgr_count();
    int act_d = diskmgr_active_disk();
    int act_p = diskmgr_active_part();

    if (cnt <= 0) {
        kprintf("Nincs felderitett lemez vagy blokkeszkoz.\n");
        return;
    }

    kprintf("Felderitett meghajtok (%d db):\n", cnt);
    for (int i = 0; i < cnt; i++) {
        const struct disk_entry *d = diskmgr_get(i);
        if (!d) continue;
        int is_act = (i == act_d);
        kprintf("  %s %-7s  alias: %-10s  FS: %-8s  %4u MB  %s%s\n",
                is_act ? "*" : " ",
                d->id_name,
                d->alias[0] ? d->alias : "-",
                d->fs_name,
                d->total_sectors / 2048u,
                d->model,
                (is_act && act_p == 0) ? " [CSATOLVA]" : "");

        for (int p = 0; p < d->part_count; p++) {
            const struct disk_part_info *pi = &d->parts[p];
            if (!pi->active) continue;
            int p_act = (is_act && act_p == (int)pi->part_index);
            kprintf("      -> %sp%u  FS: %-8s  %4u MB  (LBA %u..%u)%s\n",
                    d->id_name,
                    pi->part_index,
                    pi->fs_name,
                    pi->sector_count / 2048u,
                    pi->start_lba,
                    pi->start_lba + pi->sector_count - 1u,
                    p_act ? " [CSATOLVA]" : "");
        }
    }
}
COMMAND("meghalytoinfo", "", "Lemezek, aliasok, particiok es fajlrendszerek", cmd_meghalytoinfo);

static void cmd_formazas(const char *arg) {
    char tok1[32], tok2[32], tok3[32];
    const char *p = arg ? arg : "";
    next_token(&p, tok1, sizeof(tok1));
    next_token(&p, tok2, sizeof(tok2));
    next_token(&p, tok3, sizeof(tok3));

    if (streq(tok1, "-a")) {
        if (!tok2[0] || !tok3[0]) {
            kprintf("Hasznalat: formazas -a <lemez> <alias>\n");
            return;
        }
        if (diskmgr_set_alias(tok2, tok3) == 0) {
            (void)diskmgr_save_config(tok3);
            kprintf("Alias beallitva es mentve: %s -> %s\n", tok2, tok3);
        } else {
            kprintf("Ismeretlen lemez: %s\n", tok2);
        }
        return;
    }

    if (streq(tok1, "-p")) {
        u32 mb = parse_uint(tok2);
        int d_idx = tok3[0] ? diskmgr_find(tok3) : diskmgr_active_disk();
        if (mb == 0 || d_idx < 0) {
            kprintf("Hasznalat: formazas -p <meretMB> <lemez|alias>\n");
            return;
        }
        int pno = create_mbr_partition_mb(d_idx, mb);
        if (pno > 0) {
            const struct disk_entry *d = diskmgr_get(d_idx);
            kprintf("Particio letrehozva: %sp%d (%u MB)\n", d->id_name, pno, mb);
        } else {
            kprintf("Particio letrehozasi hiba (kod: %d)\n", pno);
        }
        return;
    }

    const char *target = 0;
    const char *new_alias = 0;
    if (streq(tok1, "-f")) {
        target = tok2[0] ? tok2 : 0;
        new_alias = tok3[0] ? tok3 : 0;
    } else if (tok1[0]) {
        target = tok1;
        new_alias = tok2[0] ? tok2 : 0;
    }

    int d_idx = -1, p_no = 0;
    if (target) {
        if (diskmgr_resolve_target(target, &d_idx, &p_no) != 0) {
            kprintf("Ismeretlen cel: %s\n", target);
            return;
        }
    } else {
        d_idx = diskmgr_active_disk();
        p_no  = diskmgr_active_part();
    }

    const struct disk_entry *d = diskmgr_get(d_idx);
    if (!d) { kprintf("Nincs kivalasztott lemez.\n"); return; }

    if (new_alias && new_alias[0]) {
        diskmgr_set_alias(d->id_name, new_alias);
    }

    int prev_d = diskmgr_active_disk();
    int prev_p = diskmgr_active_part();
    if (diskmgr_attach_blockdev(d_idx, p_no) != 0) {
        kprintf("Hiba a cel kivalasztasakor.\n");
        return;
    }

    char label[24];
    format_target_label(label, sizeof(label), d_idx, p_no);

    if (monfs_format(32, 8) == 0) {
        diskmgr_refresh_fs_info(d_idx);
        d = diskmgr_get(d_idx);
        if (new_alias && new_alias[0]) {
            (void)diskmgr_save_config(new_alias);
        }
        kprintf("Formazva (MO_NFS): %s%s%s\n",
                label,
                (p_no == 0 && d->alias[0]) ? " (" : "",
                (p_no == 0 && d->alias[0]) ? d->alias : "");
        if (p_no == 0 && d->alias[0]) kprintf(")");
        kprintf("\n");
    } else {
        kprintf("Hiba a formazasnal (%s).\n", label);
        diskmgr_attach_blockdev(prev_d, prev_p);
    }
}
COMMAND("formazas", "[-a|-p|-f] ...", "Formazas, particionazas es alias kapcsolokkal", cmd_formazas);

static void cmd_csatol(const char *arg) {
    char tok[32];
    const char *p = arg ? arg : "";
    next_token(&p, tok, sizeof(tok));
    if (!tok[0]) {
        kprintf("Hasznalat: csatol <lemez|particio|alias>  (pl. csatol lemez1p1)\n");
        return;
    }

    int d_idx = -1, p_no = 0;
    if (diskmgr_resolve_target(tok, &d_idx, &p_no) != 0) {
        kprintf("Nincs ilyen lemez, particio vagy alias: %s\n", tok);
        return;
    }

    if (diskmgr_attach_blockdev(d_idx, p_no) != 0) {
        kprintf("Sikertelen blokkeszkoz-kapcsolas: %s\n", tok);
        return;
    }

    char label[24];
    format_target_label(label, sizeof(label), d_idx, p_no);
    const struct disk_entry *d = diskmgr_get(d_idx);

    if (monfs_mount() == 0) {
        diskmgr_refresh_fs_info(d_idx);
        kprintf("Csatolva: %s", label);
        if (p_no == 0 && d->alias[0]) kprintf(" (%s)", d->alias);
        kprintf(" [MO_NFS]\n");
    } else {
        kprintf("Figyelem: %s kivalasztva, de meg nincs rajta MO_NFS.\n", label);
        kprintf("Formazashoz: formazas %s\n", label);
    }
}
COMMAND("csatol", "<lemez|particio|alias>", "Lemez, particio vagy alias csatolasa", cmd_csatol);
