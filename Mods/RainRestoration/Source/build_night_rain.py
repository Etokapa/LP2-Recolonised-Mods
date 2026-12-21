"""Build the Rain Restoration PC overlay from the three extracted scheduler sets."""

from copy import deepcopy
from pathlib import Path
import struct
import os
import subprocess
import xml.etree.ElementTree as ET
import zlib


RESEARCH = Path(__file__).resolve().parent
GAME = Path(os.environ["LP2_ROOT"])
AREA = "aArea_1_09"
ARCHIVE = Path("nativePC/arcXmlTmpPC/aArea_1_09.arc")
EPILOGUE = ARCHIVE.with_name("aArea_1_99EPILOGUE.arc")
CAMERA_RAIN = r"effect\efl_DEMO\d110\d110_rain_camera"
SCRIPTS = ("Light_windows", "Filter_windows", "Thunder_windows", "Efc_360")
RECORD = struct.Struct("<64sIIII")
SDL_TRACK = "BBHIIIII"
# Track payloads are arrays of words, except booleans, which are bytes.
WORDS_PER_KEY = {6: 1, 7: 4, 8: 1, 9: 0, 10: 1, 11: 1, 12: 1, 13: 1, 14: 16}


def source(platform, script):
    (path,) = (RESEARCH / platform / AREA / "tmp").rglob(f"{AREA}_{script}.sdl")
    return path


def tracks(tree):
    node = tree.find("./class/array[@name='Track']")
    assert node is not None
    return node


def track_name(node):
    return node.find("./string[@name='mTrackName']").attrib["value"]


def read_xml(path):
    return ET.parse(path.with_suffix(".sdl.xml"))


def property_tracks(node):
    return {prop.get("value"): track for track in node.iter("classref")
            if (prop := track.find("./string[@name='mPropName']")) is not None}


def apply_epilogue_sky(arena, opening):
    target = property_tracks(next(node for node in tracks(arena) if track_name(node) == "SceneBox2"))
    source = property_tracks(opening["LightScatteringFog"])
    for name in ("mRaylieghScattering", "mMeiScattering", "mMeiDirective",
                 "mDensity", "mSunColor", "mSunDir"):
        values = target[name].findall("./array[@name='mpKey']/classref/*[@name='mValue']")
        initial = source[name].find("./array[@name='mpKey']/classref/*[@name='mValue']")
        for value in values:
            assert initial.tag == value.tag
            value.attrib.update(initial.attrib)


def camera_rain_track(opening):
    rain = deepcopy(opening["rain_camera00"])
    children = rain.find("./array[@name='Track']")
    props = property_tracks(rain)
    # Event mode belongs to the cutscene. Keep the effect linked to gameplay's camera.
    children.remove(props["EventMode"])
    children.set("count", str(len(children)))
    keys = props["mpEffectList"].find("./array[@name='mpKey']")
    active, = [key for key in keys if key.find("custom").get("path").lower() == CAMERA_RAIN.lower()]
    active.find("./u32[@name='mFrame']").set("value", "0")
    keys[:] = [active]
    keys.set("count", "1")
    return rain


def console_to_pc(data):
    """Preserve all v0x14 scheduler data while changing its byte order."""
    assert data[:6] == b"\0LDS\0\x14"
    count, crc, last_frame, base, strings = struct.unpack_from(">HIIII", data, 6)
    table_end = 24 + 24 * count
    assert table_end <= strings < len(data)
    out = bytearray(data)
    out[:4] = b"SDL\0"
    pack_frame = lambda frame: (frame >> 8) | ((frame & 255) << 24)
    struct.pack_into("<HHIIII", out, 4, 0x14, count, crc, pack_frame(last_frame), base, strings)
    writes = {}

    def word(offset, value):
        assert table_end <= offset <= len(data) - 4
        assert writes.setdefault(offset, value) == value

    for i in range(count):
        offset = 24 + i * 24
        row = struct.unpack_from(">" + SDL_TRACK, data, offset)
        kind, _, keys, _, name, _, frames, values = row
        assert strings + name < len(data)
        struct.pack_into("<" + SDL_TRACK, out, offset, *row)
        if not keys:
            continue
        width = WORDS_PER_KEY[kind]
        assert table_end <= frames and frames + keys * 4 <= strings
        assert table_end <= values and values + keys * (width * 4 or 1) <= strings
        for j in range(keys):
            address = frames + j * 4
            word(address, pack_frame(struct.unpack_from(">I", data, address)[0]))
        for j in range(keys * width):
            address = values + j * 4
            value, = struct.unpack_from(">I", data, address)
            word(address, value)
            if kind == 11 and value:
                resource = strings + value
                word(resource, struct.unpack_from(">I", data, resource)[0])
    for offset, value in writes.items():
        struct.pack_into("<I", out, offset, value)
    return bytes(out)


def make_scripts():
    output = RESEARCH / "converted"
    output.mkdir(exist_ok=True)
    converter = Path(os.environ["REVIL_TOOLSET"])
    (epilogue,) = (RESEARCH / "pc/aArea_1_99EPILOGUE/tmp").rglob("d110.sdl")
    opening = {track_name(node): node for node in tracks(read_xml(epilogue))}
    changes = {}
    for script in SCRIPTS:
        pc, ps3, xbox = (source(p, script) for p in ("pc", "ps3", "360"))
        binary = ps3.read_bytes()
        assert binary == xbox.read_bytes()
        stock = pc.read_bytes()
        converted = console_to_pc(binary)
        assert converted[:6] == stock[:6] == b"SDL\0\x14\0"
        assert converted[8:20] == stock[8:20]
        if script in ("Efc_360", "Filter_windows"):
            normalized = output / f"console_{script}.sdl"
            normalized.write_bytes(converted)
            subprocess.run([converter, "bin_to_xml", normalized], check=True)
            tree = read_xml(normalized)
            if script == "Efc_360":
                console = {track_name(node): node for node in tracks(tree)}
                tree = read_xml(pc)
                track_array = tracks(tree)
                for name in ("Kabe_E2D", "Jimen_E2D"):
                    node = deepcopy(console[name])
                    for value in node.iter("custom"):
                        assert value.attrib["rtype"] == "rEffect2D"
                    track_array.append(node)
                track_array.append(camera_rain_track(opening))
                track_array.set("count", str(len(track_array)))
            else:
                apply_epilogue_sky(tree, opening)
            # IDs here identify tree nodes. All tracks and keys are inline.
            for index, node in enumerate(n for n in tree.iter() if "id" in n.attrib):
                node.set("id", str(index))
            ET.indent(tree, space="\t")
            xml = output / (pc.name + ".xml")
            tree.write(xml, encoding="utf-8", xml_declaration=True)
            subprocess.run([converter, "xml_to_bin", "--title", "lp2", "--platform", "Win32", xml],
                           check=True)
            compiled = (output / pc.name).read_bytes()
            assert compiled[:6] == stock[:6] and compiled[12:20] == stock[12:20]
            converted = compiled[:8] + stock[8:12] + compiled[12:]
        changes[pc.stem.lower()] = converted
        (output / pc.name).write_bytes(converted)
    return changes


def entries(archive):
    assert archive[:6] == b"ARC\0\x08\0"
    count, = struct.unpack_from("<H", archive, 6)
    return [RECORD.unpack_from(archive, 8 + i * RECORD.size) for i in range(count)]


def replace_archive(stock, changes, epilogue):
    records = entries(stock)
    start = min(record[-1] for record in records)
    out = bytearray(stock[:start])
    assert start >= 8 + (len(records) + 1) * RECORD.size
    found = set()
    for index, (name, kind, packed, unpacked, offset) in enumerate(records):
        path = name.split(b"\0", 1)[0].decode("ascii")
        leaf = path.rsplit("\\", 1)[-1].lower()
        payload = stock[offset:offset + packed]
        if kind == 0x4C0DB839 and leaf in changes:
            assert leaf not in found
            found.add(leaf)
            replacement = changes[leaf]
            payload = zlib.compress(replacement, level=9)
            unpacked = (unpacked & 0xE0000000) | len(replacement)
        RECORD.pack_into(out, 8 + index * RECORD.size, name, kind, len(payload), unpacked, len(out))
        out.extend(payload)
    assert found == changes.keys()
    name, kind, packed, raw, offset = next(row for row in entries(epilogue)
                                           if row[0].split(b"\0", 1)[0].decode().lower() == CAMERA_RAIN.lower())
    assert kind == 0x6D5AE854 and all(row[0] != name for row in records)
    struct.pack_into("<H", out, 6, len(records) + 1)
    RECORD.pack_into(out, 8 + len(records) * RECORD.size, name, kind, packed, raw, len(out))
    payload = epilogue[offset:offset + packed]
    assert zlib.decompress(payload).startswith(b"EFL\0")
    out.extend(payload)
    for original, modified in zip(records, entries(out)[:-1], strict=True):
        name, kind, packed, unpacked, offset = original
        assert modified[:2] == original[:2]
        _, _, new_size, new_raw, new_offset = modified
        leaf = name.split(b"\0", 1)[0].decode("ascii").rsplit("\\", 1)[-1].lower()
        payload = out[new_offset:new_offset + new_size]
        if kind == 0x4C0DB839 and leaf in changes:
            assert zlib.decompress(payload) == changes[leaf]
            assert new_raw & 0x1FFFFFFF == len(changes[leaf])
        else:
            assert (new_size, new_raw) == (packed, unpacked)
            assert payload == stock[offset:offset + packed]
    return out


if __name__ == "__main__":
    archive = replace_archive((GAME / ARCHIVE).read_bytes(), make_scripts(),
                              (GAME / EPILOGUE).read_bytes())
    destination = RESEARCH / "output" / ARCHIVE
    destination.parent.mkdir(parents=True, exist_ok=True)
    temporary = destination.with_suffix(".tmp")
    temporary.write_bytes(archive)
    temporary.replace(destination)
    print(f"Verified four replacements, one added effect and {len(entries(archive)) - 5} unchanged resources.")
    print(destination)
