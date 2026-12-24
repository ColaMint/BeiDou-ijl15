"""Migrate supplied Cape / ItemEff / String data and synchronize server XML.

No client compilation or execution. All outputs are staged and verified before
installation. Requires the user's wz-python and its virtualenv. The report
folder contains CMS metadata snapshots and verified reference small frames.
"""
import argparse
import copy
import hashlib
import io
import json
import os
from pathlib import Path
import shutil
import struct
import sys
import time
import xml.etree.ElementTree as ET
import zlib
from contextlib import ExitStack

FIRST, LAST = 1102097, 1103241


def sha(data):
    return hashlib.sha256(data).hexdigest()


def file_sha(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for chunk in iter(lambda: f.read(1024 * 1024), b''):
            h.update(chunk)
    return h.hexdigest()


def save_json(path, data):
    path.write_text(json.dumps(data, ensure_ascii=False, indent=2) + '\n')


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--cape-dir', type=Path, required=True)
    p.add_argument('--client-dir', type=Path, required=True)
    p.add_argument('--server-wz', type=Path, required=True)
    p.add_argument('--report-dir', type=Path, required=True)
    args = p.parse_args()
    sys.path.insert(0, str(args.cape_dir / 'wz-python'))
    from PIL import Image
    from wzpy import WzFile, WzImage
    from wzpy.properties import (WzProperty, WzSubProperty, WzCanvasProperty,
                                WzUolProperty, WzVectorProperty, WzLongProperty,
                                WzIntProperty, WzSoundProperty)
    from wzpy.wz_file import WzDirectory
    from wzpy.wz_package import WzPackage, resolve_canvas_link
    from wzpy.canvas import _decompress, decode_canvas
    from wzpy.json_export import node_to_dict
    from wzpy import writer

    # This wz-python build's writer emits the obsolete -127 long-ASCII
    # sentinel, while its reader (and v83) expect -128. Use the library's
    # existing Unicode serialization for long strings so unrelated English
    # equipment descriptions also round-trip correctly. Do not modify the
    # shared external library installation.
    original_encode_string = writer.encode_string
    def compatible_string(reader, text, prefer_ascii=True):
        return original_encode_string(reader, text,
                                      prefer_ascii=prefer_ascii and len(text) < 127)
    writer.encode_string = compatible_string

    report_dir = args.report_dir.resolve()
    inventory = json.loads((report_dir / 'inventory.json').read_text())
    metadata = {str(i): json.loads((report_dir / 'effect_metadata' / f'{i}.json').read_text())
                for i in inventory['effect_ids']}
    small_frames = json.loads((report_dir / 'reference_small_frames.json').read_text())
    run = report_dir / time.strftime('run-%Y%m%d-%H%M%S')
    run.mkdir(parents=True, exist_ok=False)
    stage = run / 'staged'
    spool = run / 'img-spool'
    backup = run / 'backups'
    for d in (stage, spool, backup):
        d.mkdir()
    report = {'range': [FIRST, LAST], 'run': str(run), 'inventory': inventory,
              'missing_string_policy': 'keep old entries; do not invent names',
              'changed_client_files': {}, 'server_xml': [], 'installed': False,
              'reference_small_frame_uses': [], 'implicit_empty_frames': [],
              'extra_local_effect_frames': [], 'format_conversions': {},
              'longs_normalized': [], 'metadata_reference': 'CMS 230 preview API'}
    save_json(run / 'report.json', report)
    outputs = []
    pixel_cache = {}
    expected_pixels = {}
    original_sources = {}
    dirty_images = {}
    expected_trees = {}
    pixel_count = 0

    def source_key(node):
        im = node._wz_image
        return im.wz_file.reader.key

    def normalized_pixels(canvas):
        key = id(canvas)
        if key not in pixel_cache:
            fmt = canvas.format + canvas.format2
            if fmt in (1, 2, 513, 1026):
                raw = _decompress(canvas, source_key(canvas))
                native = fmt
            else:
                native = 2
                raw = decode_canvas(canvas, region=canvas._wz_image.wz_file.region).convert('RGBA').tobytes('raw', 'BGRA')
                report['format_conversions'][str(fmt)] = report['format_conversions'].get(str(fmt), 0) + 1
            pixel_cache[key] = (canvas.width, canvas.height, native, zlib.compress(raw), sha(raw))
        return pixel_cache[key]

    def canvas_from_pixels(name, pixel_record, parent=None):
        c = WzCanvasProperty(name, parent)
        c.width, c.height, c.format, c._png_data, _ = pixel_record
        c.format2 = 0
        c._png_length = len(c._png_data)
        return c

    def clone(node, canvas_root=None):
        if isinstance(node, WzCanvasProperty):
            target = resolve_canvas_link(node, canvas_root, max_depth=64) if canvas_root else node
            if target is None:
                raise ValueError(f'canvas link not found: {node.name}')
            new = canvas_from_pixels(node.name, normalized_pixels(target))
            for child in node.children():
                if child.name not in ('_inlink', '_outlink'):
                    new.add(clone(child, canvas_root))
            return new
        if isinstance(node, WzLongProperty):
            if not -(1 << 31) <= node.value < (1 << 31):
                raise ValueError(f'v83 cannot represent long {node.name}={node.value}')
            report['longs_normalized'].append({'name': node.name, 'value': node.value})
            return WzIntProperty(node.name, node.value)
        if isinstance(node, WzSoundProperty):
            raise ValueError('unexpected sound in cape migration')
        new = copy.copy(node)
        new.parent = None
        if isinstance(node, WzSubProperty):
            new._children = {}
            for child in node.children():
                new.add(clone(child, canvas_root))
        return new

    def property_signature(node):
        return sha(json.dumps(node_to_dict(node), ensure_ascii=False, sort_keys=True).encode())

    def walk(node, path=''):
        yield path, node
        for child in node.children():
            yield from walk(child, path + '/' + child.name)

    def image_hash(image):
        r = image.wz_file.reader
        keep = r.position
        r.seek(image.offset)
        left, h = image.size, hashlib.sha256()
        while left:
            count = min(left, 1024 * 1024)
            h.update(r.read(count))
            left -= count
        r.seek(keep)
        return h.hexdigest()

    def xml_node(node):
        name = {'name': node.name}
        if isinstance(node, WzCanvasProperty):
            element = ET.Element('canvas', {**name, 'width': str(node.width), 'height': str(node.height)})
        elif isinstance(node, WzVectorProperty):
            return ET.Element('vector', {**name, 'x': str(node.x), 'y': str(node.y)})
        elif isinstance(node, WzSubProperty):
            element = ET.Element('imgdir', name)
        else:
            tags = {'Int': 'int', 'Short': 'short', 'Float': 'float', 'Double': 'double',
                    'String': 'string', 'UOL': 'uol', 'Null': 'null'}
            if node.type_name not in tags:
                raise ValueError(f'unsupported XML property: {node.type_name}')
            attrs = name if node.value is None else {**name, 'value': str(node.value)}
            return ET.Element(tags[node.type_name], attrs)
        for child in node.children():
            element.append(xml_node(child))
        return element

    def write_xml(root, path):
        path.parent.mkdir(parents=True, exist_ok=True)
        ET.indent(root, space='  ')
        data = b'<?xml version="1.0" encoding="UTF-8" standalone="yes"?>\n' + ET.tostring(root, encoding='utf-8') + b'\n'
        path.write_bytes(data)
        ET.parse(path)

    def register_xml(root, relative):
        dest = args.server_wz / relative
        prepared = stage / 'server' / relative
        write_xml(root, prepared)
        outputs.append((prepared, dest, backup / 'server' / relative))
        report['server_xml'].append(str(relative))

    def new_image(root, name, parent, wz):
        root.name = name
        img = WzImage(name, parent, 0, 0, wz)
        img._root = root
        img._parsed = True
        parent.images[name] = img
        return img

    def register_dirty(wz, image_path, image):
        nonlocal pixel_count
        if image.truncated or image.parse_warnings:
            raise ValueError(f'incomplete IMG parse: {image_path}')
        expected_trees[(wz.path, image_path)] = property_signature(image)
        for path, node in walk(image):
            if isinstance(node, WzCanvasProperty):
                raw = zlib.decompress(node._png_data)
                expected_pixels[(wz.path, image_path + path)] = sha(raw)
                pixel_count += 1
                if node.child('_outlink') or node.child('_inlink'):
                    raise ValueError('unresolved link in migrated canvas')
        encoded = writer.encode_image_body(image, wz.reader)
        filename = spool / (sha((wz.path + '/' + image_path).encode()) + '.img')
        filename.write_bytes(encoded)
        dirty_images[(wz.path, image_path)] = filename

    class Sized:
        def __init__(self, size):
            self.size = size
        def __len__(self):
            return self.size

    def stream_wz(wz):
        print('Staging', Path(wz.path).name, flush=True)
        plan = writer._Plan()
        sources = {}
        directories = []
        images = list(wz.root.walk_images())
        for path, img in images:
            dirty = dirty_images.get((wz.path, path))
            sources[id(img)] = dirty
            plan.image_body[id(img)] = Sized(dirty.stat().st_size if dirty else img.size)

        def build_dir(d):
            for sub in d.subdirs.values():
                build_dir(sub)
            plan.subdir_body[id(d)] = writer._serialize_directory_body_skeleton(d, wz.reader, plan)
        build_dir(wz.root)
        cursor = wz.header.fstart + 2
        plan.subdir_position[id(wz.root)] = cursor
        cursor += len(plan.subdir_body[id(wz.root)])

        def assign_dirs(d):
            nonlocal cursor
            for sub in d.subdirs.values():
                directories.append(sub)
                plan.subdir_position[id(sub)] = cursor
                cursor += len(plan.subdir_body[id(sub)])
                assign_dirs(sub)
        assign_dirs(wz.root)
        for _, img in images:
            plan.img_position[id(img)] = cursor
            cursor += len(plan.image_body[id(img)])
        dest = stage / 'client' / Path(wz.path).name
        dest.parent.mkdir(exist_ok=True)
        header = b'PKG1' + struct.pack('<Q', cursor) + struct.pack('<I', wz.header.fstart)
        header += wz.header.copyright.encode('latin-1') + b'\0'
        if len(header) > wz.header.fstart:
            raise ValueError('WZ header overflow')
        header = header.ljust(wz.header.fstart, b'\0')
        with open(dest, 'wb') as out:
            out.write(header)
            out.write(struct.pack('<H', writer.derive_version_check(wz.reader.version_hash)))
            for d in [wz.root] + directories:
                out.write(writer._patch_directory_offsets(plan.subdir_body[id(d)], d,
                    plan.subdir_position[id(d)], wz.reader, plan, wz.header.fstart, wz.reader.version_hash))
            for _, img in images:
                if out.tell() != plan.img_position[id(img)]:
                    raise ValueError('WZ output position mismatch')
                if sources[id(img)]:
                    with open(sources[id(img)], 'rb') as inp:
                        shutil.copyfileobj(inp, out, 1024 * 1024)
                else:
                    r = img.wz_file.reader
                    r.seek(img.offset)
                    left = img.size
                    while left:
                        count = min(left, 1024 * 1024)
                        out.write(r.read(count))
                        left -= count
            if out.tell() != cursor:
                raise ValueError('WZ output size mismatch')
        outputs.append((dest, Path(wz.path), backup / 'client' / Path(wz.path).name))
        return dest

    def validate_wz(source, prepared):
        print('Verifying', prepared.name, flush=True)
        with WzFile.open(str(prepared), region='GMS', version=83) as actual:
            actual_images = dict(actual.root.walk_images())
            if set(actual_images) != set(dict(source.root.walk_images())):
                raise ValueError('IMG path set differs')
            for path, img in actual_images.items():
                key = (source.path, path)
                if key not in expected_trees:
                    if image_hash(img) != original_sources[source.path][path]:
                        raise ValueError('unmodified IMG changed: ' + path)
                    continue
                img.parse()
                if img.truncated or img.parse_warnings or property_signature(img) != expected_trees[key]:
                    raise ValueError('IMG property tree differs: ' + path)
                for subpath, node in walk(img):
                    if isinstance(node, WzCanvasProperty):
                        expected = expected_pixels[(source.path, path + subpath)]
                        if sha(_decompress(node, actual.reader.key)) != expected:
                            raise ValueError('pixel payload differs: ' + path + subpath)
        report['changed_client_files'][prepared.name]['verified'] = True

    def scalars(node, data):
        from wzpy.properties import WzStringProperty
        for name, value in data.items():
            if name.isdigit() or isinstance(value, (dict, list)):
                continue
            if name in ('_outlink', '_inlink', 'path', 'width', 'height'):
                continue
            if isinstance(value, (int, bool)):
                node.add(WzIntProperty(name, int(value)))
            elif isinstance(value, str):
                node.add(WzStringProperty(name, value))

    with ExitStack() as stack:
        package = stack.enter_context(WzPackage.open(str(args.cape_dir / 'Cape.wz'), region='BMS'))
        # The requested Cape_000 file supplies the IMG tree. The package is
        # used only to resolve its _Canvas links to the existing local shards.
        cape_source = stack.enter_context(WzFile.open(str(args.cape_dir / 'Cape_000.wz'), region='BMS'))
        modern_effect = stack.enter_context(WzFile.open(str(args.cape_dir / 'Effect.wz'), region='GMS', version=83))
        modern_string = stack.enter_context(WzFile.open(str(args.cape_dir / 'String.wz'), region='BMS'))
        clients = {name: stack.enter_context(WzFile.open(str(args.client_dir / name), region='GMS', version=83))
                   for name in ['Character.wz', 'Effect.wz', 'String.wz']}
        for name, wz in clients.items():
            print('Snapshot', name, flush=True)
            report['changed_client_files'][name] = {'before_sha256': file_sha(wz.path), 'verified': False}
            original_sources[wz.path] = {path: image_hash(img) for path, img in wz.root.walk_images()}

        virtual = WzDirectory('')
        char_dir = WzDirectory('Character')
        virtual.subdirs['Character'] = char_dir
        char_dir.subdirs['Cape'] = package.root
        character = clients['Character.wz']
        cape_target = character.root.subdirs['Cape']
        for index, item_id in enumerate(inventory['cape_ids'], 1):
            name = f'{item_id:08d}.img'
            src = cape_source.root.images[name]
            src.parse()
            if src.truncated or src.parse_warnings:
                raise ValueError('source cape parse error: ' + name)
            root = clone(src.root, virtual)
            img = new_image(root, name, cape_target, character)
            register_dirty(character, 'Cape/' + name, img)
            register_xml(xml_node(img.root), Path('Character.wz/Cape') / (name + '.xml'))
            if index % 100 == 0:
                print('Cape', index, '/', len(inventory['cape_ids']), flush=True)

        print('Preparing all equipment effects', flush=True)
        effect_source = modern_effect.root.images['ItemEff.img']
        effect_source.parse()
        effect_root = WzSubProperty('EquipEff')
        for number, item_id in enumerate(inventory['effect_ids'], 1):
            item = WzSubProperty(str(item_id))
            effect = WzSubProperty('effect')
            item.add(effect)
            effect_root.add(item)
            meta = metadata[str(item_id)]
            scalars(effect, meta)
            canonical_paths = set()
            for action, values in meta.items():
                if not isinstance(values, dict):
                    continue
                frames = sorted((int(n), v) for n, v in values.items() if n.isdigit())
                if not frames:
                    continue
                seq = WzSubProperty(action)
                scalars(seq, values)
                effect.add(seq)
                for index, (_, frame_meta) in enumerate(frames):
                    link = frame_meta.get('_outlink', frame_meta.get('path', ''))
                    local = link.split('ItemEff.img/', 1)[1] if 'ItemEff.img/' in link else ''
                    src = effect_source.get(local) if local else None
                    if isinstance(src, WzCanvasProperty):
                        c = canvas_from_pixels(str(index), normalized_pixels(src))
                        canonical_paths.add(local)
                    elif link in small_frames:
                        small = small_frames[link]
                        rgba = Image.open(report_dir / 'reference_small_frames' / small['file']).convert('RGBA')
                        raw = rgba.tobytes('raw', 'BGRA')
                        c = canvas_from_pixels(str(index), (rgba.width, rgba.height, 2, zlib.compress(raw), sha(raw)))
                        report['reference_small_frame_uses'].append({'id': item_id, 'action': action, 'index': index, 'path': link})
                    elif not link and frame_meta.get('width') == frame_meta.get('height') == 1:
                        raw = bytes(4)
                        c = canvas_from_pixels(str(index), (1, 1, 2, zlib.compress(raw), sha(raw)))
                        report['implicit_empty_frames'].append({'id': item_id, 'action': action, 'index': index})
                    else:
                        raise ValueError(f'missing effect pixels {item_id}/{action}/{index}: {link}')
                    scalars(c, frame_meta)
                    origin = frame_meta.get('origin', {'x': 0, 'y': 0})
                    c.add(WzVectorProperty('origin', origin['x'], origin['y']))
                    if c.child('delay') is None:
                        c.add(WzIntProperty('delay', int(values.get('delay', 120))))
                    seq.add(c)
            # Preserve every provided canonical action, even if CMS metadata
            # only referenced it via a different name. Refuse to guess missing
            # origins for an unreferenced nonempty source frame.
            for action in effect_source.get(str(item_id) + '/effect').children():
                if not action.children():
                    continue
                local_frames = [n for n in action.children() if isinstance(n, WzCanvasProperty)]
                for frame in local_frames:
                    path = f'{item_id}/effect/{action.name}/{frame.name}'
                    if path not in canonical_paths:
                        report['extra_local_effect_frames'].append(path)
            if number % 50 == 0:
                print('Effect', number, '/', len(inventory['effect_ids']), flush=True)
        fx = clients['Effect.wz']
        directory = fx.root.subdirs.setdefault('EquipEff', WzDirectory('EquipEff', fx.root))
        for item in effect_root.children():
            name = item.name + '.img'
            bank = new_image(item.child('effect'), name, directory, fx)
            register_dirty(fx, 'EquipEff/' + name, bank)
            register_xml(xml_node(bank.root), Path('Effect.wz/EquipEff') / (name + '.xml'))

        old_strings = clients['String.wz']
        eqp = old_strings.root.images['Eqp.img']
        eqp.parse()
        source_eqp = modern_string.root.images['Eqp.img']
        source_eqp.parse()
        cape_strings = eqp.get('Eqp/Cape')
        new_strings = source_eqp.get('Eqp/Cape')
        empty_string_ids = [i for i in inventory['string_ids']
                            if new_strings.get(str(i) + '/name') is None or
                            not new_strings.get(str(i) + '/name').value]
        usable_string_ids = [i for i in inventory['string_ids'] if i not in empty_string_ids]
        report['source_empty_string_ids'] = empty_string_ids
        report['source_string_entries'] = len(inventory['string_ids'])
        for item_id in usable_string_ids:
            cape_strings.add(clone(new_strings.get(str(item_id))))
        # String has no canvases, so its unchanged other categories retain all
        # client-side values. Server XML is patched independently below.
        register_dirty(old_strings, 'Eqp.img', eqp)
        server_string = args.server_wz / 'String.wz/Eqp.img.xml'
        server_root = ET.parse(server_string).getroot()
        server_cape = server_root.find("./imgdir[@name='Eqp']/imgdir[@name='Cape']")
        if server_cape is None:
            raise ValueError('server String/Cape node missing')
        before_other = {n.attrib['name']: ET.tostring(n) for n in server_cape
                        if not (n.attrib['name'].isdigit() and FIRST <= int(n.attrib['name']) <= LAST)}
        for item_id in usable_string_ids:
            previous = server_cape.find(f"./imgdir[@name='{item_id}']")
            if previous is not None:
                server_cape.remove(previous)
            server_cape.append(xml_node(new_strings.get(str(item_id))))
        if before_other != {n.attrib['name']: ET.tostring(n) for n in server_cape
                            if not (n.attrib['name'].isdigit() and FIRST <= int(n.attrib['name']) <= LAST)}:
            raise ValueError('server out-of-range String node changed')
        register_xml(server_root, Path('String.wz/Eqp.img.xml'))
        missing_details = []
        missing_strings = sorted(set(inventory['missing_strings_for_source_capes']) |
                                 (set(empty_string_ids) & set(inventory['cape_ids'])))
        for item_id in missing_strings:
            old_node = cape_strings.get(str(item_id))
            missing_details.append({'id': item_id, 'has_old_string': old_node is not None,
                                    'old_name': old_node.child('name').value if old_node and old_node.child('name') else None})
        report['missing_string_details'] = missing_details
        for name, wz in clients.items():
            prepared = stream_wz(wz)
            validate_wz(wz, prepared)
            report['changed_client_files'][name]['after_sha256'] = file_sha(prepared)
            report['changed_client_files'][name]['bytes'] = prepared.stat().st_size
        report['verified_canvas_occurrences'] = pixel_count
        report['cape_images_migrated'] = len(inventory['cape_ids'])
        report['effect_items_migrated'] = len(inventory['effect_ids'])
        report['string_entries_replaced'] = len(usable_string_ids)
        report['staged_outputs'] = len(outputs)
        save_json(run / 'report.json', report)

    # No source WZ is held open when target files are atomically replaced.
    # Prepare ALL backups before installing even the first output.
    print('Backing up', len(outputs), 'outputs', flush=True)
    originals = {}
    for prepared, dest, saved in outputs:
        originals[str(dest)] = file_sha(dest) if dest.exists() else None
        if dest.exists():
            saved.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(dest, saved)
            if file_sha(saved) != originals[str(dest)]:
                raise ValueError('backup checksum mismatch: ' + str(dest))
    save_json(run / 'original_file_hashes.json', originals)
    for name, change in report['changed_client_files'].items():
        if originals[str(args.client_dir / name)] != change['before_sha256']:
            raise ValueError('client target changed while preparing: ' + name)
    installed = []
    try:
        for prepared, dest, saved in outputs:
            if (file_sha(dest) if dest.exists() else None) != originals[str(dest)]:
                raise ValueError('target changed while preparing: ' + str(dest))
            dest.parent.mkdir(parents=True, exist_ok=True)
            os.replace(prepared, dest)
            installed.append((dest, saved))
    except BaseException:
        for dest, saved in reversed(installed):
            if saved.exists():
                shutil.copy2(saved, dest)
            else:
                dest.unlink(missing_ok=True)
        raise
    report['installed'] = True
    report['backup_dir'] = str(backup)
    save_json(run / 'report.json', report)
    save_json(report_dir / 'latest.json', {'run': str(run), 'report': str(run / 'report.json')})
    shutil.rmtree(spool)
    print(json.dumps({k:report[k] for k in ['installed', 'cape_images_migrated', 'effect_items_migrated',
         'string_entries_replaced', 'verified_canvas_occurrences', 'missing_string_details', 'backup_dir']},
         ensure_ascii=False, indent=2), flush=True)


if __name__ == '__main__':
    main()
