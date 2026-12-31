#ifndef ABI_H
#define ABI_H
/* A felhasznaloi programok es a kernel kozotti szerzodes (int 0x80).
   Ez a fejlec nem fugg a kernel tipusaitol: a user/ programok is ezt hasznaljak.
   Hivas: EAX = szam, EBX/ECX/EDX/ESI/EDI = 1..5. argumentum. Eredmeny: EAX
   (>= 0 siker, negativ = -hibakod). */

#define SYS_EXIT    1   /* exit(kod)                      */
#define SYS_WRITE   2   /* write(fd, buf, len)            */
#define SYS_READ    3   /* read(fd, buf, len)             */
#define SYS_OPEN    4   /* open(utvonal, flagek)          */
#define SYS_CLOSE   5   /* close(fd)                      */
#define SYS_GETPID  6   /* getpid()                       */
#define SYS_SLEEP   7   /* sleep(ms)                      */
#define SYS_BRK     8   /* brk(cim): 0 = lekerdezes       */
#define SYS_YIELD   9   /* yield()                        */
#define SYS_UPTIME  10  /* uptime() -> ms                 */
#define SYS_VIDEO_INFO  11  /* video_info(): (boot_modus<<16) | aktualis_modus */
#define SYS_VIDEO_ENTER 12  /* video_enter() -> 0 (320x200/256 szin, eloter folyamat) */
#define SYS_VIDEO_EXIT  13  /* video_exit(): vissza szoveges modba (tulajdonos) */
#define SYS_VIDEO_CLEAR 14  /* video_clear(szin) */
#define SYS_VIDEO_PIXEL 15  /* video_pixel(x, y, szin) */
#define SYS_VIDEO_LINE  16  /* video_line(x1, y1, x2, y2, szin) */
#define SYS_VIDEO_RECT  17  /* video_rect(x, y, w, h, szin) */
#define SYS_VIDEO_TEXT  18  /* video_text(x, y, szoveg, szin) */

/* VGA 13h grafikus mod geometriaja ( ABI, user/ es kernel kozos ) */
#define VIDEO_WIDTH  320
#define VIDEO_HEIGHT 200
#define VIDEO_MODE_TEXT 0x03u
#define VIDEO_MODE_GFX  0x13u

#define O_CREAT     0x1 /* letrehozas, ha nincs           */
#define O_WRITE     0x2 /* irasra is megnyitva            */

/* hibakodok (a visszateresi ertek a negaltjuk) */
#define E_PERM         1
#define E_NOENT        2
#define E_INTR         4
#define E_IO           5
#define E_BADF         9
#define E_NOMEM       12
#define E_FAULT       14
#define E_EXIST       17
#define E_ISDIR       21
#define E_INVAL       22
#define E_MFILE       24
#define E_NAMETOOLONG 36
#define E_NOSYS       38

/* a felhasznaloi cimter: [USER_BASE, USER_TOP) */
#define USER_BASE   0x40000000u
#define USER_TOP    0x80000000u

#endif
