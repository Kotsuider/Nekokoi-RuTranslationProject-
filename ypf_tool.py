import os
import sys
import struct
import zlib
import argparse

NLSwaps = ((6, 53), (9, 11), (12, 16), (13, 19), (21, 27), (28, 30), (32, 35), (38, 41), (44, 47))

def make_swap(*args):
    bs = bytearray(range(256))
    for i, j in args:
        bs[i], bs[j] = bs[j], bs[i]
    return bs

NLMapV000 = make_swap((3, 72), (17, 25), (46, 50), *NLSwaps)
NLMapV000_Rev = bytearray(256)
for orig_idx, swapped_val in enumerate(NLMapV000):
    NLMapV000_Rev[swapped_val] = orig_idx

EXT_K_MAP = {
    '.ybn': 0,
    '.bmp': 1,
    '.png': 2,
    '.jpg': 3,
    '.jpeg': 3,
    '.ogg': 6,
    '.wav': 7,
}

def get_file_type_k(filename):
    ext = os.path.splitext(filename)[1].lower()
    return EXT_K_MAP.get(ext, 0)

def read_ypf_directory(f):
    hdr = f.read(32)
    if len(hdr) < 32 or hdr[:3] != b'YPF':
        raise ValueError('Not a valid YPF archive')
    sig, ver, count, dir_sz_hdr = struct.unpack('<4s3I', hdr[:16])
    raw_dir = f.read(dir_sz_hdr)
    p = 0
    entries = []
    for _ in range(count):
        crc, enc_len = struct.unpack_from('<IB', raw_dir, p)
        p += 5
        raw_len = NLMapV000[enc_len ^ 0xFF]
        name_bytes = bytes([b ^ 0x34 for b in raw_dir[p:p + raw_len]])
        p += raw_len
        k, c, ul, cl, off, fh = struct.unpack_from('<BBIIII', raw_dir, p)
        p += 18
        entries.append({
            'name_bytes': name_bytes,
            'name': name_bytes.decode('cp932', errors='replace'),
            'k': k, 'c': c, 'ul': ul, 'cl': cl, 'off': off, 'fh': fh
        })
    return ver, entries

def extract_ypf(ypf_path, out_dir):
    print('Opening ' + ypf_path + '...')
    with open(ypf_path, 'rb') as f:
        ver, entries = read_ypf_directory(f)
        total = len(entries)
        print('Version: %d, Files to extract: %d' % (ver, total))
        for idx, ent in enumerate(entries, 1):
            out_file = os.path.join(out_dir, ent['name'])
            os.makedirs(os.path.dirname(out_file), exist_ok=True)
            f.seek(ent['off'])
            raw = f.read(ent['cl'])
            if ent['c'] == 1:
                data = zlib.decompress(raw)
            else:
                data = raw
            with open(out_file, 'wb') as out_f:
                out_f.write(data)
            if idx % 100 == 0 or idx == total:
                print('  Extracted %d/%d files...' % (idx, total), end='\r', flush=True)
        print()
    print('Extraction completed to: ' + out_dir)

def pack_entries(fents, out_ypf_path, version=290):
    # CRITICAL: Yu-RIS requires entries in the directory table to be sorted by CRC32!
    fents.sort(key=lambda x: x['crc_name'])

    dir_entries_size = sum(5 + len(e['name_bytes']) + 18 for e in fents)
    dir_sz_hdr = dir_entries_size + 32
    total_hdr_size = 32 + dir_entries_size

    out_buf = bytearray()
    out_buf.extend(struct.pack('<4s3I16s', b'YPF\x00', version, len(fents), dir_sz_hdr, b'\x00' * 16))

    cur_data_off = total_hdr_size
    dir_bytes = bytearray()
    for ent in fents:
        nb = ent['name_bytes']
        enc_len = NLMapV000_Rev[len(nb)] ^ 0xFF
        enc_name = bytes([b ^ 0x34 for b in nb])
        dir_bytes.extend(struct.pack('<IB', ent['crc_name'], enc_len))
        dir_bytes.extend(enc_name)
        dir_bytes.extend(struct.pack('<BBIIII', ent['k'], ent['c'], ent['ul'], ent['cl'], cur_data_off, ent['fh']))
        cur_data_off += ent['cl']

    out_buf.extend(dir_bytes)

    print('Writing to ' + out_ypf_path + '...')
    os.makedirs(os.path.dirname(os.path.abspath(out_ypf_path)), exist_ok=True)
    with open(out_ypf_path, 'wb') as f:
        f.write(out_buf)
        for ent in fents:
            f.write(ent['data'])

    print('Packing completed! Output size: %d bytes.' % os.path.getsize(out_ypf_path))

def pack_folder(in_dir, out_ypf_path, version=290, compress=True):
    print('Scanning files in ' + in_dir + '...')
    file_list = []
    for root, dirs, files in os.walk(in_dir):
        for fname in files:
            full_path = os.path.join(root, fname)
            rel_path = os.path.relpath(full_path, in_dir).replace('/', '\\')
            file_list.append((rel_path, full_path))

    total = len(file_list)
    print('Found %d files. Packing into %s...' % (total, out_ypf_path))

    fents = []
    for idx, (rel_path, full_path) in enumerate(file_list, 1):
        with open(full_path, 'rb') as fp:
            data = fp.read()
        name_bytes = rel_path.encode('cp932')
        crc_name = zlib.crc32(name_bytes) & 0xFFFFFFFF
        ul = len(data)
        
        if compress:
            compressed = zlib.compress(data, level=9)
            if len(compressed) < ul:
                c = 1
                stored_data = compressed
            else:
                c = 0
                stored_data = data
        else:
            c = 0
            stored_data = data

        cl = len(stored_data)
        fh = zlib.adler32(stored_data) & 0xFFFFFFFF
        k = get_file_type_k(rel_path)
        fents.append({
            'name_bytes': name_bytes,
            'crc_name': crc_name,
            'k': k, 'c': c, 'ul': ul, 'cl': cl, 'fh': fh,
            'data': stored_data
        })
        if idx % 100 == 0 or idx == total:
            print('  Processed %d/%d files...' % (idx, total), end='\r', flush=True)
    print()

    pack_entries(fents, out_ypf_path, version=version)

def patch_archive(orig_ypf, mod_dir, out_ypf, compress=True):
    print('Patching ' + orig_ypf + ' with replacements from ' + mod_dir + '...')
    mod_files = {}
    for root, dirs, files in os.walk(mod_dir):
        for fname in files:
            full_path = os.path.join(root, fname)
            rel_path = os.path.relpath(full_path, mod_dir).replace('/', '\\')
            mod_files[rel_path.lower()] = (rel_path, full_path)

    print('Found %d replacement files.' % len(mod_files))

    all_data = {}
    orig_k = {}
    with open(orig_ypf, 'rb') as f:
        ver, entries = read_ypf_directory(f)
        total = len(entries)
        for idx, ent in enumerate(entries, 1):
            f.seek(ent['off'])
            raw = f.read(ent['cl'])
            if ent['c'] == 1:
                data = zlib.decompress(raw)
            else:
                data = raw
            all_data[ent['name']] = data
            orig_k[ent['name']] = ent['k']
            if idx % 100 == 0 or idx == total:
                print('  Read original %d/%d files...' % (idx, total), end='\r', flush=True)
        print()

    replaced = 0
    added = 0
    existing_lower = {k.lower(): k for k in all_data.keys()}
    for key_lower, (rel_path, full_path) in mod_files.items():
        with open(full_path, 'rb') as fp:
            new_data = fp.read()
        if key_lower in existing_lower:
            orig_key = existing_lower[key_lower]
            all_data[orig_key] = new_data
            replaced += 1
        else:
            all_data[rel_path] = new_data
            orig_k[rel_path] = get_file_type_k(rel_path)
            added += 1

    print('Replacements applied: %d replaced, %d newly added.' % (replaced, added))

    fents = []
    for rel_path, data in all_data.items():
        name_bytes = rel_path.encode('cp932')
        crc_name = zlib.crc32(name_bytes) & 0xFFFFFFFF
        ul = len(data)
        if compress:
            compressed = zlib.compress(data, level=9)
            if len(compressed) < ul:
                c = 1
                stored_data = compressed
            else:
                c = 0
                stored_data = data
        else:
            c = 0
            stored_data = data
        cl = len(stored_data)
        fh = zlib.adler32(stored_data) & 0xFFFFFFFF
        k = orig_k.get(rel_path, get_file_type_k(rel_path))
        fents.append({
            'name_bytes': name_bytes,
            'crc_name': crc_name,
            'k': k, 'c': c, 'ul': ul, 'cl': cl, 'fh': fh,
            'data': stored_data
        })

    pack_entries(fents, out_ypf, version=ver)

def main():
    parser = argparse.ArgumentParser(description='Yu-RIS YPF Archiver / Extractor / Patcher (cgsys, cg, bg, etc.)')
    subparsers = parser.add_subparsers(dest='command', required=True)

    p_ext = subparsers.add_parser('unpack', aliases=['extract', 'u', 'x'], help='Unpack a .ypf archive to a folder')
    p_ext.add_argument('archive', help='Path to .ypf file')
    p_ext.add_argument('out_dir', nargs='?', help='Output folder')

    p_pack = subparsers.add_parser('pack', aliases=['p'], help='Pack a folder into a .ypf archive')
    p_pack.add_argument('in_dir', help='Input folder to pack')
    p_pack.add_argument('archive', nargs='?', help='Output .ypf path')
    p_pack.add_argument('--no-compress', action='store_true', help='Do not compress files')

    p_patch = subparsers.add_parser('patch', aliases=['update'], help='Update/inject files into an existing YPF archive')
    p_patch.add_argument('orig_archive', help='Original .ypf archive')
    p_patch.add_argument('mod_dir', help='Folder containing modified/new files')
    p_patch.add_argument('out_archive', nargs='?', help='Output .ypf archive')

    args = parser.parse_args()

    if args.command in ['unpack', 'extract', 'u', 'x']:
        out_dir = args.out_dir or os.path.splitext(args.archive)[0]
        extract_ypf(args.archive, out_dir)

    elif args.command in ['pack', 'p']:
        out_ypf = args.archive or (args.in_dir.rstrip('/\\') + '.ypf')
        pack_folder(args.in_dir, out_ypf, compress=not args.no_compress)

    elif args.command in ['patch', 'update']:
        out_ypf = args.out_archive or args.orig_archive
        patch_archive(args.orig_archive, args.mod_dir, out_ypf, compress=True)

if __name__ == '__main__':
    main()
