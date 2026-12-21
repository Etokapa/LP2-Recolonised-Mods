"""Build and validate the PC uAkC4 archive override."""
import json
import math
import struct
import sys
import os
import zlib
from pathlib import Path

from PIL import Image

root = Path(__file__).resolve().parent
build = root / "build"
sys.path.insert(0, str(Path(os.environ["PROJECT_LP_BACKEND"])))
from lp_native.mod import _parse_mod_c5_le
from lp_native.tex import _parse_tex, encode_pc_lp2_tex_from_png

ARC_ROW = struct.Struct("<64s4I")
MESH = struct.Struct("<hH8I4HI")
BODY_GROUPS = {0, 1, 10, 11, 12, 16, 100}
BODY_BONE = 1


def arc_members(arc):
    assert arc[:6] == b"ARC\0\x08\0"
    for index in range(struct.unpack_from("<H", arc, 6)[0]):
        at = 8 + index * ARC_ROW.size
        name, kind, size, flags, offset = ARC_ROW.unpack_from(arc, at)
        yield at, name, kind, size, flags, offset


def unorm(value):
    return min(255, max(0, round((value + 1) * 127.5)))


def replace_body(original, cutscene):
    assert original[:6] == b"MOD\0\xc5\0"
    bones, mesh_count, material_count = struct.unpack_from("<3H", original, 6)
    verts_count, index_count, num_faces, stream_size, textures, groups, bone_at, group_at, tex_at, mesh_at, stream_at, index_at = (
        struct.unpack_from("<12I", original, 12)
    )
    expected = (93, 47, 11, 19, 19) if cutscene else (93, 57, 14, 24, 21)
    assert (bones, mesh_count, material_count, textures, groups) == expected
    assert stream_at + stream_size == index_at and index_at + index_count * 2 == len(original)
    vertices, triangles = json.loads((build / "geometry.json").read_text())
    assert 0 < len(vertices) < 65535 and max(triangles) < len(vertices) and len(triangles) % 3 == 0

    inverse = struct.unpack_from("<16f", original, bone_at + bones * 88 + BODY_BONE * 64)
    scale, origin = inverse[0], inverse[12:15]
    assert scale > 0 and inverse[5] == inverse[10] == scale
    assert struct.unpack_from("<3f", original, bone_at + bones * 24 + BODY_BONE * 64 + 48) == (0, 0, 0)
    added = bytearray()
    for pos, normal, tangent, sign, uv in vertices:
        placement = [round((p - base) * 32767 / scale) for p, base in zip(pos, origin)]
        assert all(0 <= v <= 32767 for v in placement)
        added += struct.pack("<4h12B4e", *placement, 32767,
                             *(unorm(v) for v in normal), 255,
                             *(unorm(v) for v in tangent), unorm(sign),
                             BODY_BONE, BODY_BONE, BODY_BONE, BODY_BONE, *uv, 0, 0)

    prefix = bytearray(original[:stream_at])
    indices = bytearray(original[index_at:])
    replaced = 0
    for number in range(mesh_count):
        at = mesh_at + number * MESH.size
        row = list(MESH.unpack_from(original, at))
        if row[2] & 0xFFF not in BODY_GROUPS:
            hidden_materials = (0, 1) if cutscene else (0, 11, 13)
            assert (row[2] >> 12) & 0xFFF not in hidden_materials
            continue
        if number == (2 if cutscene else 1):
            assert row[2] & 0xFFFFFF == 0 and row[3] == 0x031C0021 and row[6] == 0x14D40019
            replaced = row[1]
            row[1] = len(vertices)
            row[4:6] = [0, stream_size]
            row[7:10] = [index_count, len(triangles), 0]
            row[12:14] = [0, len(vertices) - 1]
        else:
            # Keep group and mesh IDs and their envelope slots. Submit one
            # degenerate triangle in place of each hidden body submesh.
            struct.pack_into("<3H", indices, row[7] * 2, *([row[4]] * 3))
            row[8] = 3
        MESH.pack_into(prefix, at, *row)
    assert replaced

    # The gameplay model uses BM/NM-04 for body-only materials. The cutscene
    # model already uses its body-only BM/NM-00 with the same skinning layout.
    material_at = tex_at + textures * 64
    if not cutscene:
        struct.pack_into("<3I", prefix, material_at + 12, 20, 21, 22)

    center = [(min(v[0][i] for v in vertices) + max(v[0][i] for v in vertices)) / 2 for i in range(3)]
    radius = max(math.dist(vertex[0], center) for vertex in vertices) + 1
    assert struct.unpack_from("<I", prefix, group_at)[0] == 0
    struct.pack_into("<4f", prefix, group_at + 16, *center, radius)
    struct.pack_into("<4I", prefix, 12, verts_count - replaced + len(vertices),
                     index_count + len(triangles), num_faces + len(triangles) // 3, stream_size + len(added))
    struct.pack_into("<I", prefix, 56, index_at + len(added))
    return prefix + original[stream_at:index_at] + added + indices + struct.pack(f"<{len(triangles)}H", *triangles)


def build_archive(stock, cutscene=False):
    original = stock.read_bytes()
    members = list(arc_members(original))
    first = members[0][-1]
    archive = bytearray(original[:first])
    changed = set()
    base = rb"model\ak\akc5\akc4" if cutscene else rb"model\ak\akc4\akc4"
    suffix = b"00" if cutscene else b"04"
    texture_paths = (base + b"_bm-" + suffix, base + b"_nm-" + suffix)
    for at, name, kind, size, flags, offset in members:
        path = name.split(b"\0", 1)[0].lower()
        payload = original[offset:offset + size]
        updated = None
        if path == base and kind == 0x58A15856:
            updated = replace_body(zlib.decompress(payload), cutscene)
            model = build / f"{stock.stem}.mod"
            model.write_bytes(updated)
            parsed = _parse_mod_c5_le(model)
            body = [p for p in parsed.primitives if p.group_id == 0 and p.material_index == 0]
            assert len(body) == 1 and len(body[0].positions) > 30000 and body[0].joints[0][0] == BODY_BONE
            assert len(parsed.bones) == 93
        elif path in texture_paths and kind == 0x241F5DEB:
            normal = b"_nm-" in path
            template = build / ("base-normal.tex" if normal else "base-albedo.tex")
            template.write_bytes(zlib.decompress(payload))
            tex = _parse_tex(template)
            png = build / ("normal-ag.png" if normal else "albedo-native.png")
            dims = (tex.width, tex.height)
            if normal:
                with Image.open(build / "normal.png") as image:
                    red, green, _ = image.convert("RGB").resize(dims, Image.Resampling.LANCZOS).split()
                    blank = Image.new("L", dims, 0)
                    Image.merge("RGBA", (blank, green.point(lambda x: 255 - x), blank, red)).save(png)
            else:
                with Image.open(build / "albedo.png") as image:
                    image.convert("RGB").resize(dims, Image.Resampling.LANCZOS).save(png)
            updated = encode_pc_lp2_tex_from_png(template, png)
            replacement = build / f"{stock.stem}_{'NM' if normal else 'BM'}.tex"
            replacement.write_bytes(updated)
            info = _parse_tex(replacement)
            print(f"{replacement.name}: {info.width} × {info.height}, {info.num_mips} mips, {info.format_key}")
        if updated is not None:
            changed.add(at)
            flags = (flags & 0xC0000000) | len(updated)
            payload = zlib.compress(updated, 6)
            assert zlib.decompress(payload) == updated
        ARC_ROW.pack_into(archive, at, name, kind, len(payload), flags, len(archive))
        archive.extend(payload)

    assert len(changed) == 3
    for before, after in zip(members, arc_members(archive), strict=True):
        at, _, _, length, _, offset = before
        _, _, _, new_length, new_flags, new_offset = after
        data = archive[new_offset:new_offset + new_length]
        if at not in changed:
            assert before[1:5] == after[1:5] and original[offset:offset + length] == data
        else:
            assert len(zlib.decompress(data)) == new_flags & 0x3FFFFFFF
    out = build / stock.name
    out.write_bytes(archive)
    print(f"Verified {len(members)} ARC members, with {len(changed)} replacements. {out}")


if __name__ == "__main__":
    native = Path(os.environ["LP2_ROOT"]) / "nativePC"
    auto = native / "arcLp2Xml/autoArc"
    stock = auto / "uAkC4.arc"
    for name in ("uAkC4.arc", "uAkC9.arc"):
        build_archive(auto / name)
    build_archive(auto / "uAkC5.arc", cutscene=True)
    build_archive(native / "arcXmlTmpPC/aArea_2_10.arc", cutscene=True)
