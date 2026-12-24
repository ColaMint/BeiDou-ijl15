"""Add eligible capes in 1102097..1103241 to the existing cash-shop Cape tab.

Uses current client Character/String and server XML, preserves existing offers,
backs up both targets, and exports Commodity.img.xml from the resulting WZ.
Does not compile or run the client/server or change database shop overrides.
"""
import argparse
import copy
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import sys
import time
import xml.etree.ElementTree as ET
from collections import Counter, defaultdict

FIRST, LAST = 1102097, 1103241
SN_FIRST, SN_LIMIT = 21100000, 21200000
NEW_TERMS = {'Count': 1, 'Gender': 2, 'OnSale': 1, 'Period': 9999,
             'Price': 888, 'Priority': 8}


def file_hash(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--cape-dir', type=Path, required=True)
    parser.add_argument('--client-dir', type=Path, required=True)
    parser.add_argument('--server-wz', type=Path, required=True)
    args = parser.parse_args()
    sys.path.insert(0, str(args.cape_dir / 'wz-python'))
    from wzpy import WzFile, writer
    from wzpy.properties import WzSubProperty, WzIntProperty
    from wzpy.json_export import node_to_dict

    # Work around this external writer's old long-ASCII sentinel using its
    # existing Unicode path; no edits to the shared library installation.
    encode_string = writer.encode_string
    writer.encode_string = lambda r, s, prefer_ascii=True: encode_string(
        r, s, prefer_ascii=prefer_ascii and len(s) < 127)

    stamp = time.strftime('%Y%m%d-%H%M%S')
    run = args.cape_dir / 'output' / ('cape_commodity_' + stamp)
    run.mkdir(exist_ok=False)
    target = args.client_dir / 'Etc.wz'
    server_target = args.server_wz / 'Etc.wz/Commodity.img.xml'
    original_hashes = {str(p): file_hash(p) for p in (target, server_target)}
    original_xml = server_target.read_bytes()
    staged_wz = run / 'Etc.wz'
    staged_xml = run / 'Commodity.img.xml'
    report = {'range': [FIRST, LAST], 'category': 2, 'category_sub': 11,
              'category_name': '披风', 'new_terms': NEW_TERMS,
              'client_target': str(target), 'server_target': str(server_target),
              'new': [], 'reactivated': [], 'existing_kept': [],
              'missing_name_ids': [], 'missing_equipment_ids': [],
              'installed': False, 'database_overrides_modified': False}

    def image_hash(img):
        r = img.wz_file.reader
        keep = r.position
        r.seek(img.offset)
        value = hashlib.sha256(r.read(img.size)).hexdigest()
        r.seek(keep)
        return value

    def fields(n):
        return {c.name: c.value for c in n.children()}

    def xml_fields(n):
        return {c.attrib['name']: int(c.attrib['value']) if c.tag == 'int'
                else c.attrib['value'] for c in n}

    categories = ET.parse(args.server_wz / 'Etc.wz/Category.img.xml').getroot()
    cape_category = [n for n in categories if xml_fields(n).get('Name') == '披风']
    if len(cape_category) != 1 or any(xml_fields(cape_category[0]).get(k) != v
                                    for k, v in [('Category', 2), ('CategorySub', 11)]):
        raise ValueError('unexpected server Cape category')

    with WzFile.open(str(target), region='GMS', version=83) as etc, \
            WzFile.open(str(args.client_dir / 'Character.wz'), region='GMS', version=83) as character, \
            WzFile.open(str(args.client_dir / 'String.wz'), region='GMS', version=83) as strings:
        untouched = {path: image_hash(img) for path, img in etc.root.walk_images()
                     if path != 'Commodity.img'}
        category = etc.root.images['Category.img']
        client_category = [n for n in category.children() if fields(n).get('Name') == '披风']
        if len(client_category) != 1 or fields(client_category[0]) != xml_fields(cape_category[0]):
            raise ValueError('client/server Cape categories differ')
        im = etc.root.images['Commodity.img']
        im.parse()
        if im.truncated or im.parse_warnings:
            raise ValueError('incomplete Commodity parse')
        original = {n.name: node_to_dict(n) for n in im.children()}
        server_root = ET.parse(server_target).getroot()
        if {n.name: fields(n) for n in im.children()} != {
                n.attrib['name']: xml_fields(n) for n in server_root}:
            raise ValueError('client/server Commodity differ before edit')

        cape_images = {int(n[:8]): n for n in character.root.subdirs['Cape'].images
                       if n[:8].isdigit() and FIRST <= int(n[:8]) <= LAST}
        cape_strings = strings.root.images['Eqp.img'].get('Eqp/Cape')
        server_strings = ET.parse(args.server_wz / 'String.wz/Eqp.img.xml').getroot().find(
            "./imgdir[@name='Eqp']/imgdir[@name='Cape']")
        eligible = set()
        for item_id in sorted(cape_images):
            name = cape_strings.get(str(item_id) + '/name')
            server_name = server_strings.find(f"./imgdir[@name='{item_id}']/string[@name='name']")
            if name is None or not name.value or server_name is None or not server_name.attrib.get('value'):
                report['missing_name_ids'].append(item_id)
                continue
            if name.value != server_name.attrib['value']:
                raise ValueError('client/server name differs: ' + str(item_id))
            if not (args.server_wz / 'Character.wz/Cape' / (cape_images[item_id] + '.xml')).exists():
                raise ValueError('server cape XML missing: ' + str(item_id))
            eligible.add(item_id)
        report['missing_equipment_ids'] = sorted(set(range(FIRST, LAST + 1)) - set(cape_images))
        report['eligible_count'] = len(eligible)
        by_item = defaultdict(list)
        all_sn = set()
        for n in im.children():
            row = fields(n)
            sn = row['SN']
            if sn in all_sn:
                raise ValueError('existing duplicate SN: ' + str(sn))
            all_sn.add(sn)
            if SN_FIRST <= sn < SN_LIMIT:
                by_item[row['ItemId']].append(n)
        sn = max((s for s in all_sn if SN_FIRST <= s < SN_LIMIT), default=SN_FIRST - 1) + 1
        index = max(int(n.name) for n in im.children()) + 1
        allowed_changed = set()
        for item_id in sorted(eligible):
            rows = by_item.get(item_id, [])
            active = [n for n in rows if fields(n).get('OnSale') == 1]
            if active:
                report['existing_kept'].append(item_id)
                continue
            if rows:
                # Keep the existing price/term and offer identity. If there
                # are historical variants, reactivate only one original SN.
                chosen = min(rows, key=lambda n: (-fields(n).get('Priority', 0), fields(n)['SN']))
                before = fields(chosen)
                chosen.add(WzIntProperty('OnSale', 1))
                allowed_changed.add(chosen.name)
                report['reactivated'].append({'node': chosen.name, 'item_id': item_id,
                                               'before': before, 'after': fields(chosen)})
                continue
            while sn in all_sn:
                sn += 1
            if sn >= SN_LIMIT:
                raise ValueError('Cape category SN space exhausted')
            new = WzSubProperty(str(index))
            values = {**NEW_TERMS, 'ItemId': item_id, 'SN': sn}
            for key in ['Count', 'Gender', 'ItemId', 'OnSale', 'Period', 'Price', 'Priority', 'SN']:
                new.add(WzIntProperty(key, values[key]))
            im.root.add(new)
            all_sn.add(sn)
            report['new'].append({'node': str(index), **values})
            sn += 1
            index += 1

        # All preexisting offers are immutable except the selected OnSale bit.
        after = {n.name: node_to_dict(n) for n in im.children()}
        for key, value in original.items():
            if key not in allowed_changed and after[key] != value:
                raise ValueError('unrelated commodity changed: ' + key)
            if key in allowed_changed:
                expected = copy.deepcopy(value)
                for child in expected['children']:
                    if child['name'] == 'OnSale':
                        child['value'] = 1
                if after[key] != expected:
                    raise ValueError('existing offer changed beyond OnSale: ' + key)
        for n in im.children():
            row = fields(n)
            if n.name not in original or n.name in allowed_changed:
                if not FIRST <= row['ItemId'] <= LAST or not SN_FIRST <= row['SN'] < SN_LIMIT:
                    raise ValueError('changed item outside authorized range/category')
        expected_image = node_to_dict(im)
        etc.save_as(str(staged_wz), dirty_paths={'Commodity.img'})

    # Re-read actual output; export the XML from this re-opened WZ.
    with WzFile.open(str(staged_wz), region='GMS', version=83) as check:
        img = check.root.images['Commodity.img']
        img.parse()
        if img.truncated or img.parse_warnings or node_to_dict(img) != expected_image:
            raise ValueError('staged Commodity tree mismatch')
        actual_untouched = {path: image_hash(n) for path, n in check.root.walk_images()
                            if path != 'Commodity.img'}
        if actual_untouched != untouched:
            raise ValueError('unrelated Etc IMG bytes changed')
        rows = [fields(n) for n in img.children()]
        if len({r['SN'] for r in rows}) != len(rows):
            raise ValueError('duplicate output SN')
        on_sale = {r['ItemId'] for r in rows if SN_FIRST <= r['SN'] < SN_LIMIT and r.get('OnSale') == 1}
        if not eligible <= on_sale:
            raise ValueError('eligible capes missing from on-sale category')
        root = ET.Element('imgdir', {'name': 'Commodity.img'})
        for node in img.children():
            element = ET.SubElement(root, 'imgdir', {'name': node.name})
            for child in node.children():
                tags = {'Int': 'int', 'String': 'string'}
                if child.type_name not in tags:
                    raise ValueError('unsupported Commodity XML type: ' + child.type_name)
                ET.SubElement(element, tags[child.type_name],
                              {'name': child.name, 'value': str(child.value)})
        ET.indent(root, space='  ')
        staged_xml.write_bytes(b'<?xml version="1.0" encoding="UTF-8" standalone="yes"?>\n' +
                               ET.tostring(root, encoding='utf-8') + b'\n')
        if {n.name: fields(n) for n in img.children()} != {
                n.attrib['name']: xml_fields(n) for n in ET.parse(staged_xml).getroot()}:
            raise ValueError('exported XML differs from WZ')
        # Retain the original bytes of every untouched XML offer. Export new
        # records from the reopened WZ and patch only the five/selected sale
        # flags, avoiding a full-file whitespace/line-ending diff.
        formatted = original_xml
        newline = b'\r\n' if b'\r\n' in original_xml else b'\n'
        for change in report['reactivated']:
            pattern = (rb'(?m)^  <imgdir name="' + change['node'].encode() +
                       rb'">\r?\n.*?^  </imgdir>\r?\n')
            match = re.search(pattern, formatted, re.S)
            if match is None:
                raise ValueError('original XML offer not found')
            block, count = re.subn(rb'(<int name="OnSale" value=")0("\s*/>)',
                                   rb'\g<1>1\2', match.group())
            if count != 1:
                raise ValueError('original XML sale flag not found')
            formatted = formatted[:match.start()] + block + formatted[match.end():]
        additions = []
        for change in report['new']:
            node = img.get(change['node'])
            lines = [f'  <imgdir name="{node.name}">']
            for child in node.children():
                if child.type_name != 'Int':
                    raise ValueError('unexpected new commodity scalar type')
                lines.append(f'    <int name="{child.name}" value="{child.value}"/>')
            lines.append('  </imgdir>')
            additions.append(newline.join(line.encode() for line in lines) + newline)
        closing = formatted.rfind(b'</imgdir>')
        if closing < 0:
            raise ValueError('original XML root closing tag not found')
        formatted = formatted[:closing] + b''.join(additions) + formatted[closing:]
        if {n.name: fields(n) for n in img.children()} != {
                n.attrib['name']: xml_fields(n) for n in ET.fromstring(formatted)}:
            raise ValueError('formatted XML differs from WZ')
        staged_xml.write_bytes(formatted)
        report['xml_format_preserved'] = True
        report['commodity_count_after'] = len(rows)
        report['unchanged_other_images'] = len(untouched)

    # Backups and current-file checks precede either actual target replacement.
    targets = [(staged_wz, target, run / 'Etc.wz.before.bak'),
               (staged_xml, server_target, run / 'Commodity.img.xml.before.bak')]
    for staged, dest, saved in targets:
        if file_hash(dest) != original_hashes[str(dest)]:
            raise ValueError('target changed while staging: ' + str(dest))
        shutil.copy2(dest, saved)
        if file_hash(saved) != original_hashes[str(dest)]:
            raise ValueError('backup checksum mismatch')
    installed = []
    try:
        for staged, dest, saved in targets:
            os.replace(staged, dest)
            installed.append((dest, saved))
    except BaseException:
        for dest, saved in reversed(installed):
            shutil.copy2(saved, dest)
        raise
    report['installed'] = True
    report['original_hashes'] = original_hashes
    report['installed_hashes'] = {str(p): file_hash(p) for p in (target, server_target)}
    report['backup_dir'] = str(run)
    report['new_count'] = len(report['new'])
    report['reactivated_count'] = len(report['reactivated'])
    report['existing_kept_count'] = len(report['existing_kept'])
    (run / 'report.json').write_text(json.dumps(report, ensure_ascii=False, indent=2) + '\n')
    summary = {k: report[k] for k in ['installed', 'eligible_count', 'new_count',
               'reactivated_count', 'existing_kept_count', 'commodity_count_after',
               'missing_name_ids', 'backup_dir']}
    print(json.dumps(summary, ensure_ascii=False, indent=2))


if __name__ == '__main__':
    main()
