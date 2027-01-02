#!/bin/bash
# Tests dist/flycast-pogue with small discs of its own (tests/images.py, disc.c): no games, no window anybody sees, no sound. About half a minute.
# usage: tests/run.sh    SLOWER=N gives everything N times as long. What it made stays in build/tests/ to look at.
cd "$(dirname "$0")/.." || exit 1
work=$PWD/build/tests program=${FLYCAST_POGUE:-$PWD/dist/flycast-pogue} slower=${SLOWER:-1} failed=0 passed=0
rm -rf "$work"; mkdir -p "$work/discs"
# no way to the real desktop, its D-Bus or its speakers, whatever a driver tries
export XDG_RUNTIME_DIR=$work/run; mkdir -m 700 "$XDG_RUNTIME_DIR"
export WAYLAND_DISPLAY=/nonexistent DBUS_SESSION_BUS_ADDRESS=unix:path=/nonexistent PIPEWIRE_REMOTE=none PULSE_SERVER=unix:/nonexistent ALSA_CONFIG_PATH=/nonexistent
unset DISPLAY XAUTHORITY
# nor to a real controller: only the scripts' own
export SDL_GAMECONTROLLER_IGNORE_DEVICES_EXCEPT=0xffff/0xffff
# The processor draws, with few threads for each of the many copies. A real card's driver can be held up by other programs for longer
# than anything here takes
mkdir "$work/egl"; cp /usr/share/glvnd/egl_vendor.d/*mesa*.json "$work/egl/" 2> /dev/null && export __EGL_VENDOR_LIBRARY_DIRS=$work/egl
for each in /usr/share/vulkan/icd.d/lvp*.json; do [ -e "$each" ] && export VK_DRIVER_FILES=$each; done # gamescope's
export LIBGL_ALWAYS_SOFTWARE=1 LP_NUM_THREADS=2 __GLX_VENDOR_LIBRARY_NAME=mesa
python3 tests/images.py "${DISC_PROGRAM:-build/disc.bin}" "$work/discs" || exit 1
command -v chdman > /dev/null && chdman createcd -i "$work/discs/sheet/Sheet (Japan).cue" -o "$work/discs/packed.chd" > /dev/null 2>&1
before=$(cd "$work/discs" && find . | sort | xargs -d '\n' stat -c '%n %s %Y' | sha256sum)
ok() { passed=$((passed + 1)); }
bad() { failed=$((failed + 1)); echo "FAILED: $1"; }
# a value in JSON: json FILE EXPRESSION
json() { python3 -I -c 'import json, sys
d = json.load(open(sys.argv[1]))
print(eval(sys.argv[2]))' "$1" "$2" 2>&1 | tail -1; }
info() { # PATH EXPRESSION EXPECTED
    timeout $((30 * slower)) "$program" info "$work/discs/$1" > "$work/info.json" 2> /dev/null
    local got; got=$(json "$work/info.json" "$2")
    [ "$got" = "$3" ] && ok || bad "info $1: $2 is $got, not $3"
}
info "Test Game (Europe)/Test Game (Europe).gdi" 'd[0]["name"], d[0]["serial"], d[0]["region"], d[0]["system"], len(d)' "('TEST GAME', 'T-99901', 'Europe', 'dreamcast', 1)"
info "Test Game (Europe)" 'd[0]["path"].split("/")[-1], len(d)' "('Test Game (Europe).gdi', 1)"
info flat/Flat.gdi 'd[0]["serial"]' T-99902
info "sheet/Sheet (Japan).cue" 'd[0]["serial"], d[0]["region"]' "('T-99903', 'Japan')"
info home.cdi 'd[0]["serial"], d[0]["needs_bios"]' "('T-99904', False)"
[ -f "$work/discs/packed.chd" ] && info packed.chd 'd[0]["serial"]' T-99903
info whole.chd 'd[0]["serial"]' T-99907
info old.chd 'd[0]["serial"]' T-99908
info set 'len(d), len(d[0]["discs"]), d[0]["disc_count"]' "(1, 2, 2)"
info "set/Two Discs (USA) (Disc 2)/Two Discs (USA) (Disc 2).gdi" '[x.split("(")[-1] for x in d[0]["discs"]]' "['Disc 1).gdi', 'Disc 2).gdi']"
info list/both.m3u 'len(d[0]["discs"])' 2
info known 'd[0]["name"] == "A NAME OF ITS OWN", d[0]["id"]' "(False, 'MK51035')"
info nothing 'd' "[]"
for each in cut:damaged short:damaged empty:damaged other:damaged gone:damaged many:damaged noise:not-dreamcast text:not-dreamcast nothing-here:missing; do
    info "odd/${each%:*}.gdi" 'd["error"]["code"]' "${each#*:}"
done
for each in gone.cue:damaged cd.cue:not-dreamcast noise.chd:damaged names.chd:damaged tracks.chd:damaged itself.chd:damaged circle.chd:damaged noise.cdi:damaged loop.m3u:damaged bare.cue:damaged; do info "odd/${each%:*}" 'd["error"]["code"]' "${each#*:}"; done
# one that ends in the middle of a name isn't read for ever
for each in open.gdi open.cue; do
    got=$(python3 -I -c 'import json, resource, subprocess, sys
said = subprocess.run(sys.argv[1:], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL).stdout
print(json.loads(said)["error"]["code"], resource.getrusage(resource.RUSAGE_CHILDREN).ru_maxrss < 500000)' "$program" info "$work/discs/odd/$each" 2>&1 | tail -1)
    [ "$got" = "damaged True" ] && ok || bad "info odd/$each: $got (whether with little memory), not damaged True"
done
id=$("$program" info "$work/discs/Test Game (Europe)" | sed -n 's/.*"id": "\(.*\)".*/\1/p')
[ "$("$program" saves "$work/discs/Test Game (Europe)" | tr -d ' \n')" = "{\"saves\":[\"cards/$id\"],\"shared\":false}" ] && ok || bad saves
[ "$("$program" saves "$work/discs/Test Game (Europe)" --set memory_cards=shared | tr -d ' \n')" = "{\"saves\":[\"cards/shared\"],\"shared\":true}" ] && ok || bad "saves, shared"

"$program" update now 2> /dev/null; [ $? = 2 ] && ok || bad "update takes nothing else"
mkdir -p "$work/pogue/a/runtime"; cp "$program" "$work/pogue/a/runtime/flycast-pogue"
got=$("$work/pogue/a/runtime/flycast-pogue" update 2>&1); [ "$? $got" = "1 flycast-pogue: this one belongs to Pogue, which updates it" ] && ok || bad "update of Pogue's own copy: $got"
# play NAME PATH EXPECTED-STATUS [OPTION...] < SCRIPT, whose @ is the test's own folder
play() {
    local name=$1 path=$2 status=$3; shift 3
    local dir=$work/$name; mkdir -p "$dir"; sed "s#@#$dir/#g" > "$dir/script"
    env SDL_VIDEO_DRIVER=offscreen SDL_AUDIO_DRIVER=dummy HOME="$dir" FLYCAST_POGUE_DATA="${DATA:-$dir/data}" LATE_FILE="$dir/late" \
        FLYCAST_POGUE_SCRIPT="$dir/script" $DESKTOP timeout -k 5 $((150 * slower)) env ${PRELOAD:+LD_PRELOAD="$PRELOAD"} "$program" launch "$path" --windowed "$@" > "$dir/out" 2> "$dir/err"
    local got=$?
    [ $got = "$status" ] && ok || bad "$name: exit status $got, not $status: $(cat "$dir/err" | head -3)"
    [ $got = "$status" ] # for one in the background, whose counting is lost
}
code() { local got; got=$(json "$work/$1/out" 'd["error"]["code"]'); [ "$got" = "$2" ] && ok || bad "$1: code $got, not $2"; }
colour() { python3 -I - "$@" <<'P'
# the colour in the middle of a PNG, as red green blue; of two, whether their right halves are the same, and not of one colour
import struct, sys, zlib
def picture(path, part):
    data = open(path, "rb").read()
    width, height, depth, kind = struct.unpack(">IIBB", data[16:26])
    at, packed = 8, b""
    while at < len(data):
        size, name = struct.unpack(">I4s", data[at:at + 8])
        if name == b"IDAT": packed += data[at + 8:at + 8 + size]
        at += size + 12
    each = {2: 3, 6: 4}[kind]
    rows, before, all = zlib.decompress(packed), bytes(width * each), []
    for y in range(int(height * part)):
        how, row = rows[y * (width * each + 1)], bytearray(rows[y * (width * each + 1) + 1:(y + 1) * (width * each + 1)])
        for i in range(len(row)):
            a, b, c = row[i - each] if i >= each else 0, before[i], before[i - each] if i >= each else 0
            p = a + b - c
            near = min((abs(p - a), 0, a), (abs(p - b), 1, b), (abs(p - c), 2, c))[2]
            row[i] = row[i] + [0, a, b, (a + b) // 2, near][how] & 255
        before = row
        all.append(bytes(row[width // 2 * each:]))
    return each, all
if len(sys.argv) > 2:
    one, two = (picture(path, 1)[1] for path in sys.argv[1:])
    print("same" if one == two and len(set(one)) > 1 else "different")
else:
    each, rows = picture(sys.argv[1], 0.51)
    print(*rows[-1][:3])
P
}
red() { # the test program's screen
    local red blue; read -r red _ blue <<< "$(colour "$work/$1.png" 2> /dev/null)"; [ "${red:-0}" -gt 200 ] && [ "$blue" -lt 60 ] && ok || bad "$1 isn't the program's picture"
}
log() { grep -q "$2" "$work/$1/data/log.txt" && ok || bad "$1: no \"$2\" in log.txt"; }
game="$work/discs/Test Game (Europe)/Test Game (Europe).gdi"

{ passed=0 failed=0
play starts "$game" 0 --title "A Game" <<'S'
fast on
296 shot @1.png
300 save 3
400 shot @2.png
710 load 3
730 shot @3.png
740 quit
S
# the program's screen is red with some green, and more green later; a state goes back
read -r red green blue <<< "$(colour "$work/starts/1.png")"; read -r _ later _ <<< "$(colour "$work/starts/2.png")"
read -r _ back _ <<< "$(colour "$work/starts/3.png")"
[ "$red" -gt 240 ] && [ "$blue" -lt 60 ] && [ "$later" != "$green" ] && ok || bad "the picture: $red $green $blue, then $later"
[ $((back - green)) -ge -12 ] && [ $((back - green)) -le 12 ] && ok || bad "a loaded state's picture: $back, not about $green"
# Presses are short, as the menu repeats one that is held. Mesa's software OpenGL, if it is that, needn't draw here (LP_NO_RAST)
LP_NO_RAST=true play menu "$game" 0 --title "A Game" <<'S'
fast on
510 menu
530 press down 2
540 press down 2
550 press down 2
560 press down 2
570 press down 2
580 press a 2
610 window @menu.png
620 press b 2
650 quit
S
# two thirds of the 768 lines of SDL's offscreen display, and one title bar of 32
size=$(python3 -I -c 'import struct, sys; print(*struct.unpack(">II", open(sys.argv[1], "rb").read()[16:24]))' "$work/menu/menu.png")
[ "$size" = "682 544" ] && ok || bad "the window is $size, not 682 544"
[ "$(find "$work/menu" -name 'A Game *.png' | wc -l)" = 1 ] && ok || bad "the menu's screenshot"
[ -s "$work/starts/data/states/$id/slot3.state" ] && ok || bad "no state's file"
[ "$(stat -c %s "$work/starts/data/cards/$id/vmu1.bin" 2> /dev/null || echo none)" = none ] && ok || bad "a card nothing was saved to"
echo "$passed $failed" > "$work/1.count"; }  > "$work/1.log" 2>&1 &

{ passed=0 failed=0
play options "$game" 0 --set widescreen=on --set texture_filter=xbrz --set transparency=fast --set cable=composite --set language=french --set region=europe \
    --set screen=sharp --set show_fps=on --set vmu_screen=off --set rumble=off --set network=off <<'S'
fast on
500 shot @1.png
510 term
S
red "options/1"; log options "told to end"
play exact "$game" 0 --set transparency=exact <<'S'
fast on
500 shot @1.png
510 quit
S
red "exact/1"
LP_NO_RAST=true play change "$work/discs/set/Two Discs (USA) (Disc 1)/Two Discs (USA) (Disc 1).gdi" 0 <<'S'
fast on
300 disc 2
400 save 1
410 disc 1
500 load 1
510 quit
S
log change "disc: 2 of 2"; log change "state 1: loaded"
LP_NO_RAST=true play second "$work/discs/set/Two Discs (USA) (Disc 2)/Two Discs (USA) (Disc 2).gdi" 0 <<< "1 quit"
for f in flat/Flat.gdi "sheet/Sheet (Japan).cue" packed.chd whole.chd home.cdi; do
    [ -e "$work/discs/$f" ] || continue
    play "kind-${f##*.}-${f%%/*}" "$work/discs/$f" 0 <<< "fast on
300 shot @1.png
301 quit"
    red "kind-${f##*.}-${f%%/*}/1"
done
# a game that asks for more than there is: green, if nothing but its own memory came to harm
play asks "$work/discs/asks/Asks.gdi" 0 <<< "fast on
300 shot @1.png
301 quit"
read -r red green blue <<< "$(colour "$work/asks/1.png" 2> /dev/null)"
[ "${green:-0}" -gt 200 ] && [ "$red" -lt 60 ] && [ "$blue" -lt 60 ] && ok || bad "asks/1 is $red $green $blue: a black square in build/tests/asks/1.png for each that went well"
# what the graphics chip draws: in red fog, in none, and in green fog; the same with and without the memory unit's screen above
# it, which decides whether the picture is copied
for each in on off; do
    play "draws-$each" "$work/discs/draws/Draws.gdi" 0 --set vmu_screen=$each <<< "fast on
80 shot @1.png
180 shot @2.png
580 shot @3.png
581 quit"
    got=$(for shot in 1 2 3; do colour "$work/draws-$each/$shot.png"; done 2> /dev/null | tr '\n' ,)
    [ "$got" = "255 0 0,0 0 255,0 255 0," ] && ok || bad "draws-$each: $got"
done
for shot in 1 2 3; do got=$(colour "$work/draws-on/$shot.png" "$work/draws-off/$shot.png"); [ "$got" = same ] && ok || bad "draws, $shot: $got with and without the memory unit's screen"; done
# one whose program is too short to start: the console switches off, and nothing crashes
play small "$work/discs/small/Small.gdi" 0 <<< "600 quit"
log small "Boot file too small"; log small "the console is off"
# what is saved is there the next time, and in one unit for all if that is wanted
DATA=$work/keeps LP_NO_RAST=true play saves-1 "$game" 0 <<< "fast on
200 press b 4
260 quit"
first=$(sha256sum < "$work/keeps/cards/$id/vmu1.bin")
DATA=$work/keeps LP_NO_RAST=true play saves-2 "$game" 0 <<< "fast on
200 quit"
[ "$(stat -c %s "$work/keeps/cards/$id/vmu1.bin")" = 131072 ] && [ "$(sha256sum < "$work/keeps/cards/$id/vmu1.bin")" = "$first" ] && ok || bad "a memory unit that isn't kept"
LP_NO_RAST=true play shared "$game" 0 --set memory_cards=shared <<< "fast on
200 press b 4
260 quit"
[ -s "$work/shared/data/cards/shared/vmu1.bin" ] && ok || bad "no shared memory unit"
echo "$passed $failed" > "$work/2.count"; } > "$work/2.log" 2>&1 &

# which of these made-up graphics cards is taken: cards NAME "ADDRESS VENDOR DRIVER FIRST"... then the game's options in CARDS
cards() {
    local name=$1 each address vendor driver first; shift
    for each; do
        read -r address vendor driver first <<< "$each"
        mkdir -p "$work/pci-$name/$address/drm/renderD250"; ln -s "/drivers/$driver" "$work/pci-$name/$address/driver"
        echo 0x030000 > "$work/pci-$name/$address/class"; echo "$vendor" > "$work/pci-$name/$address/vendor"; echo "$first" > "$work/pci-$name/$address/boot_vga"
    done
    # no real card's driver is asked to draw: which one is written down before that
    FLYCAST_POGUE_PCI=$work/pci-$name play "card-$name" "$game" 0 $CARDS <<< "3 quit"
}
chosen() { local got; got=$(sed -n 's/^graphics card: \(.*\) chosen.*/\1/p' "$work/card-$1/data/log.txt" | head -1); [ "$got" = "$2" ] && ok || bad "card $1: $got chosen, not $2"; }
intel="0000:00:02.0 0x8086 i915 1" nvidia="0000:01:00.0 0x10de nvidia 0" amd="0000:03:00.0 0x1002 amdgpu 0" arc="0000:04:00.0 0x8086 xe 0"
{ passed=0 failed=0
unset DRI_PRIME __NV_PRIME_RENDER_OFFLOAD __GLX_VENDOR_LIBRARY_NAME __EGL_VENDOR_LIBRARY_FILENAMES
CARDS= cards auto "$intel" "$nvidia"; chosen auto 0000:01:00.0
CARDS="--set graphics_card=fast" cards fast "$intel" "$amd"; chosen fast 0000:03:00.0
CARDS="--set graphics_card=saving" cards saving "$nvidia" "$intel"; chosen saving 0000:00:02.0
CARDS= cards arc "$intel" "$arc"; chosen arc 0000:04:00.0
CARDS= cards one "$intel"; chosen one ""
DRI_PRIME=1 CARDS= cards told "$intel" "$nvidia"; chosen told ""
log card-told "left to DRI_PRIME=1"
# a driver that crashes as the game starts: the next card, then the desktop's choice, and only then the end
FLYCAST_POGUE_PCI=$work/pci-auto play card-crash "$game" 139 <<< "0 crash"; code card-crash crashed
got=$(sed -n 's/^graphics card: \(.*\) chosen.*/\1/p; s/^graphics card: \(left.*\)/\1/p' "$work/card-crash/data/log.txt" | tr '\n' ,)
[ "$got" = "0000:01:00.0,0000:00:02.0,left to the desktop," ] && ok || bad "after a crash: $got"
echo "$passed $failed" > "$work/4.count"; } > "$work/4.log" 2>&1 &

{ passed=0 failed=0
LP_NO_RAST=true play crash "$game" 139 <<< "10 crash"; code crash crashed
play other "$work/discs/odd/cd.cue" 1 <<< "1 quit"; code other not-dreamcast
play cut "$work/discs/odd/cut.gdi" 1 <<< "1 quit"; code cut damaged
play several "$work/discs" 1 <<< "1 quit"; code several several-games
play setting "$game" 1 --set resolution=99 <<< "1 quit"; code setting bad-setting
play setting2 "$game" 1 --set nothing=1 <<< "1 quit"; code setting2 bad-setting
play player "$game" 1 --player keyboard=9 <<< "1 quit"; code player bad-player
play bios "$game" 1 --bios "$work/discs/odd/noise.bin" <<< "1 quit"; code bios bad-bios
DATA=/proc/nothing play folder "$game" 1 <<< "1 quit"; code folder data-folder
play option "$game" 2 --nonsense x <<< "1 quit"
mkdir -p "$work/window"
env SDL_VIDEO_DRIVER=nonsense FLYCAST_POGUE_DATA="$work/window/data" timeout $((20 * slower)) "$program" launch "$game" > "$work/window/out" 2> /dev/null; code window no-window
# the same game twice, with the same cards
LP_NO_RAST=true DATA=$work/twice play twice-1 "$game" 0 <<< "3 until @over
4 quit" &
for ((i = 0; i < 300 * slower; i++)); do grep -qs "^started" "$work/twice/log.txt" && break; sleep 0.1; done
# (its console's memory has no name that another copy could open)
maps=/proc/$(pgrep -P "$(pgrep -P $!)")/maps; grep -q "/memfd:console" "$maps" && ! grep -q "dcnzorz" "$maps" && ok || bad "twice-1: the console's memory isn't its own"
LP_NO_RAST=true DATA=$work/twice play twice-2 "$game" 1 <<< "1 quit"; code twice-2 already-running; touch "$work/twice-1/over"; wait $! && ok || bad "twice-1"
# one that has ended, but its disk isn't done with what was saved: the next start waits for it
if cc -shared -fPIC tests/slow.c -o "$work/slow.so"; then
    SLOW_UNTIL=$work/slow/done LP_NO_RAST=true PRELOAD=$work/slow.so DATA=$work/slow play slow-1 "$game" 0 <<< "fast on
200 press b 4
260 quit"
    LP_NO_RAST=true DATA=$work/slow play slow-2 "$game" 0 <<< "1 quit" &
    for ((i = 0; i < 200 * slower; i++)); do grep -qs "still ending" "$work/slow-2/err" && break; sleep 0.1; done
    touch "$work/slow/done"; wait $! && ok || bad "slow-2"
    grep -q "still ending: waited" "$work/slow/log.txt" && ok || bad "slow-2: didn't wait"
    [ "$(stat -c %s "$work/slow/cards/$id/vmu1.bin")" = 131072 ] && [ ! -e "$work/slow/cards/$id/vmu1.bin.crash" ] && ok || bad "slow-1: the card isn't written"
else bad "tests/slow.c doesn't compile"; fi
# each image of a set is read once, however often it is named
if cc -shared -fPIC tests/forks.c -o "$work/forks.so" -ldl; then
    set="$work/discs/set/Two Discs (USA)"
    FORKS=$work/forks.count LP_NO_RAST=true PRELOAD=$work/forks.so play forks "$set (Disc 1)/Two Discs (USA) (Disc 1).gdi" 0 \
        --disc "$set (Disc 1)/Two Discs (USA) (Disc 1).gdi" --disc "$set (Disc 2)/Two Discs (USA) (Disc 2).gdi" <<< "1 quit"
    got=$(stat -c %s "$work/forks.count" 2> /dev/null); [ "$got" = 2 ] && ok || bad "forks: two images were read ${got:-no} times"
else bad "tests/forks.c doesn't compile"; fi
# a memory unit that can't be written is tried again now and then, not all the time: once at first, once later, and once at the end
mkdir -p "$work/full/data/cards/$id/vmu1.bin.new"
LP_NO_RAST=true play full "$game" 1 <<< "fast on
200 press b 4
1100 quit"; code full card-not-saved
got=$(grep -c "the memory unit .* can't be written" "$work/full/data/log.txt"); [ "$got" -ge 3 ] && [ "$got" -le 5 ] && ok || bad "full: written $got times"
# files of the player's that are broken
mkdir -p "$work/broken/data/cards/$id" "$work/broken/data/states/$id"
echo x > "$work/broken/data/cards/$id/vmu1.bin"; echo x > "$work/broken/data/states/$id/slot1.state"
head -c 200000 /dev/urandom > "$work/broken/data/states/$id/slot2.state"
play broken "$game" 0 <<< "fast on
100 load 1
110 load 2
120 load 3
600 shot @1.png
601 quit"
[ -f "$work/broken/data/cards/$id/vmu1.bin.damaged" ] && ok || bad "a broken card is kept"
read -r red _ blue <<< "$(colour "$work/broken/1.png")"; [ "$red" -gt 240 ] && [ "$blue" -lt 60 ] && ok || bad "the game goes on after a broken state"
# states with the right sum and wrong contents: refused or not, the program goes on
LP_NO_RAST=true play state "$game" 0 <<< "fast on
200 save 1
220 quit"
log state "state 1: saved"
if python3 -I tests/states.py "$work/state/data/states/$id" 2> "$work/state/missing"; then
    { echo "fast on"; for slot in {2..10}; do echo "$((90 + 10 * slot)) load $slot"; done; echo "210 load 1
240 shot @1.png
241 quit"; } | DATA=$work/state/data play damaged "$game" 0
    red damaged/1; log state "error not loaded"; log state "state 1: loaded"
elif grep -q OSError "$work/state/missing"; then echo "left out: damaged states, without libzstd and libxxhash"
else bad "tests/states.py: $(tail -1 "$work/state/missing")"; fi
echo "$passed $failed" > "$work/3.count"; } > "$work/3.log" 2>&1 &

# The main thread gets stuck, and the game is told to end by a signal, or by what the player does (which the script does in its place):
# it ends within 30 seconds, by force but for one that isn't stuck for long. How long it took is in build/tests/times: about 2 seconds
# from the wish on a computer that has time
# stuck NAME term|script [OPTION...] < SCRIPT
stuck() {
    local name=$1 how=$2 dir=$work/$1; shift 2
    mkdir -p "$dir"; cat > "$dir/script"
    env LP_NO_RAST=true SDL_VIDEO_DRIVER=offscreen SDL_AUDIO_DRIVER=dummy HOME="$dir" FLYCAST_POGUE_DATA="$dir/data" \
        FLYCAST_POGUE_SCRIPT="$dir/script" "$program" launch "$game" --windowed "$@" > "$dir/out" 2> "$dir/err" &
    local pid=$! start took got
    for ((i = 0; i < 600 * slower; i++)); do grep -qs "^hang" "$dir/data/log.txt" && break; sleep 0.05; done
    if [ "$how" = term ]; then sleep 0.5; start=${EPOCHREALTIME/./}; kill -TERM $pid; else start=${EPOCHREALTIME/./}; fi
    while kill -0 $pid 2> /dev/null; do [ $(((${EPOCHREALTIME/./} - start) / 1000)) -lt $((30000 * slower)) ] || kill -9 $pid; sleep 0.02; done
    wait $pid; got=$?; took=$(((${EPOCHREALTIME/./} - start) / 1000))
    echo "$name: gone after $took ms" >> "$work/times"
    [ $got = 0 ] && ok || bad "$name: exit status $got after $took ms"
    [ $name = healthy ] || log $name "ended by force"
}
unwritten() { [ ! -e "$work/$1/data/cards/$id/vmu1.bin" ] && ok || bad "$1: a card in the middle of saving was written"; }
written() { # by a helper that can outlive the program
    for ((i = 0; i < 100 * slower; i++)); do [ -s "$work/$1/data/cards/$id/vmu1.bin" ] && break; sleep 0.1; done
    [ "$(stat -c %s "$work/$1/data/cards/$id/vmu1.bin" 2> /dev/null)" = 131072 ] && ok || bad "$1: the card isn't written"
}
{ passed=0 failed=0
stuck healthy term <<< "50 card
150 hang picture 1"; written healthy
stuck frame term <<< "50 card
150 hang frame"; written frame
stuck saving term <<< "50 card
55 hang frame"; unwritten saving
stuck picture term <<< "50 hang picture"
stuck sound term <<< "50 hang sound"
stuck ending script <<< "50 hang end
51 quit"
# the disk doesn't answer the thread that writes the card
stuck disk term <<< "50 card
50 hang disk"; written disk
stuck close script <<< "50 later 1 close
50 hang frame"
stuck button script <<< "50 later 1 button
50 hang frame"
stuck driver script <<< "50 later 1 button
50 hang picture"
# this opens the menu if the game is only held up, so it ends one that is frozen for ten seconds
stuck keys script <<< "50 later 1 keys
50 hang frame"
LP_NO_RAST=true play heldup "$game" 0 <<< "50 later 1 keys
50 hang frame 5
80 window @menu.png
90 quit"
grep -q "force\|told" "$work/heldup/data/log.txt" && bad "a game that was held up is ended" || ok
echo "$passed $failed" > "$work/5.count"; } > "$work/5.log" 2>&1 &
wait # those before are timed

# Several copies share the controllers: three of one model and the keyboard, all used at the same time
model=ff00c23affff0000ffff000000007601
( passed=0 failed=0
share() { # NAME WHAT-IS-HELD [OPTION...]
    local name=$1 want=$2 got; shift 2
    # (without the menu that opens when a controller is away for more than a second: on a busy computer the turns below take that long)
    POGUE_OVERLAY_DISCONNECT=0 LP_NO_RAST=true play "$name" "$game" 0 --set network=off "$@" <<'S'
pads 3 alike
20 hold 1:a
20 hold 2:b
20 hold 3:x
20 keydown F
26 held
27 release 1:a
27 release 2:b
27 release 3:x
27 keyup F
30 shake 1
40 hold 2:back
40 hold 2:b
50 held
51 release 2:back
51 release 2:b
60 press 2:b
80 held
81 later 0 keys
100 held
101 unplug 1
110 plug 1
120 hold 1:a
126 held
127 release 1:a
130 unplug 2
140 hold 1:a
146 held
147 release 1:a
150 plug 2
160 hold 2:b
166 held
167 release 2:b
170 unplug 1
170 unplug 2
180 plug 2
190 hold 2:b
196 held
197 release 2:b
200 plug 1
210 hold 1:a
210 hold 2:b
216 held
220 quit
S
    got=$(sed -n 's/^held: \([0-9a-f]*\) 0, \(.\).*/\1\2/p' "$work/$name/data/log.txt" | tr '\n' ' ')
    [ "$got" = "$want " ] && ok || bad "$name: $got, not $want"
}
shakes() { local got; got=$(sed -n 's/^script: rumble 32768 32768 at .* of //p' "$work/$1/data/log.txt" | tr '\n' ' '); [ "$got" = "$2" ] && ok || bad "$1: shakes $got, not $2"; }
# in the end two are away at once and come back in other sockets: they wait for each other, and keep their order
share all "303g 0m 0g 0m 0m 1g 100g 100g 101g"; shakes all "1 2 3 "
share first "1g 0g 0g 0g 1g 1g 0g 0g 100g" --only-players --player $model=1; shakes first "1 "
share next "100g 0m 0g 0g 0g 0g 100g 0g 1g" --only-players --player "$model#2=1"; shakes next "2 "
share keyboard "200g 0g 0g 0m 0m 0m 0m 0m 0m" --only-players --player keyboard=1; shakes keyboard ""
share nobody "0g 0g 0g 0g 0g 0g 0g 0g 0g" --only-players; shakes nobody ""
"$program" settings > "$work/options.json"; [ "$(json "$work/options.json" '[x["default"] for x in d if x["name"] == "--only-players"]')" = "['off']" ] && ok || bad "settings: no --only-players"
# CONTROLLERS=1: the same order in every copy, also when the system's own changes. Every program on the computer sees these two
if [ -n "$CONTROLLERS" ]; then
    real=030090b00df000000100000001000000
    export SDL_GAMECONTROLLER_IGNORE_DEVICES_EXCEPT=0xf00d/0x0001
    coproc pads { exec python3 tests/controllers.py; }
    pad() { local answer; echo "$*" >&"${pads[1]}"; read -r answer <&"${pads[0]}"; sleep 0.5; }
    for each in "early 900" "late 400"; do
        read -r name turns <<< "$each"
        if [ $name = early ]; then pad plug 1 test-9; pad plug 2 test-3; else pad unplug 1; pad unplug 2; pad plug 2 test-3; pad plug 1 test-9; fi
        for n in 1 2; do
            [ $n = 1 ] && id=$real || id="$real#2"
            (LP_NO_RAST=true play "real-$name-$n" "$game" 0 --set network=off --only-players --player "$id=1" <<< "pads 0
$turns quit") &
        done
        sleep 4
    done
    pad unplug 1; pad plug 1 test-5; sleep 1
    exec {pads[1]}>&-; wait
    for name in early late; do
        [ "$(grep "$real.*player 1" "$work/real-$name-1/data/log.txt" | sed 's/.* at //' | sort -u | tr '\n' ' ')" = "test-3 " ] && ok || bad "real-$name-1: another one's controller"
        [ "$(grep "$real.*player 1" "$work/real-$name-2/data/log.txt" | sed 's/.* at //' | sort -u | tr '\n' ' ')" = "test-5 test-9 " ] && ok || bad "real-$name-2: another one's controller"
    done
fi
echo "$passed $failed" > "$work/7.count" ) > "$work/7.log" 2>&1

# In a window of another program, on an X11 display that nobody sees
{ passed=0 failed=0
if ! command -v xvfb-run > /dev/null; then echo "no xvfb-run here: a part of a screen isn't tested"
else
    mkdir "$work/part"
    env SDL_VIDEO_DRIVER=x11 xvfb-run -a -s "-screen 0 1920x1080x24" python3 -I tests/part.py "$program" "$game" "$work/part" "$slower" > "$work/part/said" 2>&1
    grep -v '^[0-9]* [0-9]*$' "$work/part/said"
    read -r passed failed <<< "$(tail -n 1 "$work/part/said")"
    [[ $passed$failed =~ ^[0-9]+$ ]] || passed=0 failed=1
fi
echo "$passed $failed" > "$work/8.count"; } > "$work/8.log" 2>&1 &

# The window's first event on a Wayland desktop, read by another thread before libdecor looks for it: the window opens at once
# nonetheless, and no graphics card is given up for it
{ passed=0 failed=0
if ! command -v gamescope > /dev/null; then echo "no gamescope here: a window on Wayland isn't tested"
elif cc -shared -fPIC tests/late.c -o "$work/late.so" -ldl; then
    DESKTOP="tests/hidden-desktop.sh wayland" PRELOAD=$work/late.so play late "$game" 0 <<< "60 quit"
    [ -s "$work/late/late" ] && ok || bad "late: nothing was late"
    log late "^graphics: .*wayland"
    grep -q "doesn't answer" "$work/late/data/log.txt" && bad "late: the window didn't open" || ok
else bad "tests/late.c doesn't compile"; fi
echo "$passed $failed" > "$work/9.count"; } > "$work/9.log" 2>&1 &

# Consoles in a network, with a program that sends frames as long as they can be to all and to the other one by turns: yellow while
# nobody is there, green when both kinds come whole and the router's list has it, blue while the other one holds A, red if something is wrong. Two computers are two
# network namespaces. The copies run at speeds of their own, so none counts on what another does at some time: it waits for what it
# looks for (src/script.cpp), makes a file once it has seen it, and leaves when the others have theirs.
# one NAME DISC [OPTION...] < SCRIPT, in which @ is its own folder and % the one all of them are in
one() {
    local dir=$work/$1 path=$work/discs/$2; shift 2; mkdir -p "$dir"; sed "s#@#$dir/#g; s#%#$work/#g" > "$dir/script"
    env SDL_VIDEO_DRIVER=${DRIVER:-offscreen} SDL_AUDIO_DRIVER=dummy HOME="$dir" FLYCAST_POGUE_DATA="$dir/data" FLYCAST_POGUE_SCRIPT="$dir/script" \
        timeout --foreground -k 5 $((${LIMIT:-150} * slower)) "$program" launch "$path" --windowed --set network=broadband "$@" > "$dir/out" 2> "$dir/err"
    echo $? > "$dir/status"
}
lan() { # COMMANDS here, then with `there` on the other computer
    unshare --map-current-user --keep-caps -mn bash -c '
    ip link set lo up
    unshare -n sleep '$((600 * slower))' & other=$!
    while [ "$(readlink /proc/$other/ns/net)" = "$(readlink /proc/self/ns/net)" ]; do sleep 0.02; done
    ip link add here type veth peer name there netns $other; ip addr add 10.9.0.1/${BITS:-24} brd + dev here; ip link set here up
    nsenter -t $other -n bash -c "ip link set lo up; ip addr add 10.9.0.2/${BITS:-24} brd + dev there; ip link set there up"
    [ -z "$BITS" ] || { ip route add 10.9.0.2 dev here; nsenter -t $other -n ip route add 10.9.0.1 dev there; }
    there() { nsenter -t $other -n bash -c "$*"; }
    '"$1"'; kill $other' 2> /dev/null
}
paint() { # what a picture shows
    local red green blue; read -r red green blue <<< "$(colour "$work/$1.png" 2> /dev/null)"
    if [ -z "$red" ]; then echo nothing; elif [ "$red" -gt 200 ]; then [ "$green" -gt 200 ] && echo yellow || echo red
    elif [ "$green" -gt 150 ]; then echo green; elif [ "$blue" -gt 200 ]; then echo blue; else echo "$red $green $blue"; fi
}
sees() { # PICTURE COLOUR
    # what the console has in its memory was waited for in any case
    local got; if [ "$slower" != 1 ]; then [ -e "$work/$1.png" ] && ok || bad "$1 was never $2"; return; fi
    got=$(paint "$1"); [ "$got" = "$2" ] && ok || bad "$1 is $got, not $2"
}
ended() { local got; got=$(cat "$work/$1/status" 2> /dev/null); [ "$got" = "$2" ] && ok || bad "$1: exit status $got, not $2"; }
without() { grep -q "$2" "$work/$1/data/log.txt" && bad "$1: \"$2\" in log.txt" || ok; }
one_by_one() { [ "$slower" = 1 ] || wait; } # an emulated processor has no time for all of them
# nor for drawing, as every picture of a linked game is shown: the logs and the ends count there
[ "$slower" = 1 ] || { export LP_NO_RAST=true; echo "the pictures of linked games aren't looked at"; }
export FLYCAST_POGUE_SLOWER=$((slower > 12 ? 12 : slower))
stop() { local each; for each; do pkill -TERM -P "$each" timeout || stop $(pgrep -P "$each"); done; } # what `one` started, by its shell
ready() { local each; for each; do until grep -qs "UDP port" "$work/$each/data/log.txt" || [ -e "$work/$each/status" ]; do sleep 0.1; done; done; } # or ended
soon() { # NAME: whether NAME-1 and NAME-2 have found each other within 30 seconds, from when both are there
    local i; ready "$1-1" "$1-2"
    for ((i = 0; i < 300 * slower; i++)); do
        grep -qs "another console" "$work/$1-1/data/log.txt" && grep -qs "another console" "$work/$1-2/data/log.txt" && { touch "$work/$1-soon"; break; }; sleep 0.1
    done
}
meet() { # OTHER [END]: the script of two that meet, see each other, and end
    echo "$meets
12 until %$1/met
13 ${2:-quit}"
}
export -f one stop ready soon meet; export model work program slower LAN_TEST_TAILSCALE=/nonexistent
disc="net/Net.gdi" another="net/Other Net.gdi"; export disc another
{ passed=0 failed=0
if ! unshare --map-current-user --keep-caps -mn true 2> /dev/null; then echo "no network namespaces here: the network isn't tested"
else
# one leaves, and another takes its place; no menu holds the game up, and no state is loaded in a match
export meets='fast on
3 linked
4 colour green
7 shot @1.png
8 mark @met' stays='fast on
3 linked
4 colour green
7 shot @1.png
8 mark @met
10 save 1
20 load 1
30 menu
100 mark @open
101 colour blue
104 shot @2.png
105 mark @blue
110 press b 2
200 colour green
203 shot @3.png
204 mark @green
205 alone
206 colour yellow
209 shot @4.png
210 mark @yellow
211 linked
212 colour green
215 shot @5.png
216 mark @again
217 until %follows/met
220 quit'
lan 'one stays "$disc" <<< "$stays" & a=$!
    there "one leaves \"\$disc\" <<< \"\$meets
12 until %stays/open
13 hold a
14 until %stays/blue
15 release a
16 until %stays/green
20 quit\"; until [ -e \$work/stays/yellow ] || [ -e \$work/stays/status ]; do sleep 0.1; done
    one follows \"\$disc\" <<< \"\$meets
12 until %stays/again
20 quit\""; wait $a' &
one_by_one
# a state from before the game has used the network adapter
lan 'one unused "$disc" <<< "fast on
1 save 1
2 load 1
3 quit"' &
one_by_one
# one crashes; the other one goes on
lan 'one survives "$disc" <<< "$meets
12 alone
13 colour yellow
16 shot @2.png
20 quit" & a=$!
    there "meet survives crash | one crashes \"\$disc\""; wait $a' &
one_by_one
# nothing is broadcast, and one knows the other's address
BITS=32 lan 'meet called | one named "$disc" --set lan_peers=nowhere.invalid,10.9.0.2 & a=$!
    there "meet named | one called \"\$disc\""; wait $a' &
one_by_one
# 20 ms each way with some loss: they stay together
export stay='300 colour green
303 shot @2.png
304 mark @stayed'
lan 'tc qdisc add dev here root netem delay 20ms 4ms loss 1%; nsenter --keep-caps -t $other -n tc qdisc add dev there root netem delay 20ms 4ms loss 1%
    one far-1 "$disc" <<< "$meets
$stay
305 until %far-2/stayed
310 quit" & a=$!
    there "one far-2 \"\$disc\" <<< \"\$meets
\$stay
305 until %far-1/stayed
310 quit\""; wait $a' &
one_by_one
# three copies on one computer, with another game and one that has the network switched off
lan 'for n in 1 2 3; do one "three-$n" "$disc" <<< "fast on
3 linked 2
4 colour green
7 shot @1.png
8 mark @met
9 until %three-1/met %three-2/met %three-3/met %other/met
20 quit" & p="$p $!"; done
    one other "$another" <<< "fast off
3 until %three-1/met %three-2/met %three-3/met
100 colour yellow
103 shot @1.png
104 mark @met
105 quit" & p="$p $!"
    one off "$disc" --set network=off <<< "fast on
400 shot @1.png
410 quit" & p="$p $!"; wait $p' &
one_by_one
# two copies on one computer with a controller each: each one's player is the first of its own console. First each holds a button of
# the controller that is the other copy's, and in more than a second nobody sees it
lan 'one own-1 "$disc" --only-players --player $model=1 <<< "pads 2 alike
$meets
13 hold 2:a
14 mark @held
15 until %own-2/held
100 colour green
101 shot @2.png
102 mark @unseen
103 until %own-2/unseen
104 hold 1:a
105 until %own-2/blue
106 colour green
109 shot @3.png
110 quit" & a=$!
    one own-2 "$disc" --only-players --player "$model#2=1" <<< "pads 2 alike
$meets
13 hold 1:a
14 mark @held
15 until %own-1/held
100 colour green
101 shot @2.png
102 mark @unseen
103 until %own-1/unseen
104 colour blue
107 shot @3.png
108 mark @blue
110 quit"; wait $a' &
one_by_one
# what comes from strangers does nothing
lan 'python3 -I tests/stranger.py $((300 * slower)) > $work/stranger & s=$!
    for n in 1 2; do one "hostile-$n" "$disc" <<< "$meets
$stay
305 until %hostile-$((3 - n))/stayed
310 quit" & p="$p $!"; done; wait $p; kill $s; wait $s' &
one_by_one
# somebody passes on what each says to the other: one that has left is not there again
lan 'python3 -I tests/taker.py $((300 * slower)) > $work/taker & s=$!
    one taken-1 "$disc" <<< "fast on
3 linked
4 colour green
5 mark %taken-1/met
6 until %taken-2/left
7 alone
200 alone
210 quit" & p=$!
    one taken-2 "$disc" <<< "fast on
3 linked
4 colour green
6 until %taken-1/met
10 quit"; touch "$work/taken-2/left"; wait $p; kill $s; wait $s' &
one_by_one
# one that ran as fast as it could finds another, and doesn't stand still then
lan 'one early-1 "$disc" <<< "fast on
2500 mark %early-1/met
2501 linked
2502 colour green
2503 mark %early-1/green
2504 until %early-2/green
2510 quit" & p=$!
    for ((i = 0; i < 1200 * slower; i++)); do [ -e "$work/early-1/met" ] && break; sleep 0.1; done
    one early-2 "$disc" <<< "fast on
3 linked
4 colour green
5 mark %early-2/green
6 until %early-1/green
10 quit"; wait $p' &
one_by_one
# the end is as quick while a console is waited for, and with one there
lan 'one waiting "$disc" <<< "fast on
400 term"' &
one_by_one
lan 'for n in 1 2; do meet "ends-$((3 - n))" term | one "ends-$n" "$disc" & p="$p $!"; done; wait $p' &
one_by_one
# through WireGuard alone, which broadcasts nothing; and with another network beside it, which is nearer
if command -v wg > /dev/null; then
    tunnels='one=$(wg genkey) two=$(wg genkey)
    tunnel() { ip link add vpn mtu 1280 type wireguard; wg set vpn listen-port 5000 private-key <(echo $1) peer $(wg pubkey <<< $2) allowed-ips 10.66.0.0/24 endpoint $4:5000; ip addr add $3/24 dev vpn; ip link set vpn up; }
    export -f tunnel; tunnel $one $two 10.66.0.1 10.9.0.2; there tunnel $two $one 10.66.0.200 10.9.0.1'
    lan "$tunnels"'; export LAN_TEST_INTERFACES=vpn
    meet vpn-2 | one vpn-1 "$disc" & a=$!
    there "meet vpn-1 | one vpn-2 \"\$disc\""; wait $a' &
one_by_one
    lan "$tunnels"'
    # (a nearer way is only taken once it is heard of)
    one near-1 "$disc" --set lan_peers=10.66.0.200 <<< "$meets
$stay
305 until %near-2/stayed
310 quit" & a=$!
    there "one near-2 \"\$disc\" --set lan_peers=10.66.0.1 <<< \"\$meets
\$stay
305 until %near-1/stayed
310 quit\""; wait $a' &
one_by_one
    # another game has the first port on both computers. By turns the second one is reached after 40 seconds, which is too late
    lan "$tunnels"'; export LAN_TEST_INTERFACES=vpn
    export LIMIT=400; one first-1 "$another" <<< "999999 quit" & a=$!
    there "one first-2 \"\$another\" <<< \"999999 quit\"" & b=$!
    ready first-1 first-2
    LIMIT=150; meet second-2 | one second-1 "$disc" & c=$!
    there "meet second-1 | one second-2 \"\$disc\"" & d=$!
    soon second; wait $c $d; stop $a $b; wait $a $b' &
one_by_one
    # a game that has ended had the first port on both: each is alone at the second one
    lan "$tunnels"'; export LAN_TEST_INTERFACES=vpn LIMIT=400
    for n in 1 2; do
        [ $n = 1 ] && at=eval || at=there
        $at "one gone-$n \"\$another\" <<< \"999999 quit\"" & gone=$!
        ready gone-$n
        $at "meet left-$((3 - n)) | one left-$n \"\$disc\"" & left="$left $!"
        ready left-$n
        stop $gone; wait $gone
    done; soon left; wait $left' &
one_by_one
fi
wait
for name in stays leaves follows survives named called far-1 far-2 three-1 three-2 three-3 other off own-1 own-2 hostile-1 hostile-2 taken-1 taken-2 early-1 early-2 waiting ends-1 ends-2 unused; do ended $name 0; done
log unused "state 1: loaded"
ended crashes 139
if command -v wg > /dev/null; then
    for name in vpn-1 vpn-2; do ended $name 0; sees $name/1 green; done
    grep -hq "at 10.66.0" "$work/vpn-1/data/log.txt" && ok || bad "vpn: not through it"
    for name in near-1 near-2; do
        ended $name 0; sees $name/1 green
        grep "console \(is nearer \)*at " "$work/$name/data/log.txt" | tail -n 1 | grep -q " 10\.9\.0\." && ok || bad "$name: not by the nearest way"
    done
    for name in second-1 second-2; do ended $name 0; sees $name/1 green; done
    grep -q "UDP port 47741" "$work/second-1/data/log.txt" && grep -q "UDP port 47741" "$work/second-2/data/log.txt" && ok || bad "second: not the second ports"
    for name in left-1 left-2; do
        ended $name 0; sees $name/1 green; grep -q "UDP port 47741" "$work/$name/data/log.txt" && ok || bad "$name: not the second port"
    done
    for name in second left; do [ -e "$work/$name-soon" ] && ok || bad "$name: found late, or not at all"; done
    # those have each other
    for name in first-1 first-2; do grep "another console" "$work/$name/data/log.txt" | grep -qv ":47740" && bad "$name: with another game" || ok; done
fi
for name in stays leaves follows survives crashes named called far-1 far-2 hostile-1 hostile-2 ends-1 ends-2; do sees $name/1 green; done
for name in far-1/2 far-2/2 hostile-1/2 hostile-2/2 stays/3 stays/5; do sees $name green; done
for name in own-1/1 own-1/2 own-1/3 own-2/1 own-2/2; do sees $name green; done; sees own-2/3 blue
sees stays/2 blue; sees stays/4 yellow; sees survives/2 yellow; sees other/1 yellow; sees off/1 red
for n in 1 2 3; do sees three-$n/1 green; done
[ "$(grep -c "another console" "$work/stays/data/log.txt")" = 2 ] && ok || bad "stays: not in twice"
# nobody was lost on the way
for name in stays leaves follows own-1 own-2 far-1 far-2 near-1 near-2 three-1 three-2 three-3; do without $name "nothing from the console"; done
log stays "state 1: not loaded while others are in the network"
for n in 1 2 3; do [ "$(grep -c "another console" "$work/three-$n/data/log.txt")" = 2 ] && ok || bad "three-$n: not with both others"; done
for name in early-1 early-2; do grep -q "any more" "$work/$name/data/log.txt" && bad "$name: lost the other" || ok; done
read -r heard _ _ _ ports _ < "$work/taker"; [ "$heard" -gt 0 ] && [ "$ports" = 2 ] && ok || bad "taker: $heard greetings heard, of $ports ports"
read -r sent _ heard _ _ believed _ < "$work/stranger"
[ "$sent" -gt 1000 ] && [ "$heard" -gt 0 ] && [ "$believed" = 3 ] && ok || bad "strangers: $sent sent, $heard heard, $believed believed"
without off "network:"; without other "another console"
[ ! -e "$work/starts/data/log.txt" ] || without starts "network:"
fi
echo "$passed $failed" > "$work/6.count"; } > "$work/6.log" 2>&1 &
wait

"$program" settings > "$work/settings.json" && [ "$(json "$work/settings.json" 'all("default" in x for x in d)')" = True ] && ok || bad settings
"$program" controllers > "$work/controllers.json" && [ "$(json "$work/controllers.json" 'type(d).__name__')" = list ] && ok || bad controllers
after=$(cd "$work/discs" && find . | sort | xargs -d '\n' stat -c '%n %s %Y' | sha256sum)
[ "$before" = "$after" ] && ok || bad "something was written beside the discs"
for n in 1 2 3 4 5 7 8 9 6; do
    cat "$work/$n.log"
    read -r p f < "$work/$n.count" || f=1
    passed=$((passed + p)) failed=$((failed + f))
done
# Several copies side by side: each made-up controller (pads.c) is for one of them
if ! command -v xvfb-run > /dev/null || ! command -v cc > /dev/null; then echo "no xvfb-run or no C compiler here: whose the controllers are isn't tested"
elif ! cc -shared -fPIC -O1 -o "$work/pads.so" tests/pads.c; then bad "tests/pads.c doesn't compile"
else
    mkdir "$work/players"
    env -u VK_DRIVER_FILES SCREEN=1920x1080 timeout -k 5 $((300 * slower)) tests/hidden-desktop.sh x11 env __GLX_VENDOR_LIBRARY_NAME=mesa LIBGL_ALWAYS_SOFTWARE=1 \
        python3 -I tests/players.py "$program" "$game" "$work/players" "$work/pads.so" > "$work/players.log" 2>&1
    grep -v '^[0-9]* [0-9]*$' "$work/players.log"
    read -r good wrong <<< "$(grep '^[0-9]* [0-9]*$' "$work/players.log" || echo "0 1")"
    passed=$((passed + good)) failed=$((failed + wrong))
fi
# The picture of the window and what the desktop knows it by
mkdir -p "$work/icon"
env -u VK_DRIVER_FILES HOME="$work/icon" XDG_CONFIG_HOME="$work/icon" XDG_CACHE_HOME="$work/icon/cache" SDL_AUDIO_DRIVER=dummy FLYCAST_POGUE_DATA="$work/icon/data" \
    timeout -k 5 $((400 * ${slower:-1})) tests/hidden-desktop.sh x11 python3 -I tests/icon.py "$program" launch "$game" --windowed
case $? in 0) ok ;; 77) echo "(not tried: the window's picture or what the desktop knows it by, which needs an X server with xprop and xwininfo)" ;; *) bad "the window's picture or what the desktop knows it by" ;; esac
echo "$passed passed, $failed failed"
[ $failed = 0 ]
