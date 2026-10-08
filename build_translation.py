import os
import sys
import glob
import struct
import zlib
import re
import openpyxl

KEY = b'\xD3\x6F\xAC\x96'

# ─────────────────────────────────────────────────────────────────────────────
# RU_F таблица трансляции (Кириллица -> CP1252 латиница шрифта)
# ─────────────────────────────────────────────────────────────────────────────
_RU_F_UPPER = {
    'A': 'А', 'B': 'Б', 'C': 'В', 'D': 'Г', 'E': 'Д', 'F': 'Е',
    'G': 'Ж', 'H': 'З', 'I': 'И', 'J': 'Й', 'K': 'К', 'L': 'Л',
    'M': 'М', 'N': 'Н', 'O': 'О', 'P': 'П', 'Q': 'Р', 'R': 'С',
    'S': 'Т', 'T': 'У', 'U': 'Ф', 'V': 'Х', 'W': 'Ц', 'X': 'Ч',
    'Y': 'Ш', 'Z': 'Щ',
}
_RU_F_LOWER = {k.lower(): v.lower() for k, v in _RU_F_UPPER.items()}

_CYR_TO_LATIN = {}
for _lat, _cyr in _RU_F_UPPER.items():
    _CYR_TO_LATIN[_cyr] = _lat
for _lat, _cyr in _RU_F_LOWER.items():
    _CYR_TO_LATIN[_cyr] = _lat

_CYR_SPECIAL = {
    'Ъ': '[',   'Ь': ']',   'ё': '`',
    'э': '{',   'ы': '|',   'я': '}',
    'Ы': '\xa1',
    'ь': '&',
    'ъ': '+',
    'Ю': '%',
    'ю': '$',
    '—': '#',
    'Я': '>',
    'Ё': '<',
    '«': '"',
    '»': '"',
    'Э': '=',
    'Й': 'J',   'й': 'j',
    '…': '...',  # 3 dots
}

_FULL_TABLE = {}
_FULL_TABLE.update(_CYR_TO_LATIN)
_FULL_TABLE.update(_CYR_SPECIAL)

def apply_ru_f(text: str) -> str:
    if not text:
        return text
    # Clean up Excel artifacts
    text = text.replace('_x000D_', '').replace('\r', '')
    text = text.replace(' \\n ', ' ').replace(' \\n', ' ').replace('\\n ', ' ').replace('\\n', ' ')
    text = text.replace('…', '...')
    # Replace fullwidth / Japanese punctuation with standard ASCII
    text = text.replace('（', '(').replace('）', ')')
    text = text.replace('「', '"').replace('」', '"')
    text = text.replace('『', '"').replace('』', '"')
    text = text.replace('【', '[').replace('】', ']')
    text = text.replace('　', ' ')  # Japanese ideographic space -> ASCII space
    text = text.replace('、', ', ').replace('。', '. ')
    text = text.replace('！', '!').replace('？', '?')
    text = text.replace('“', '"').replace('”', '"').replace('„', '"')
    return ''.join(_FULL_TABLE.get(ch, ch) for ch in text)

def encode_dialogue_bytes(text: str, encoding: str = 'cp1252') -> bytes:
    SPECIAL_MAP = {
        '♪': b'\x81\xf4',  # Shift-JIS musical note (U+266A)
    }
    if not any(c in text for c in SPECIAL_MAP):
        return text.encode(encoding, errors='replace')
    
    result = bytearray()
    curr = []
    for ch in text:
        if ch in SPECIAL_MAP:
            if curr:
                result.extend(''.join(curr).encode(encoding, errors='replace'))
                curr = []
            result.extend(SPECIAL_MAP[ch])
        else:
            curr.append(ch)
    if curr:
        result.extend(''.join(curr).encode(encoding, errors='replace'))
    return bytes(result)

def decrypt(buf, k):
    res = bytearray(len(buf))
    for i in range(len(buf)):
        res[i] = buf[i] ^ k[i & 3]
    return bytes(res)

def make_swap(*args):
    bs = bytearray(range(256))
    for i, j in args:
        bs[i], bs[j] = bs[j], bs[i]
    return bs

NLSwaps = ((6, 53), (9, 11), (12, 16), (13, 19), (21, 27), (28, 30), (32, 35), (38, 41), (44, 47))
NLMapV000 = make_swap((3, 72), (17, 25), (46, 50), *NLSwaps)
NLMapV000_Rev = bytearray(256)
for orig_idx, swapped_val in enumerate(NLMapV000):
    NLMapV000_Rev[swapped_val] = orig_idx

def pack_ypf(file_dict, output_ypf_path, version=290):
    fents = []
    for rel_path, data in sorted(file_dict.items()):
        name_bytes = rel_path.encode('ascii')
        crc_name = zlib.crc32(name_bytes) & 0xFFFFFFFF
        ul = len(data)
        compressed = zlib.compress(data, level=9)
        if len(compressed) < ul:
            c = 1
            stored_data = compressed
        else:
            c = 0
            stored_data = data
            
        cl = len(stored_data)
        fh = zlib.adler32(stored_data) & 0xFFFFFFFF
        k = 0
        fents.append({
            'name_bytes': name_bytes,
            'crc_name': crc_name,
            'k': k, 'c': c, 'ul': ul, 'cl': cl, 'fh': fh,
            'data': stored_data
        })
        
    num_entries = len(fents)
    dir_size = 0
    for ent in fents:
        dir_size += 5 + len(ent['name_bytes']) + 18
        
    total_hdr_size = 32 + dir_size
    out_buf = bytearray()
    out_buf.extend(struct.pack('<4s3I16s', b'YPF\x00', version, num_entries, dir_size, b'\x00'*16))
    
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
    for ent in fents:
        out_buf.extend(ent['data'])
        
    with open(output_ypf_path, 'wb') as f:
        f.write(out_buf)

def import_translations(xlsx_path):
    print(f"Loading workbook: {xlsx_path}...")
    wb = openpyxl.load_workbook(xlsx_path, data_only=True)
    translations = {}
    
    for sheet in wb.sheetnames:
        ws = wb[sheet]
        sheet_trans = {}
        for row in range(2, ws.max_row + 1):
            row_id = ws.cell(row=row, column=1).value
            tl = ws.cell(row=row, column=5).value
            tlc = ws.cell(row=row, column=6).value
            
            chosen = tlc if (tlc is not None and str(tlc).strip() != '') else tl
            if chosen is not None and str(chosen).strip() != '':
                raw_val = str(chosen).replace('_x000D_', '').replace('\r', '').strip()
                encoded_val = apply_ru_f(raw_val)
                sheet_trans[int(row_id)] = encoded_val
                
        if sheet_trans:
            translations[sheet] = sheet_trans
            
    print(f"Found translated sheets: {len(translations)}")
    return translations

CHAR_NAME_MAP = {
    'おじいさん': 'Старик',
    'おばあさん': 'Старушка',
    'お化け女': 'Призрак девушки',
    'お化け女＠お化け？': 'Призрак девушки＠Призрак?',
    'ご先祖様': 'Предок',
    'ご先祖様＠？？？': 'Предок＠？？？',
    'さやか': 'Саяка',
    'さやか＆怜': 'Саяка и Рэй',
    'さやか＆美咲': 'Саяка и Мисаки',
    'さやか＠？？？': 'Саяка＠？？？',
    'テニス部員Ａ': 'Член теннисного клуба А',
    'テニス部員Ｂ': 'Член теннисного клуба Б',
    'テニス部員Ｃ': 'Член теннисного клуба В',
    'ドラ': 'Дора',
    'ネコ': 'Кот',
    'ネコ＠？？？': 'Кот＠？？？',
    '一同': 'Все',
    '剛毅': 'Гоки',
    '化け猫': 'Бакэнэко',
    '司': 'Цукаса',
    '女子学生Ａ': 'Ученица А',
    '女子学生Ｂ': 'Ученица Б',
    '女子学生Ｃ': 'Ученица В',
    '女性': 'Женщина',
    '女性＠職員さん': 'Женщина＠Сотрудница',
    '女性＠通行人': 'Женщина＠Прохожая',
    '子供Ａ': 'Ребёнок А',
    '子供Ｂ': 'Ребёнок Б',
    '巨人男＠巨人？': 'Великан＠Великан?',
    '怜': 'Рэй',
    '怜＠？？？': 'Рэй＠？？？',
    '教師女': 'Учительница',
    '教師男': 'Учитель',
    '朔夜': 'Сакуя',
    '朔夜＆陽南': 'Сакуя и Хина',
    '朔夜＠子猫Ｂ': 'Сакуя＠Котёнок Б',
    '朔夜＠猫': 'Сакуя＠Кошка',
    '朔夜＠？？？': 'Сакуя＠？？？',
    '桜虎': 'Око',
    '桜虎＠？？？': 'Око＠？？？',
    '父レイ': 'Отец Рэй',
    '父レイ＠？？？': 'Отец Рэй＠？？？',
    '父親': 'Отец',
    '父親＠？？？': 'Отец＠？？？',
    '男子学生Ａ': 'Ученик А',
    '男子学生Ｂ': 'Ученик Б',
    '男子学生Ｃ': 'Ученик В',
    '男子学生Ｃ＠日直': 'Ученик В＠Дежурный',
    '真央': 'Мао',
    '真央＠？？？': 'Мао＠？？？',
    '神主さん': 'Священник',
    '美咲': 'Мисаки',
    '美咲＠？？？': 'Мисаки＠？？？',
    '裏ヒナ': 'Ура-Хина',
    '裏ヒナ＠？？？': 'Ура-Хина＠？？？',
    '陽南': 'Хина',
    '陽南＠子猫Ａ': 'Хина＠Котёнок А',
    '陽南＠？？？': 'Хина＠？？？',
    '黒服Ａ': 'Телохранитель А',
    '黒服Ｂ': 'Телохранитель Б',
    '黒服Ｃ': 'Телохранитель В',
    '黒服Ｄ': 'Телохранитель Г',
    '陽南＠シロ': 'Хина＠Белыш',
    '司＠？？？': 'Цукаса＠？？？',
    '子供Ｃ': 'Ребёнок В',
    '女子学生Ｄ': 'Ученица Г',
    '皆': 'Все',
    '剛毅＠？？？': 'Гоки＠？？？',
    '朔夜＠クロ': 'Сакуя＠Черныш',
    '男子学生Ｄ': 'Ученик Г',
}

JP_DISP_NAME_TO_RU = {
    '司': 'Цукаса',
    '美咲': 'Мисаки',
    '陽南': 'Хина',
    'さやか': 'Саяка',
    '怜': 'Рэй',
    '朔夜': 'Сакуя',
    '真央': 'Мао',
    '桜虎': 'Око',
    '剛毅': 'Гоки',
    '？？？': '？？？',
    '子猫Ａ': 'Котёнок А',
    '子猫Ｂ': 'Котёнок Б',
    'シロ': 'Белыш',
    'クロ': 'Черныш',
    '皆': 'Все',
    '父親': 'Отец',
    '男子学生Ａ': 'Ученик А',
    '男子学生Ｂ': 'Ученик Б',
    '男子学生Ｃ': 'Ученик В',
    '男子学生Ｄ': 'Ученик Г',
    '女子学生Ａ': 'Ученица А',
    '女子学生Ｂ': 'Ученица Б',
    '女子学生Ｃ': 'Ученица В',
    '女子学生Ｄ': 'Ученица Г',
    'おじいさん': 'Старик',
    'おばあさん': 'Старушка',
    '女性？': 'Женщина?',
    'ご先祖様': 'Предок',
    'テニス部員Ａ': 'Член теннисного клуба А',
    'テニス部員Ｂ': 'Член теннисного клуба Б',
    'テニス部員Ｃ': 'Член теннисного клуба В',
    'ドラ': 'Дора',
    '猫': 'Кот',
    '教師': 'Учитель',
    '黒服Ａ': 'Телохранитель А',
    '黒服Ｂ': 'Телохранитель Б',
    '黒服Ｃ': 'Телохранитель В',
    '黒服Ｄ': 'Телохранитель Г',
    '子供Ａ': 'Ребёнок А',
    '子供Ｂ': 'Ребёнок Б',
    '子供Ｃ': 'Ребёнок В',
    '職員さん': 'Сотрудница',
    '通行人': 'Прохожая',
    '女性': 'Женщина',
    '神主さん': 'Священник',
    '日直': 'Дежурный',
    '怜の父': 'Отец Рэй',
    '陽南？': 'Хина?',
    '一同': 'Все',
    'さやか＆怜': 'Саяка и Рэй',
    'さやか＆美咲': 'Саяка и Мисаки',
    '朔夜＆陽南': 'Сакуя и Хина',
}

def get_encoded_name_prefix(orig_prefix_bytes, char_name_jp):
    if not orig_prefix_bytes:
        return b''
    # If we know Russian translation of character name
    ru_name = CHAR_NAME_MAP.get(char_name_jp)
    if ru_name:
        encoded_name = apply_ru_f(ru_name)
    else:
        encoded_name = apply_ru_f(char_name_jp)
    # Output bracket prefix: 【 + encoded_name + 】
    # 【 = 0x81 0x79, 】 = 0x81 0x7A in CP932
    return b'\x81\x79' + encode_dialogue_bytes(encoded_name, 'cp1252') + b'\x81\x7a'

def visual_len(s: str) -> int:
    length = 0
    for ch in s:
        if ch in ('♪', '【', '】'):
            length += 2
        else:
            length += 1
    return length

def pad_to_width(s: str, target_width: int = 56) -> str:
    s = s.rstrip(' ')
    vlen = visual_len(s)
    if vlen < target_width:
        return s + (' ' * (target_width - vlen))
    return s

def merge_surplus_lines(lines: list[str], target_width: int = 56) -> str:
    if not lines:
        return ''
    if len(lines) == 1:
        return lines[0]
    result = []
    for line in lines[:-1]:
        result.append(pad_to_width(line, target_width))
    result.append(lines[-1])
    return ''.join(result)

def patch_ybn(orig_ybn_path, sheet_trans, encoding='cp1252'):
    with open(orig_ybn_path, 'rb') as f:
        oriStm = bytearray(f.read())
        
    magic, ver, inst_cnt, code_sz, arg_sz, res_sz, off_sz, resv = struct.unpack('<4sIIIIIII', oriStm[:32])
    if magic != b'YSTB':
        return oriStm

    p = 32
    oriStm[p:p+code_sz] = decrypt(oriStm[p:p+code_sz], KEY)
    p += code_sz
    oriStm[p:p+arg_sz] = decrypt(oriStm[p:p+arg_sz], KEY)
    p += arg_sz
    oriStm[p:p+res_sz] = decrypt(oriStm[p:p+res_sz], KEY)
    p += res_sz
    oriStm[p:p+off_sz] = decrypt(oriStm[p:p+off_sz], KEY)

    p_inst = 32
    insts = []
    for i in range(inst_cnt):
        op, arg_cnt, unk = struct.unpack('<BBH', oriStm[p_inst:p_inst+4])
        p_inst += 4
        insts.append({'op': op, 'arg_cnt': arg_cnt})

    p_arg = 32 + code_sz
    rargs = []
    for i in range(arg_sz // 12):
        val, typ, rsize, roff = struct.unpack('<HHII', oriStm[p_arg:p_arg+12])
        p_arg += 12
        rargs.append({'val': val, 'typ': typ, 'res_size': rsize, 'res_off': roff})

    code_bytes = bytearray(oriStm[32 : 32+code_sz])
    res_start = 32 + code_sz + arg_sz
    arg_bytes = bytearray(oriStm[32+code_sz : 32+code_sz+arg_sz])
    res_tail = bytearray()
    res_new_offset = res_sz

    rarg_idx = 0
    item_idx = 1
    name_regex = re.compile(r'^【(.*?)】(.*)$', re.DOTALL)

    current_dialogue_slots = []
    current_char = ''

    def flush_dialogue():
        nonlocal current_dialogue_slots, current_char, item_idx, res_new_offset
        if not current_dialogue_slots:
            return
        if item_idx in sheet_trans:
            raw_trans = sheet_trans[item_idx]
            raw_lines = [line.strip('\r').strip() for line in raw_trans.split('\n') if line.strip('\r').strip()]
            
            num_slots = len(current_dialogue_slots)
            
            # If user provided fewer lines than slots, or lines that were prematurely wrapped:
            # Check if joining them or word-wrapping them produces a better layout
            # If total text length <= 54 * num_slots:
            # We can re-wrap the entire text into lines of max ~54 chars
            # But only re-wrap if raw_lines has 1 line, or if any line is very short while there's text after it
            full_text = ' '.join(raw_lines)
            WRAP_LIMIT = 52
            TARGET_WIDTH = 56
            
            # Wrap lines by words up to WRAP_LIMIT (52 chars)
            if len(raw_lines) == 1:
                words = full_text.split(' ')
                wrapped = []
                cur = ''
                for w in words:
                    if not cur:
                        cur = w
                    elif visual_len(cur) + 1 + visual_len(w) <= WRAP_LIMIT:
                        cur += ' ' + w
                    else:
                        wrapped.append(cur)
                        cur = w
                if cur:
                    wrapped.append(cur)
                trans_lines = wrapped
            else:
                trans_lines = []
                for l in raw_lines:
                    if visual_len(l) > WRAP_LIMIT:
                        words = l.split(' ')
                        cur = ''
                        for w in words:
                            if not cur:
                                cur = w
                            elif visual_len(cur) + 1 + visual_len(w) <= WRAP_LIMIT:
                                cur += ' ' + w
                            else:
                                trans_lines.append(cur)
                                cur = w
                        if cur:
                            trans_lines.append(cur)
                    else:
                        trans_lines.append(l)
            
            # If translation has fewer lines than slots, fill remainder with empty strings
            while len(trans_lines) < num_slots:
                trans_lines.append('')
                
            # If translation has more lines than slots, merge surplus lines into the last slot with space padding
            if len(trans_lines) > num_slots:
                merged_last = merge_surplus_lines(trans_lines[num_slots-1:], target_width=TARGET_WIDTH)
                trans_lines = trans_lines[:num_slots-1] + [merged_last]

            for s_idx, (slot_rarg_idx, slot_inst_idx, orig_prefix_bytes) in enumerate(current_dialogue_slots):
                line_text = trans_lines[s_idx]
                line_bytes = encode_dialogue_bytes(line_text, encoding)
                
                # Prepend character name plate prefix on slot 0 if original had character name brackets
                if s_idx == 0 and orig_prefix_bytes:
                    prefix = get_encoded_name_prefix(orig_prefix_bytes, current_char)
                    final_bytes = prefix + line_bytes
                else:
                    final_bytes = line_bytes

                arg_pos = slot_rarg_idx * 12
                new_size = len(final_bytes)
                struct.pack_into('<II', arg_bytes, arg_pos + 4, new_size, res_new_offset)
                res_tail.extend(final_bytes)
                res_new_offset += new_size

                # If this slot became empty and it's not the last slot, convert following 0x55 (newline) to NOP (0x00)
                if line_text == '' and s_idx > 0:
                    # check if previous instruction was 0x55
                    inst_pos = (slot_inst_idx - 1) * 4
                    if inst_pos >= 0 and code_bytes[inst_pos] == 0x55:
                        code_bytes[inst_pos] = 0x00 # NOP

        item_idx += 1
        current_dialogue_slots = []
        current_char = ''

    for inst_idx, inst in enumerate(insts):
        op = inst['op']
        cnt = inst['arg_cnt']
        if op == 0x5a and cnt == 1:
            rarg = rargs[rarg_idx]
            p_res = res_start + rarg['res_off']
            orig_raw = bytes(oriStm[p_res : p_res + rarg['res_size']])
            try:
                orig_str = orig_raw.decode('cp932')
            except:
                orig_str = ''
            orig_prefix_bytes = None
            if orig_raw.startswith(b'\x81\x79'):
                bracket_end = orig_raw.find(b'\x81\x7a')
                if bracket_end != -1:
                    orig_prefix_bytes = orig_raw[:bracket_end + 2]

            m = name_regex.match(orig_str)
            if m:
                if current_dialogue_slots and m.group(1) != current_char:
                    flush_dialogue()
                current_char = m.group(1)

            current_dialogue_slots.append((rarg_idx, inst_idx, orig_prefix_bytes))

        elif op == 0x3F:
            flush_dialogue()

        elif op == 0x1d and cnt >= 2:
            flush_dialogue()
            args = []
            for j in range(cnt):
                ra = rargs[rarg_idx + j]
                p_res = res_start + ra['res_off']
                raw = b''
                if ra['typ'] == 3:
                    rtype, rlen = struct.unpack('<BH', oriStm[p_res:p_res+3])
                    raw = bytes(oriStm[p_res+3 : p_res+3+rlen])
                args.append((ra['typ'], raw, j))
                
            first_raw = args[0][1].strip(b'\"\'').lower()
            if first_raw == b'es.sel.set':
                for a_typ, a_raw, arg_offset_idx in args[1:]:
                    val = a_raw.decode('cp932', errors='ignore').strip('\"\'')
                    if val and val not in ('', "''", '""'):
                        if item_idx in sheet_trans:
                            new_val = sheet_trans[item_idx]
                            encoded_text = b'"' + encode_dialogue_bytes(new_val, encoding) + b'"'
                            packed_res = struct.pack('<BH', 0x4D, len(encoded_text)) + encoded_text
                            
                            arg_pos = (rarg_idx + arg_offset_idx) * 12
                            new_size = len(packed_res)
                            struct.pack_into('<II', arg_bytes, arg_pos + 4, new_size, res_new_offset)
                            res_tail.extend(packed_res)
                            res_new_offset += new_size
                        item_idx += 1
                        
        rarg_idx += cnt

    flush_dialogue()

    new_hdr = bytearray(oriStm[:32])
    struct.pack_into('<I', new_hdr, 20, res_sz + len(res_tail))

    new_ybn = bytearray()
    new_ybn.extend(new_hdr)
    new_ybn.extend(code_bytes)
    new_ybn.extend(arg_bytes)
    new_ybn.extend(oriStm[res_start : res_start+res_sz])
    new_ybn.extend(res_tail)
    new_ybn.extend(oriStm[res_start+res_sz : res_start+res_sz+off_sz])

    p = 32
    new_ybn[p:p+code_sz] = decrypt(new_ybn[p:p+code_sz], KEY)
    p += code_sz
    new_ybn[p:p+arg_sz] = decrypt(new_ybn[p:p+arg_sz], KEY)
    p += arg_sz
    new_res_sz = res_sz + len(res_tail)
    new_ybn[p:p+new_res_sz] = decrypt(new_ybn[p:p+new_res_sz], KEY)
    p += new_res_sz
    new_ybn[p:p+off_sz] = decrypt(new_ybn[p:p+off_sz], KEY)

    return bytes(new_ybn)

def patch_special_ybn(orig_ybn_path, replacements):
    with open(orig_ybn_path, 'rb') as f:
        oriStm = bytearray(f.read())
        
    magic, ver, inst_cnt, code_sz, arg_sz, res_sz, off_sz, resv = struct.unpack('<4sIIIIIII', oriStm[:32])
    if magic != b'YSTB':
        return oriStm

    code_start = 32
    arg_start = 32 + code_sz
    res_start = 32 + code_sz + arg_sz
    off_start = res_start + res_sz

    code_bytes = decrypt(oriStm[code_start : arg_start], KEY)
    arg_bytes = bytearray(decrypt(oriStm[arg_start : res_start], KEY))
    res_bytes = bytearray(decrypt(oriStm[res_start : off_start], KEY))
    off_bytes = decrypt(oriStm[off_start : off_start + off_sz], KEY)

    res_new_offset = res_sz
    res_tail = bytearray()

    num_args = arg_sz // 12
    for i in range(num_args):
        val, typ, rsz, roff = struct.unpack_from('<HHII', arg_bytes, i * 12)
        if typ == 3 and roff < len(res_bytes):
            raw_res = res_bytes[roff : roff + rsz]
            # check if string matches any replacement
            for orig_text, new_text in replacements.items():
                orig_sjis = orig_text.encode('cp932')
                if orig_sjis in raw_res:
                    ru_f = apply_ru_f(new_text)
                    new_str = f'"{ru_f}"'.encode('ascii')
                    new_packed = struct.pack('<BH', 0x4D, len(new_str)) + new_str
                    new_sz = len(new_packed)
                    struct.pack_into('<II', arg_bytes, i * 12 + 4, new_sz, res_new_offset)
                    res_tail.extend(new_packed)
                    res_new_offset += new_sz
                    print(f"  [Special patch] Replaced -> '{new_text}' ({ru_f})")
                    break

    new_res_sz = res_sz + len(res_tail)
    new_hdr = bytearray(oriStm[:32])
    struct.pack_into('<I', new_hdr, 20, new_res_sz)

    new_ybn = bytearray()
    new_ybn.extend(new_hdr)
    new_ybn.extend(decrypt(code_bytes, KEY))
    new_ybn.extend(decrypt(arg_bytes, KEY))
    new_ybn.extend(decrypt(res_bytes + res_tail, KEY))
    new_ybn.extend(decrypt(off_bytes, KEY))
    return bytes(new_ybn)

def patch_name_registration_ybn(orig_ybn_path):
    with open(orig_ybn_path, 'rb') as f:
        oriStm = bytearray(f.read())
        
    magic, ver, inst_cnt, code_sz, arg_sz, res_sz, off_sz, resv = struct.unpack('<4sIIIIIII', oriStm[:32])
    if magic != b'YSTB':
        return oriStm

    code_start = 32
    arg_start = 32 + code_sz
    res_start = 32 + code_sz + arg_sz
    off_start = res_start + res_sz

    code_bytes = decrypt(oriStm[code_start : arg_start], KEY)
    arg_bytes = bytearray(decrypt(oriStm[arg_start : res_start], KEY))
    res_bytes = bytearray(decrypt(oriStm[res_start : off_start], KEY))
    off_bytes = decrypt(oriStm[off_start : off_start + off_sz], KEY)

    rargs = [struct.unpack_from('<HHII', arg_bytes, i * 12) for i in range(arg_sz // 12)]

    res_new_offset = res_sz
    res_tail = bytearray()

    def add_res_str(s_str: str) -> tuple[int, int]:
        nonlocal res_new_offset, res_tail
        s_bytes = b'"' + encode_dialogue_bytes(s_str, 'cp1252') + b'"'
        packed = struct.pack('<BH', 0x4D, len(s_bytes)) + s_bytes
        off = res_new_offset
        sz = len(packed)
        res_tail.extend(packed)
        res_new_offset += sz
        return sz, off

    def add_res_raw(raw_content: bytes) -> tuple[int, int]:
        """Add a raw resource string. raw_content is the full content including outer quotes."""
        nonlocal res_new_offset, res_tail
        packed = struct.pack('<BH', 0x4D, len(raw_content)) + raw_content
        off = res_new_offset
        sz = len(packed)
        res_tail.extend(packed)
        res_new_offset += sz
        return sz, off

    # 1. Update MARK.SET (allowed dialogue opening quotation marks)
    # Colors are determined by SLOT NUMBER, not by the actual character byte:
    #   Slot 1 (arg[3]): original 「 replaced with " -> inherits speech color
    #   Slot 2 (arg[5]): original 『 -> KEEP UNCHANGED (we never generate 『 lines)
    #   Slot 3 (arg[7]): original （ replaced with ASCII (
    #
    # Registering " in BOTH slots 1 and 2 caused the engine to use slot 2 color.
    # Now " is only in slot 1 -> same color as 「 (speech color).
    sz3, off3 = add_res_raw(b"'" + b'"' + b"'")   # " wrapped in single-quotes -> slot 1
    struct.pack_into('<II', arg_bytes, 3 * 12 + 4, sz3, off3)
    # arg[5] slot 2: INTENTIONALLY left untouched - keep original 『 mark and its color
    sz7, off7 = add_res_raw(b'"' + b'(' + b'"')    # ( in double-quotes -> slot 3
    struct.pack_into('<II', arg_bytes, 7 * 12 + 4, sz7, off7)

    # 2. Update all 70 character name entries:
    for idx in range(8, 355, 5):
        tag_arg_idx = idx + 1
        name_arg_idx = idx + 2
        
        orig_tag_raw = res_bytes[rargs[tag_arg_idx][3] : rargs[tag_arg_idx][3] + rargs[tag_arg_idx][2]]
        orig_name_raw = res_bytes[rargs[name_arg_idx][3] : rargs[name_arg_idx][3] + rargs[name_arg_idx][2]]
        
        jp_tag = orig_tag_raw[4:-1].decode('cp932')[1:-1]
        jp_name = orig_name_raw[4:-1].decode('cp932')
        
        ru_name = CHAR_NAME_MAP.get(jp_tag, jp_tag)
        ru_tag_f = apply_ru_f(ru_name)
        ru_disp = JP_DISP_NAME_TO_RU.get(jp_name, ru_name)
        ru_disp_f = apply_ru_f(ru_disp)
        
        # Pack tag: "【<ru_tag_f>】"
        # 【 = 0x81 0x79, 】 = 0x81 0x7A in CP932
        s_tag_bytes = b'"\x81\x79' + encode_dialogue_bytes(ru_tag_f, 'cp1252') + b'\x81\x7a"'
        packed_tag = struct.pack('<BH', 0x4D, len(s_tag_bytes)) + s_tag_bytes
        off_tag = res_new_offset
        sz_tag = len(packed_tag)
        res_tail.extend(packed_tag)
        res_new_offset += sz_tag
        struct.pack_into('<II', arg_bytes, tag_arg_idx * 12 + 4, sz_tag, off_tag)
        
        # Pack name plate display text: "<ru_disp_f>"
        s_name_bytes = b'"' + encode_dialogue_bytes(ru_disp_f, 'cp1252') + b'"'
        packed_name = struct.pack('<BH', 0x4D, len(s_name_bytes)) + s_name_bytes
        off_name = res_new_offset
        sz_name = len(packed_name)
        res_tail.extend(packed_name)
        res_new_offset += sz_name
        struct.pack_into('<II', arg_bytes, name_arg_idx * 12 + 4, sz_name, off_name)

    new_res_sz = res_sz + len(res_tail)
    new_hdr = bytearray(oriStm[:32])
    struct.pack_into('<I', new_hdr, 20, new_res_sz)

    new_ybn = bytearray()
    new_ybn.extend(new_hdr)
    new_ybn.extend(decrypt(code_bytes, KEY))
    new_ybn.extend(decrypt(arg_bytes, KEY))
    new_ybn.extend(decrypt(res_bytes + res_tail, KEY))
    new_ybn.extend(decrypt(off_bytes, KEY))
    print(f"  [Name Registration] Patched {orig_ybn_path} with 70 RU_F tags and name plates!")
    return bytes(new_ybn)

# Special system script string replacements
SPECIAL_PATCHES = {
    'yst00037.ybn': {
        'ゲームを終了します。よろしいですか？': 'Вы уверены, что хотите выйти из игры?',
    },
}

def main():
    xlsx_path = 'nekokoi_translation.xlsx'
    if not os.path.exists(xlsx_path):
        print(f"Error: {xlsx_path} not found!")
        return

    translations = import_translations(xlsx_path)
    
    src_dir = os.path.join('pac', 'bn_orig', 'ysbin')
    all_ybn_paths = sorted(glob.glob(os.path.join(src_dir, '*.ybn')))
    
    file_dict_for_ypf = {}
    
    print("Patching files with RU_F support from untouched originals...")
    updated_count = 0
    for path in all_ybn_paths:
        fname = os.path.basename(path)
        sheet_name = os.path.splitext(fname)[0]
        rel_key = f"ysbin\\{fname}"
        
        if fname == 'yst00140.ybn':
            patched_bytes = patch_name_registration_ybn(path)
            out_bn_path = os.path.join('pac', 'bn', 'ysbin', fname)
            os.makedirs(os.path.dirname(out_bn_path), exist_ok=True)
            with open(out_bn_path, 'wb') as f:
                f.write(patched_bytes)
            file_dict_for_ypf[rel_key] = patched_bytes
            updated_count += 1
        elif sheet_name in translations:
            patched_bytes = patch_ybn(path, translations[sheet_name], encoding='cp1252')
            out_bn_path = os.path.join('pac', 'bn', 'ysbin', fname)
            os.makedirs(os.path.dirname(out_bn_path), exist_ok=True)
            with open(out_bn_path, 'wb') as f:
                f.write(patched_bytes)
            file_dict_for_ypf[rel_key] = patched_bytes
            updated_count += 1
        elif fname in SPECIAL_PATCHES:
            patched_bytes = patch_special_ybn(path, SPECIAL_PATCHES[fname])
            out_bn_path = os.path.join('pac', 'bn', 'ysbin', fname)
            os.makedirs(os.path.dirname(out_bn_path), exist_ok=True)
            with open(out_bn_path, 'wb') as f:
                f.write(patched_bytes)
            file_dict_for_ypf[rel_key] = patched_bytes
            updated_count += 1
        else:
            with open(path, 'rb') as f:
                raw_bytes = f.read()

            # Also keep pac/bn/ysbin updated with clean copy
            out_bn_path = os.path.join('pac', 'bn', 'ysbin', fname)
            if not os.path.exists(out_bn_path):
                os.makedirs(os.path.dirname(out_bn_path), exist_ok=True)
                with open(out_bn_path, 'wb') as f:
                    f.write(raw_bytes)
            file_dict_for_ypf[rel_key] = raw_bytes

    ypf_path = os.path.join('pac', 'bn.ypf')
    print(f"Packing {len(file_dict_for_ypf)} files into {ypf_path} ({updated_count} patched)...")
    pack_ypf(file_dict_for_ypf, ypf_path)
    print("Build completed successfully!")

if __name__ == '__main__':
    main()
