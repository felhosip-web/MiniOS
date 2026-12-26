# MiniOS - valodi folyamatok (Ring 3) - 0.7.0

Az alkalmazasok onallo ELF programok (`user/*.c`), amelyeket a kernel sajat cimterben, Ring 3-ban futtat.

## Hasznalat
    programok                  beagyazott alkalmazasok (a /bin-be telepulnek induláskor)
    futtat hello alma korte    elopteri futtatas (a shell var; Ctrl+C leallitja)
    hatter szamol 1000000      inditas a hatterben
    folyamatok                 a folyamatok listaja (PID, nev, allapot, lapok)
    leallit <pid>              folyamat leallitasa (a feladat- es folyamat-PID azonos)
    feladatok / pidinfo <pid>  az utemezo szemszoge (a folyamatok is feladatok)
    ring3_teszt, ring3_hiba    gyors bemutatok

Hibateszt: `futtat hiba <nullptr|kernel|kernelirasa|cli|hlt|div0|int|verem|kod|hurok|szuro>`

## Felepites
| Kovetelmeny | Megvalositas |
|---|---|
| Folyamatonkenti virtualis cimter | `aspace.c`: minden folyamatnak sajat lapkonyvtara; a kernel identitas-terkepe (csak supervisor) kozos, a felhasznaloi resz (0x40000000-0x7FFFFFFF) sajat |
| Kulon kernel- es felhasznaloi verem | felhasznaloi: 16 KB, alatta lekepezetlen vedolap; kernel: a folyamat feladatanak sajat 8 KB-os vermet a TSS.esp0 adja, minden feladatvaltasnal (`task.c` horog -> `proc_switch_hook`) |
| Felhasznaloi cimek ellenorzese | `uaccess.c`: a kernel sosem dereferal felhasznaloi pointert; a folyamat lapkonyvtaran at ellenorzi (jelen van, USER, irashoz W, tartomany, tulcsordulas), elobb az egesz tartomanyt, aztan masol |
| Biztonsagos rendszerhivasok (minden felhasznaloi pointer ellenorzese **minden mellekhatas elott**) | `syscall.c`: per-folyamat fd-tabla, hosszkorlatok, negativ hibakodok, utvonal-kanonizalas a vedelem elott (`/bin`, `/boot`, `/etc` csak olvashato), a konzol-olvasas csak az elopternek |
| Hibas program elkulonitett kezelese | ring 3-bol jovo kivetel nem kernel panic: baratsagos `[WARN]` magyarazat (ok, hibas cim, EIP), a folyamat kilovese, a cimter felszabaditasa, a kernel fut tovabb; Ctrl+C / `leallit` a futo ciklust is kilovi |
| Folyamatok taskonkenti futtathatosaga | minden folyamat egy `task_create_owned` feladat: preemptiv, alszik, varakozasi sorokon var, tobb folyamat egyszerre fut |

## Rendszerhivasok (int 0x80; EAX = szam, EBX/ECX/EDX/ESI/EDI = argumentumok; eredmeny EAX, negativ = -hibakod)
exit(1) write(2) read(3) open(4) close(5) getpid(6) sleep(7) brk(8) yield(9) uptime(10) - lasd `src/kernel/abi.h`

## Uj alkalmazas
Hozz letre egy `user/nev.c` fajlt (`#include "ulib.h"`, `int main(int argc, char **argv)`), `make`, indulaskor a
`/bin/nev` utvonalra kerul, `futtat nev` indithato.

## Ismert hatarok
- 32 bites, NX nelkuli lapozas: az olvashato lap vegrehajthato is (a kod lapjai viszont nem irhatok).
- Folyamatonkent legfeljebb 256 lap (1 MB), legfeljebb 8 folyamat, 8 fd, legfeljebb 1 GB RAM (a felhasznaloi cimter 0x40000000-nal kezdodik).
- A fajlrendszernek nincsenek felhasznaloi jogai; a vedelem utvonal-alapu.
- Nincs fork/exec/pipe/signal; a Ctrl+C az elopteri folyamatot lovi ki.
- A bootolasi es futasi viselkedes QEMU-ban nem volt kiprobalva a fejlesztes soran (nincs emulator a kornyezetben); a gazdagepes tesztek (`tesztek/futtat.sh`) a cimter-, ELF-, uaccess-, rendszerhivas- es fajlrendszer-logikat fedik.

## Rendszerhivas-szabaly: elobb ellenorzes, aztan mellekhatas (0.11.1)
A `read`/`write` az egesz felhasznaloi puffert (`user_range_ok`: jelen van, USER, `read`-nel irhato, a felhasznaloi tartomanyon belul,
tulcsordulas nelkul) MINDEN mellekhatas ELOTT ellenorzi. Hibas pointernel `-E_FAULT` jon, es semmi sem tortent: a fajlpozicio nem lep
elore, nem fogy billentyu es nincs visszhang, nem kerul reszleges adat a fajlba / a kepernyore. Az `open(O_CREAT)` a fajl letrehozasa
elott ellenorzi, hogy van-e szabad fajlazonosito. (Tesztek: `tesztek/t_syscall.c`; a regi sorrendre visszaallitva a tesztek bukjak.)
