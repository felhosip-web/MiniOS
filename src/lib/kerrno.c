#include "lib/kerrno.h"
#include "kernel/abi.h"

const char *errno_text(int code) {
    switch (-code) {
    case E_PERM:        return "a muvelet nem engedelyezett (vedett rendszerutvonal)";
    case E_NOENT:       return "nincs ilyen fajl vagy program";
    case E_INTR:        return "a muveletet megszakitottak (Ctrl+C / kill)";
    case E_IO:          return "lemezi/o hiba";
    case E_BADF:        return "ervenytelen fajlazonosito";
    case E_NOMEM:       return "nincs eleg memoria / tul sok folyamat / tul nagy program";
    case E_FAULT:       return "ervenytelen memoria-cim a rendszerhivasban";
    case E_EXIST:       return "ilyen nev mar letezik";
    case E_ISDIR:       return "ez egy konyvtar, nem fajl";
    case E_INVAL:       return "ervenytelen argumentum vagy utvonal";
    case E_MFILE:       return "tul sok nyitott fajl";
    case E_NAMETOOLONG: return "tul hosszu utvonal";
    case E_NOSYS:       return "ismeretlen rendszerhivas";
    default:            return "ismeretlen hiba";
    }
}
