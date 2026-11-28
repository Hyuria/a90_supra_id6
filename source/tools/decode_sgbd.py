#!/usr/bin/env python3
"""Decode an EDIABAS SGBD (.prg / .grp) and pull out its diagnostic vocabulary.

BMW ships one SGBD per ECU variant: the compiled BEST/2 bytecode plus a string table
holding every job name, every result name, the comments that carry the UDS DataIdentifier,
and the units and ranges. The string table is obfuscated with a single-byte XOR.

The key is 0xF7, established empirically rather than from documentation: XOR-ing the whole
file against all 255 candidates and counting hits for REIFEN/DRUCK/STAT_/JOB/RESULT gives
4115 for 0xF7 and at most 254 for anything else. That margin is the evidence, so if a future
file fails to decode, re-run --find-key rather than assuming the key.

This is a string-level decoder, not a bytecode decompiler. It recovers *what* an ECU can be
asked and what comes back; it does not recover the job logic that maps an argument to its
request bytes. Where a DataIdentifier appears it is because BMW wrote it into a comment or an
argument name (ARG_0xDCC0), which is common but not universal -- so a missing DID here means
"not written down", never "does not exist".
"""
import argparse
import json
import re
import struct
import sys

XOR_KEY = 0xF7
PRINTABLE = re.compile(rb'[\x20-\x7e]{4,}')
# A DataIdentifier as BMW writes it: $DCC0 in a comment, or ARG_0xDCC0 as an argument name.
DID_RE = re.compile(r'(?:\$|0[xX])([0-9A-Fa-f]{4})\b')
UNIT_RE = re.compile(r'\b(bar|kPa|mbar|psi|°C|degC|km/h|rpm|V|mA|A|%|Nm|ms|s|km|l/h|g/s|mg|µs)\b')


# --- the structured DID description table ------------------------------------------------
#
# An SGBD does not only hold loose strings: most carry a table of DataIdentifier descriptions,
# nine NUL-terminated fields per row, in this order:
#
#     "0xDID", name_de, unit, byte_order, ctype, unused, mul, div, offset
#
# and the conversion is   physical = raw * (mul/div) + offset
#
# This is the difference between knowing a channel's name and being able to read it. It was
# found at plaintext offset 3,770,432 of dme8ff_l.prg and verified against BMW's own words:
# 0x4205's comment states a range of 0..5120 hPa, and 65536 * 20/256 is exactly 5120.
#
# The rows must be parsed from the decoded BYTES, not from the printable-run list above: a
# scalar field like "1.0" or "20" is shorter than the 4-character minimum and is silently
# dropped, which leaves the scaling columns blank while everything looks fine.
#
# A file with no rows at all is a real property of that file -- whole generations of variant
# carry none while their string counts rise normally -- so an empty table is reported as empty,
# never as a decode failure.
# --- the table section ---------------------------------------------------------------------
#
# The real structure of an SGBD, and the only reliable way in.
#
# Every .prg carries a directory of 80-byte entries: a 64-byte NUL-padded table name followed
# by four little-endian u32s -- data offset, an unused word, column count, row count. The data
# is NUL-separated cells: one header row naming the columns, then that many data rows. So the
# shape comes from the file instead of being guessed, which matters because THE ROW LAYOUT
# DIFFERS BY ECU FAMILY: the DME8 files put a DID and its scaling in one nine-field row, while
# the RDC, gearbox and DSC families put the DID in a 16-column SG_FUNKTIONEN table that points
# at a separate 10-column RES_* table holding the scaling. A matcher written for one family
# finds nothing in the other and reports a healthy file as empty.
#
# Established by two agents independently, and verified three ways: 71 of 72 tables in
# rdcuds.prg have contiguous offsets with no gaps; gszfbce.prg yields 306 tables whose
# SG_FUNKTIONEN rows read back exactly 16 fields against their 16-column header with valid UDS
# service bytes; and individual rows were re-read byte-by-byte from the decoded image.
#
# Conversion is   physical = raw * MUL / DIV + ADD   with the column names taken from the
# header row, never assumed.
#
# Use this rather than the printable-run list for anything numeric: a cell such as "1.0",
# "0.0", "32.0" or "high" is shorter than the 4-character minimum and silently vanishes from
# strings(), which leaves scaling columns blank while the file looks fine.
DIR_NAME_RE = re.compile(rb'[A-Za-z0-9_./-]+')


def table_directory(plain):
    """{table name: (data_offset, ncols, nrows)} for every table in the decoded image."""
    out, n, i = {}, len(plain), 0
    while i + 80 <= n:
        name = plain[i:i + 64]
        z = name.find(b'\x00')
        if (3 <= z <= 40 and DIR_NAME_RE.fullmatch(name[:z])
                and name[z:] == b'\x00' * (64 - z)):
            off, _unused, ncols, nrows = struct.unpack('<IIII', plain[i + 64:i + 80])
            if 0 < off < n and 1 <= ncols <= 64 and 0 <= nrows <= 20000:
                head = plain[off:off + 1]
                if head.isalpha() or head == b'_':
                    out.setdefault(name[:z].decode('latin-1'), (off, ncols, nrows))
                    i += 80
                    continue
        i += 1
    return out


def read_table(plain, off, ncols, nrows):
    """(header, [row dicts]) for one table. Cells are NUL-separated, header row first."""
    cells, need, p = [], ncols * (nrows + 1), off
    while len(cells) < need:
        q = plain.find(b'\x00', p)
        if q < 0:
            break
        cells.append(plain[p:q].decode('latin-1'))
        p = q + 1
    header = cells[:ncols]
    rows = [dict(zip(header, cells[ncols * (r + 1):ncols * (r + 2)])) for r in range(nrows)]
    return header, rows


def tables(path, key=XOR_KEY):
    """(decoded bytes, {name: (offset, ncols, nrows)}) -- the usual entry point."""
    plain = decode(path, key)[1]
    return plain, table_directory(plain)


ROW_RE = re.compile(rb'0[xX]([0-9A-Fa-f]{4})\x00')
ROW_FIELDS = 9
BYTE_ORDERS = ('High', 'Low')
CTYPES = ('unsigned char', 'signed char', 'unsigned int', 'signed int',
          'unsigned long', 'signed long', 'float', 'double', 'string', 'data',
          'motorola float', 'intel float')


def did_table(plain):
    """Every nine-field DID measurement row in the de-obfuscated bytes, keyed by DID.

    DME8-FAMILY ONLY. Other families use the SG_FUNKTIONEN -> RES_* pointer shape and return
    nothing here; that is a property of the family, not an empty file. Prefer table_directory.

    A file holds SEVERAL tables with different row shapes -- the first 0x4300 in dme8ff_l.prg
    belongs to a three-field seat-switch table at offset 3,328,492, while the measurement table
    is at 3,770,153 -- so taking the first match for a DID silently returns a row from the wrong
    table. Hence the validator: a row counts only when field 3 is a byte order, field 4 is a C
    type, and mul/div/offset all parse as numbers. Rows that fail are skipped, not guessed at.

    Verified on dme8ff_l.prg: 0x4205 gives mul 20.0, div 256.0, offset 0.0, and an unsigned int
    full scale of 65535 * 20/256 = 5120, exactly the "0...5120hPa" range BMW states in that
    DID's own description. And 0x580F gives 0.75 / 1.0 / -48.0, under which the raw 77 we
    measured on the car is 9.75 C, the value the app displayed.
    """
    rows = {}
    for m in ROW_RE.finditer(plain):
        fields, pos = [], m.start()
        for _ in range(ROW_FIELDS):
            end = plain.find(b'\x00', pos)
            if end < 0 or end - pos > 250:
                fields = []
                break
            fields.append(plain[pos:end].decode('latin-1'))
            pos = end + 1
        if len(fields) != ROW_FIELDS:
            continue
        did, name, unit, order, ctype, unused, mul, div, off = fields
        if order not in BYTE_ORDERS or ctype not in CTYPES or not name:
            continue
        # BMW leaves the scaling blank ("-") on many rows. Those are still named channels, so
        # they are kept with scaling None rather than dropped: "named but unscaled" is a fact
        # about the data, and dropping them would under-report the catalogue by two thirds.
        def num(v):
            try:
                return float(v)
            except ValueError:
                return None
        mul_f, div_f, off_f = num(mul), num(div), num(off)
        rows[did[2:].upper()] = {
            'name_de': name, 'unit': unit, 'byte_order': order, 'ctype': ctype,
            'mul': mul_f, 'div': div_f, 'offset': off_f,
            'scaled': mul_f is not None and div_f not in (None, 0),
            'mul_raw': mul, 'div_raw': div, 'offset_raw': off, 'spare': unused,
        }
    return rows


def convert(row, raw):
    """physical = raw * (mul/div) + offset, or None where the scaling is not written down."""
    if row.get('div') in (None, 0) or row.get('mul') is None:
        return None
    return raw * (row['mul'] / row['div']) + (row.get('offset') or 0.0)


def find_key(data, targets=(b'REIFEN', b'DRUCK', b'STAT_', b'JOBNAME', b'RESULT')):
    """Return (key, score) pairs best-first. The margin matters more than the winner."""
    scored = []
    for k in range(1, 256):
        x = bytes(b ^ k for b in data)
        scored.append((sum(x.count(t) for t in targets), k))
    scored.sort(reverse=True)
    return [(k, s) for s, k in scored if s]


def decode(path, key=XOR_KEY):
    """(raw, de-obfuscated). translate() is C-speed; a per-byte generator costs about a
    second per megabyte, which is minutes across the 1,243-file set."""
    raw = open(path, 'rb').read()
    return raw, raw.translate(bytes(b ^ key for b in range(256)))


def strings(plain):
    return [m.decode('latin-1') for m in PRINTABLE.findall(plain)]


def parse(path, key=XOR_KEY):
    raw, plain = decode(path, key)
    s = strings(plain)
    out = {
        'file': path.rsplit('/', 1)[-1],
        'bytes': len(raw),
        'readable_before': len(strings(raw)),
        'readable_after': len(s),
        'jobs': [], 'results': [], 'args': [], 'stats': [],
        'dids': {}, 'units': {}, 'comments': [],
        'did_table': did_table(plain),
    }
    for t in s:
        if t.startswith('JOBNAME:'):
            out['jobs'].append(t[len('JOBNAME:'):].strip())
        elif t.startswith('RESULT:'):
            out['results'].append(t[len('RESULT:'):].strip())
        elif re.fullmatch(r'ARG_[0-9A-Za-zx_]+', t):
            out['args'].append(t)
        elif re.fullmatch(r'STAT_[A-Z0-9_]+', t):
            out['stats'].append(t)
        elif re.fullmatch(r'STATUS_[A-Z0-9_]+', t):
            out['args'].append(t)
        if 'JOBCOMMENT:' in t or 'RESULTCOMMENT:' in t:
            out['comments'].append(t)
        for d in DID_RE.findall(t):
            out['dids'].setdefault(d.upper(), []).append(t[:200])
        u = UNIT_RE.search(t)
        if u and len(t) < 240:
            out['units'].setdefault(u.group(1), []).append(t[:200])
    for k in ('jobs', 'results', 'args', 'stats'):
        out[k] = sorted(set(out[k]))
    out['strings'] = s
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('files', nargs='+')
    ap.add_argument('--find-key', action='store_true',
                    help='report the best XOR keys and their scores instead of decoding')
    ap.add_argument('--json', help='write the parsed result for every file here')
    ap.add_argument('--dump', help='write the de-obfuscated bytes of the first file here')
    ap.add_argument('--grep', help='print only strings matching this regex (case-insensitive)')
    ap.add_argument('--tables', action='store_true', help='list the table directory')
    ap.add_argument('--table', action='append', default=[], help='dump this table by name')
    ap.add_argument('--did', action='append', default=[],
                    help='print the table row for this DataIdentifier, e.g. --did 586F')
    args = ap.parse_args()

    if args.find_key:
        for f in args.files:
            cands = find_key(open(f, 'rb').read())
            print('%s: %s' % (f.rsplit("/", 1)[-1],
                              ', '.join('0x%02X=%d' % (k, s) for k, s in cands[:4]) or 'no hits'))
        return 0

    all_out = []
    for f in args.files:
        p = parse(f)
        all_out.append(p)
        if args.tables or args.table:
            plain, d = tables(f)
            if args.tables:
                print('%s: %d tables' % (p['file'], len(d)))
                for name in sorted(d):
                    print('   %-40s off=%-9d cols=%-3d rows=%d' % ((name,) + d[name]))
            for name in args.table:
                if name not in d:
                    print('%s: no table %r' % (p['file'], name))
                    continue
                hdr, rows = read_table(plain, *d[name])
                print('%s: %s  %s' % (p['file'], name, hdr))
                for r in rows[:40]:
                    print('   ' + ' | '.join(r.get(h, '') for h in hdr))
                if len(rows) > 40:
                    print('   ... %d more rows' % (len(rows) - 40))
        for d in args.did:
            row = p['did_table'].get(d.upper().replace('0X', ''))
            if row:
                print('%s  %s  %s [%s]  %s  x%s/%s %+s' % (
                    p['file'], d.upper(), row['name_de'], row['unit'],
                    row['ctype'], row['mul_raw'], row['div_raw'], row['offset_raw']))
        if args.grep:
            rx = re.compile(args.grep, re.I)
            for t in p['strings']:
                if rx.search(t):
                    print('%s\t%s' % (p['file'], t[:240]))
        else:
            print('%s  %d bytes  readable %d -> %d  jobs=%d results=%d stats=%d dids=%d'
                  % (p['file'], p['bytes'], p['readable_before'], p['readable_after'],
                     len(p['jobs']), len(p['results']), len(p['stats']), len(p['dids'])), end='')
            print('  did_table=%d' % len(p['did_table']))
    if args.dump:
        open(args.dump, 'wb').write(decode(args.files[0])[1])
    if args.json:
        for p in all_out:
            p.pop('strings', None)
        json.dump(all_out, open(args.json, 'w'), indent=1, sort_keys=True)
    return 0


if __name__ == '__main__':
    sys.exit(main())
