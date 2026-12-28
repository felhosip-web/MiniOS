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
