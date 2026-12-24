#!/bin/bash
# Print the licences of everything linked into flycast-pogue or built into it: a release's THIRD-PARTY.
# usage: scripts/licences.sh TAG [FOLDER...]    after scripts/build.sh, of build/release and build/release-aarch64 or of others
# Fails if one is missing. Adding a library: a line that shows its licence below, and its folder in "known".
set -euo pipefail
cd "$(dirname "$0")/.."
tag=$1; shift
[ $# -gt 0 ] || set -- build/release build/release-aarch64
fly=upstream/flycast dep=upstream/flycast/core/deps
show() {
    local text; text=$(cat)
    [ -n "$text" ] || { echo "nothing to show for $1" >&2; exit 1; }
    printf '\n======== %s\n\n%s\n' "$1" "$text"
}
comment() { awk '/\/\*/ {on = 1} on {print} /\*\// {if (on) exit}' "$1"; } # a file's first comment
# (one container for all that is asked of it)
work=$(mktemp -d)
trap 'rm -rf "${work:?}"' EXIT
docker run --rm --init --network none -u "$(id -u):$(id -g)" -v "$PWD:$PWD:ro" -v "$work:/work" -w "$PWD" flycast-pogue-build sh -ec '
    cat /usr/share/doc/libstdc++-11-dev/copyright > /work/libstdc++ && for each; do ninja -C "$each" -t deps; done > /work/deps' sh "$@"

echo "What is in flycast-pogue besides its own code, and the licences it comes under. flycast-pogue's own work is under the GNU General
Public License, version 3 or later (LICENSE), with an attribution that must be kept (NOTICE). Flycast, which it is built around, is under
version 2 or later, and xBRZ, a part of it, under version 3: so the program as a whole is under version 3. The source of all of it, as it
is built here, is flycast-pogue-source.tar.xz in the same release, and https://github.com/geoffwoollams/flycast-pogue at $tag.

It has no BIOS of Sega's in it. What stands in for one is part of Flycast, and its letters come from three fonts of X11 (below).

The names of games (src/names.txt) are from Redump's lists, which Redump calls \"publicly available information to be used
however people see fit\"."
printf '\n======== Flycast\n\nBy flyinghead and the authors of reicast and nullDC.
https://github.com/flyinghead/flycast, under the GNU General Public License, version 2 or (at your option) any later version.\n'
show "Flycast: LICENSE" < $fly/LICENSE
sed -n '/Copyright (c) 2006 Igor/,/THE SOFTWARE/p' $fly/core/hw/bba/rtl8139c.cpp | sed 's/^ \* \{0,1\}//' | show "QEMU's network card, a part of Flycast: rtl8139c.cpp"
for each in core/hw/bba/bba.cpp core/hw/bba/rtl8139c.h core/hw/naomi/m4cartridge.h core/linux/unwind_info.cpp core/imgread/iso9660.h core/log/Log.h; do
    [ -e $fly/$each ] || { echo "$each is gone from Flycast" >&2; exit 1; }
done
show "Others in Flycast" << 'E'
core/hw/bba/bba.cpp, QEMU's PCI bus: Copyright (c) 2004 Fabrice Bellard, and core/hw/bba/rtl8139c.h: Copyright (c) 2004 Fabrice
Bellard and QEMU contributors, both under the words above.
core/linux/unwind_info.cpp: Copyright (c) 2018, Magnus Norddahl, and Copyright 2021 flyinghead, under Flycast's licence.
core/imgread/iso9660.h, of GNU libcdio, under the GNU General Public License, version 3 or (at your option) any later version:
Copyright (C) 2003-2008, 2012-2013 Rocky Bernstein <rocky@gnu.org>
Copyright (C) 2000 Herbert Valerio Riedel <hvr@gnu.org>
Copyright 1993 Yggdrasil Computing, Incorporated
core/log and shell/libretro/LogManager.*: Copyright 2009 Dolphin Emulator Project, under the GNU General Public License, version 2 or
(at your option) any later version.
core/hw/arm7/arm-new.h: Copyright (C) 1999-2003 Forgotten, Copyright (C) 2004 Forgotten and the VBA development team, under the GNU
General Public License, version 2 or (at your option) any later version.
core/deps/chdpsr, which reads .cdi images, from CDIrip (https://github.com/jozip/cdirip): Copyright (C) 2001-2004
DeXT/Lawrence Williams, under the GNU General Public License.
core/hw/naomi/m4cartridge.h, of MAME: copyright Olivier Galibert and Andreas Naive, under the BSD 3-Clause licence. Its conditions
are those of zstd below.
E
show "xBRZ: License.txt" < $dep/xbrz/License.txt
show "The console's letters (fonts/biosfont.cpp says how they are put together)" << 'E'
Made from three fonts of X11, with these notices in them or with them:

neep-iso8859-1-12x24: Copyright (C) Jim Knoble, under the GNU General Public License, version 2 or (at your option) any later version.

jiskan24: "from JIS X 9052-1983, by permission to use"

12x24rk: "Copyright (c) 1987, 1988 Sony Corp.", and

Copyright 1989 by Sony Corp.

Permission to use, copy, modify, and distribute this software and its
documentation for any purpose and without fee is hereby granted, provided
that the above copyright notices appear in all copies and that both those
copyright notices and this permission notice appear in supporting
documentation, and that the name of Sony Corp.  not be used in advertising
or publicity pertaining to distribution of the software without specific,
written prior permission.  Sony Corp. makes no representations about the
suitability of this software for any purpose.  It is provided "as is"
without express or implied warranty.

SONY DISCLAIMS ALL WARRANTIES WITH REGARD TO THIS SOFTWARE, INCLUDING ALL
IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS, IN NO EVENT SHALL SONY BE
LIABLE FOR ANY SPECIAL, INDIRECT OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN ACTION
OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF OR IN
CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.
E
comment <(sed 1d $dep/libelf/include/elf/exec_elf.h) | show "libelf: include/elf/exec_elf.h"
show "libelf, the rest (BSD 2-Clause)" << 'E'
Copyright (c) 1999-2004 University of New South Wales

Redistribution and use in source and binary forms, with or without modification, are permitted provided that the following
conditions are met:

1. Redistributions of source code must retain the above copyright notice, this list of conditions and the following disclaimer.
2. Redistributions in binary form must reproduce the above copyright notice, this list of conditions and the following disclaimer
   in the documentation and/or other materials provided with the distribution.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING,
BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT
SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE
OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
E
sed -n '/^This software is available under 2 licenses/,$p' $dep/stb/stb_image.h | show "stb: stb_image.h"
show "zlib: LICENSE" < $dep/libchdr/deps/zlib-1.3.1/LICENSE
show "zstd: LICENSE" < $dep/libchdr/deps/zstd-1.5.6/LICENSE
show "lzma: LICENSE" < $dep/libchdr/deps/lzma-24.05/LICENSE
show "libchdr: LICENSE.txt" < $dep/libchdr/LICENSE.txt
show "xxHash: LICENSE" < $dep/xxHash/LICENSE
show "xbyak (only in the program for x86-64): COPYRIGHT" < $dep/xbyak/COPYRIGHT
sed -n '1,/^$/s,^// \{0\,1\},,p' $dep/vixl/code-buffer-vixl.cc | show "VIXL (only in the program for ARM64)"
show "Quake III Arena's server" << 'E'
What src/arena_sh4.c tells players on other consoles follows the server of Quake III Arena: Copyright (C) 1999-2005 Id Software, Inc.,
under the GNU General Public License, version 2 or (at your option) any later version.
E
show "GLM: copying.txt" < $dep/glm/copying.txt
show "nowide: LICENSE" < $dep/nowide/LICENSE
comment $dep/libretro-common/include/libretro.h | show "libretro-common: libretro.h (and the same in its other files)"
scripts/sdl-licences.sh upstream/SDL3
show "pogue-overlay: THIRD-PARTY.md" < upstream/pogue-overlay/THIRD-PARTY.md
show "pogue-overlay: core/fonts/OFL.txt" < upstream/pogue-overlay/core/fonts/OFL.txt
show "pogue-overlay: COPYING.LIB" < upstream/pogue-overlay/COPYING.LIB
show "pogue-overlay: NOTICE" < upstream/pogue-overlay/NOTICE
show "libstdc++: copyright" < "$work/libstdc++"

# everything that went into the build is shown above
known=' chdpsr glm libchdr libelf libretro-common nowide stb vixl xbrz xbyak xxHash lzma-24.05 zlib-1.3.1 zstd-1.5.6 '
used=$(grep -oP 'flycast/core/deps/(libchdr/deps/)?\K[^/ ]+(?=/)' "$work/deps" | sort -u | grep -vx deps)
[ -n "$used" ]
for d in $used; do [[ $known == *" $d "* ]] || { echo "no licence listed for $d" >&2; exit 1; }; done
# pogue-overlay has the crates' licences
for c in upstream/crates/*/; do
    c=$(basename "$c")
    grep -qF "| ${c%-*} | ${c##*-} |" upstream/pogue-overlay/THIRD-PARTY.md || { echo "no licence listed for the crate $c" >&2; exit 1; }
done
if grep -rIlE 'CC[- ]BY-NC|NonCommercial' upstream >&2; then echo "code under a licence the GPL doesn't allow" >&2; exit 1; fi
