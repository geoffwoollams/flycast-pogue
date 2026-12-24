#!/usr/bin/env python3
"""Make src/names.txt, the games' names by product number, from Redump's list of Dreamcast discs.

usage: scripts/names.py DAT    the .dat (or its .zip) of https://redump.info/datfile/dc/serial,version

Redump calls its lists "publicly available information to be used however people see fit"
(https://wiki.redump.info/Redump). Only numbers and names are taken.

A line is NUMBER, how many discs the game has, name; with tabs between. The number is as on the disc itself, without
spaces and dashes.
"""
import re
import sys
import zipfile
from pathlib import Path
from xml.etree import ElementTree


def read(path):
    if zipfile.is_zipfile(path):
        with zipfile.ZipFile(path) as z:
            return z.read(z.infolist()[0])
    return Path(path).read_bytes()


def numbers(text):
    for part in (text or '').upper().split(','):
        part = re.sub(r'[^A-Z0-9]', '', part)
        if re.fullmatch(r'952\d{4,6}', part):  # on the box, not in the disc
            continue
        if re.fullmatch(r'51\d{3}', part):  # American discs say MK-51000, their boxes 51000
            part = 'MK' + part
        if len(part) > 4 and re.search(r'\d', part):
            yield part[:10]


KEEP = re.compile(r'\((Demo|Trial|Beta|Taikenban[^)]*)\)')
ARTICLE = re.compile(r"^(.+?), (The|A|An|Le|La|Les|Der|Die|Das|El|Los|Las|Il|I)(?=$|: | - | \()")


def tidy(name):
    """The name as a player knows it: no region, languages or edition, and its article in front."""
    kept = ''.join(' ' + m[0] for m in KEEP.finditer(name))
    name = re.sub(r'\s*\([^()]*\)', '', name).strip()
    m = ARTICLE.match(name)
    if m:
        name = f'{m[2]} {m[1]}{name[m.end():]}'
    return name + kept


games = []
for game in ElementTree.fromstring(read(sys.argv[1])).iter('game'):
    full = game.get('name')
    disc = re.search(r' \(Disc (\d+)\)', full)
    games.append({
        'numbers': list(dict.fromkeys(numbers(game.findtext('serial')))),
        'set': full[:disc.start()] if disc else full,
        'disc': int(disc[1]) if disc else 1,
        'name': tidy(game.findtext('description') or full),
        # one number can be of several discs: the plain release is the best name for all of them
        'order': (game.findtext('category') != 'Games', full.count('('), int(game.get('id') or 0)),
    })
games.sort(key=lambda g: g['order'])
count = {}
for g in games:
    count[g['set']] = max(count.get(g['set'], 1), g['disc'])
out = {}
for g in games:
    for number in g['numbers']:
        out.setdefault(number, (count[g['set']], g['name']))

target = Path(__file__).resolve().parent.parent / 'src/names.txt'
target.write_text(''.join(f'{number}\t{discs}\t{name}\n' for number, (discs, name) in sorted(out.items())), encoding='utf-8')
print(f'{len(out)} numbers -> {target}')
