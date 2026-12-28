# MonFS fsck - teljes konyvtarfa-ellenorzes es javitas

    fsck            csak ellenorzes (fa, inode-ok, bitterkep, NAPLO): minden hibat utvonallal jelez, javitasi lehetosegekkel
    fsck javit      interaktiv: hibankent te valasztod ki a javitast (1..n, 0 = kihagy, a = mind ajanlott, q = kilep)
    fsck auto       az ajanlott javitasok automatikus elvegzese
    fsck naplo          csak a naplo (journal) ellenorzese (gyors); 'fsck naplo javit' / 'fsck naplo auto' javit
    fsck naplo teszt    eles proba-tranzakcio: vegigjatssza a write-ahead naplozast a lemezen, es ellenorzi

Az ellenorzes a gyokertol bejarja a TELJES konyvtarfat (tetszoleges melyseg, iterativan, nincs rekurzio),
es az osszes inode-ot, blokkmutatot es a foglaltsagi bitterkepet. A hibas utvonalak kiirasa:
`/a/b/c/fajl`, az elerhetetlen (arva) reszfak `[arva #12]/...` alakban.

## Ellenorzott hibak es javitasi lehetosegek
| Hiba | Javitasi lehetosegek |
|---|---|
| superblock ellenorzoosszeg | ujraszamolas a csatolt superblockbol |
| superblock geometria | nem javithato automatikusan (adatmentes, formazas) |
| a gyoker nem konyvtar | uj ures gyoker; a tartalom a /lost+found-ba kerul |
| ervenytelen inode tipus | inode felszabaditasa |
| hasznalaton kivuli inode mezo (`indirect`) | nullazas |
| blokkmutato a lemezen kivulre / metaadatra mutat | mutato nullazasa (a fajl itt csonkul); mutatoblokkonkent egy hiba |
| kozos blokk (cross-link) | **masolat** a masodik tulajdonosnak (mindket fajl megmarad) / a masodik mutatojanak nullazasa |
| blokkszamlalo, hivatkozasszam, konyvtar- / fajlmeret | javitas a tenyleges ertekre |
| `.` / `..` hianyzik vagy rossz | helyreallitas (a `..` a tenyleges szulore) |
| bejegyzes szabad / ervenytelen inode-ra mutat | bejegyzes torlese |
| bejegyzes tipusa != inode tipusa | tipus javitasa |
| ervenytelen nev (ures, tul hosszu, `/`) | atnevezes `hibas_<inode>`-ra / torles |
| ketszer szereplo nev | atnevezes `nev~szam` / torles |
| ismetelt hivatkozas (hardlink, konyvtar-hurok, ketszeres `.`/`..`) | a felesleges bejegyzes torlese |
| arva inode vagy reszfa (korkoros is) | csatolas a `/lost+found`-ba `#<inode>` neven (az adat megmarad) / torles |
| foglaltsagi bitterkep (szivargas, hianyzo jeloles) | bitterkep helyreallitasa a tenyleges hasznalat szerint |

## A naplo (journal) ellenorzese
A MonFS write-ahead naplot hasznal: egy tranzakcio elobb a naploba kerul (rekordok + COMMIT), csak utana a vegleges helyere;
csatolaskor a commitolt, de be nem fejezett tranzakciot a rendszer visszajatssza. Az `fsck` ezt ellenorzi:

| Vizsgalat | Eredmeny |
|---|---|
| a naplo merete (legalabb 13 blokk egy teljes tranzakcioho) | nem javithato: ments adatot, formazz |
| minden naplo-blokk olvashato-e | olvashatatlan blokk -> a naplo uritese (ujrairas nullakkal) |
| commitolt, de nem visszajatszott tranzakcio (pl. aramkimaradas a checkpoint elott) | **naplo visszajatszasa** (a tranzakcio befejezese) |
| serult rekord a fuggoben levo tranzakcioban (ismeretlen tipus, rossz meret, a celblokk a lemezen kivul / a naploban / a superblocknal) | naplo uritese (a tranzakcio elvesz, a tobbit az fsck javitja) |
| a naplo sorszama nagyobb a superblocknal vartnal | naplo uritese |
| megszakadt, nem commitolt maradvany; regi, mar vegrehajtott tranzakcio | **nem hiba** (a kimenet jelzi az allapotot) |

A naplo javitasa mindig megelozi a tobbit, majd ujraellenorzes jon (a visszajatszas megvaltoztathatja a lemezt).
`fsck naplo teszt`: egy valtozatlan tartalmu, ket blokkos eles tranzakcio, majd a lemezen ellenorzi a naplo-rekordokat (fejlec,
sorszam, celblokk, adat, COMMIT), a checkpointot, a superblock sorszamat es hogy a visszajatszas nem talal fuggoben levo tranzakciot.

## Biztonsag
- Minden javitas **naplozott tranzakcio** (write-ahead naplo): aramkimaradas a javitas kozben sem hagy felig javitott lemezt.
- A javitas koronkent ujraellenoriz (legfeljebb 24 kor), igy a javitasok kovetkezmenyei is kezelve vannak; a bitterkepet utoljara javitja.
- Nyitott fajlok mellett csak ellenorzes fut. A kihagyott hibak nem kerdeződnek ujra, de a vegeredmenyben maradnak.
- Limit: 4096 inode, 262144 blokk (1 GB); egy konyvtarban 512 nev hasonlithato ossze duplikaciora.

## Ellenorzes (tesztek/futtat.sh, QEMU nelkul)
egeszseges 5 szintu fa (hamis riasztas nelkul); ~35 beinjektalt hibatipus (javitas utan fuggetlen ellenorzovel is konzisztens, a nem erintett
fajlok tartalma sertetlen); interaktiv mod; 15000+ veletlen metaadat-serules (mindig konvergal); aramkimaradas minden lemezirasnal a javitas kozben (148 futas);
naplo: sérült rekordok (5 tipus), sorszam-eltérés, olvasasi hiba, aramkimaradas utani fuggoben levo tranzakcio visszajatszasa, 2500 veletlen naplo-allapot, eles naplo-proba.
