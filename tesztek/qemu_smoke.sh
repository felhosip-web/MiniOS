#!/bin/bash
# Nem-interaktiv QEMU fustteszt: bootol, parancsokat futtat, ellenorzi a kimenetet.
# Hasznalat: bash tesztek/qemu_smoke.sh [disk.img]
set -euo pipefail
DISK="${1:-../build/disk.img}"
if [ ! -f "$DISK" ]; then DISK="build/disk.img"; fi
if [ ! -f "$DISK" ]; then echo "HIBA: nincs disk.img ($DISK)"; exit 1; fi

OUT="/tmp/minios_qemu_smoke_$$.log"
FIFO="/tmp/minios_qemu_smoke_$$.in"

cleanup() { rm -f "$OUT" "$FIFO"; }
trap cleanup EXIT

mkfifo "$FIFO"

# A parancsokat lassan kuldjuk, hogy a shellnek legyen ideje feldolgozni.
(
  sleep 5
  printf 'sugo\n'; sleep 2
  printf 'futtat hello\n'; sleep 4
  printf 'hatter szamol 200000\n'; sleep 2
  printf 'feladatok\n'; sleep 2
  printf 'futtat hiba nullptr\n'; sleep 4
  printf 'futtat hiba szuro\n'; sleep 5
  printf 'folyamatok\n'; sleep 2
  printf 'utemezes\n'; sleep 1
  printf 'ido\n'; sleep 1
) > "$FIFO" &

timeout 40s qemu-system-i386 \
  -drive format=raw,file="$DISK" \
  -nographic -display none -serial stdio -no-reboot -monitor none \
  < "$FIFO" > "$OUT" 2>&1 || true

wait 2>/dev/null || true

echo "--- QEMU smoke output (tail) ---"
tail -180 "$OUT" || true
echo "--- end ---"

fail() { echo "SMOKE HIBA: $1"; echo "--- full log ---"; tail -240 "$OUT" || true; exit 1; }

grep -q "minios>" "$OUT"              || fail "nincs shell prompt"
grep -q "Szia! Ez egy valodi" "$OUT"   || fail "hello program nem futott"
grep -q "\[WARN\]" "$OUT"              || fail "Ring 3 hiba nem jelent meg [WARN]-kent"
grep -q "A kernel rendben van" "$OUT"  || fail "a shell nem tert vissza hiba utan"
grep -q "a kernel nem omlott ossze" "$OUT" || fail "hiba szuro nem futott vegig"
grep -q "folyamat" "$OUT"              || fail "folyamat/parancs kimenet hianyos"

echo "QEMU smoke: OK"
