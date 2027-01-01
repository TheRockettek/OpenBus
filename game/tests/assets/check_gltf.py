"""Read the fixed calibration GLB independently, using the Python standard library."""

import json
import math
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import zlib


def sub(a, b):
    return tuple(x-y for x, y in zip(a, b, strict=True))


def cross(a, b):
    return (a[1]*b[2]-a[2]*b[1], a[2]*b[0]-a[0]*b[2], a[0]*b[1]-a[1]*b[0])


def dot(a, b):
    return sum(x*y for x, y in zip(a, b, strict=True))


def near(a, b):
    return all(abs(x-y) < 1e-5 for x, y in zip(a, b, strict=True))


def checker(data):
    assert data[:8] == b"\x89PNG\r\n\x1a\n"
    position, encoded = 8, bytearray()
    while position < len(data):
        count, tag = struct.unpack_from(">I4s", data, position)
        chunk = data[position+8:position+8+count]
        assert zlib.crc32(tag+chunk) == struct.unpack_from(">I", data, position+8+count)[0]
        if tag == b"IHDR":
            assert struct.unpack(">IIBBBBB", chunk) == (64, 64, 8, 6, 0, 0, 0)
        if tag == b"IDAT":
            encoded.extend(chunk)
        position += 12+count
    assert position == len(data) and tag == b"IEND"
    raw = zlib.decompress(encoded)
    assert len(raw) == 64*257
    rows = [bytearray(256)]
    for i in range(0, len(raw), 257):
        row, prior = bytearray(raw[i+1:i+257]), rows[-1]
        for j in range(256):
            a, b, c = row[j-4] if j >= 4 else 0, prior[j], prior[j-4] if j >= 4 else 0
            paeth = min((a, b, c), key=lambda v: abs(a+b-c-v))
            row[j] = (row[j]+(0, a, b, (a+b)//2, paeth)[raw[i]]) % 256
        rows.append(row)
    assert rows[1][:4] == bytes.fromhex("ff3840ff")
    assert rows[1][-4:] == bytes.fromhex("32ed65ff")
    assert rows[-1][:4] == bytes.fromhex("247fffff")
    assert rows[-1][-4:] == bytes.fromhex("ffd71aff")
    assert rows[33][32*4+3] == 0


def inspect(glb):
    assert struct.unpack_from("<4sII", glb) == (b"glTF", 2, len(glb))
    length, kind = struct.unpack_from("<I4s", glb, 12)
    assert kind == b"JSON" and length % 4 == 0
    doc = json.loads(glb[20:20+length])
    assert doc["asset"]["version"] == "2.0"
    binary = glb[28+length:]
    assert struct.unpack_from("<I4s", glb, 20+length) == (len(binary), b"BIN\x00")
    assert len(binary) % 4 == 0
    assert doc["buffers"] == [{"byteLength": len(binary)}]

    def view(i):
        v = doc["bufferViews"][i]
        start = v["byteOffset"]
        end = start+v["byteLength"]
        assert v["buffer"] == 0 and start % 4 == 0 and 0 <= start < end <= len(binary)
        return binary[start:end]

    def values(i):
        a = doc["accessors"][i]
        kind = {("VEC3", 5126): "<fff", ("VEC2", 5126): "<ff", ("SCALAR", 5125): "<I"}
        fmt = kind[a["type"], a["componentType"]]
        data, start = view(a["bufferView"]), a.get("byteOffset", 0)
        size = struct.calcsize(fmt)*a["count"]
        assert start % 4 == 0 and start+size <= len(data)
        return list(struct.iter_unpack(fmt, data[start:start+size]))

    nodes = [doc["nodes"][i] for i in doc["scenes"][doc["scene"]]["nodes"]]
    assert len(nodes) == 8 and len(doc["meshes"]) == 6
    assert nodes[2]["mesh"] == nodes[3]["mesh"] != nodes[4]["mesh"]
    assert nodes[2]["matrix"] != nodes[3]["matrix"]
    assert near(nodes[1]["matrix"][12:15], (-1.65, .05, .93))
    assert near(nodes[3]["matrix"][12:15], (.48, 0, -1.12))
    assert near(nodes[3]["matrix"][:3], (.74*math.cos(.52), 0, .74*math.sin(.52)))
    assert near(nodes[3]["matrix"][4:7], (0, 1.65, 0))
    assert near(nodes[3]["matrix"][8:11], (-.93*math.sin(.52), 0, .93*math.cos(.52)))

    def primitives(node):
        return doc["meshes"][node["mesh"]]["primitives"]

    for a, b in zip(primitives(nodes[2]), primitives(nodes[4]), strict=True):
        assert a["attributes"] == b["attributes"] and a["indices"] == b["indices"]
    assert primitives(nodes[2])[0]["material"] != primitives(nodes[4])[0]["material"]

    pose = nodes[-1]["matrix"]
    camera = doc["cameras"][nodes[-1]["camera"]]["perspective"]
    assert near((camera["yfov"], camera["aspectRatio"], camera["znear"], camera["zfar"]),
                (math.radians(47), 1.6, .07, 50))
    assert near(pose[12:15], (3.4, 2.85, 5.1))
    right, up, back = pose[:3], pose[4:7], pose[8:11]
    assert near(cross(right, up), back)
    target = sub((0, .76, -.55), pose[12:15])
    assert near((dot(target, right), dot(target, up), dot(target, back)), (0, 0, -math.dist(target, (0, 0, 0))))

    triangles = 0
    for node in nodes[:-1]:
        for part in primitives(node):
            assert part["mode"] == 4
            attr = part["attributes"]
            pos, normals, uv = (values(attr[k]) for k in ("POSITION", "NORMAL", "TEXCOORD_0"))
            assert len(pos) == len(normals) == len(uv)
            box = doc["accessors"][attr["POSITION"]]
            assert near(box["min"], [min(v) for v in zip(*pos)])
            assert near(box["max"], [max(v) for v in zip(*pos)])
            indices = [v for v, in values(part["indices"])]
            assert indices and len(indices) % 3 == 0 and max(indices) < len(pos)
            for i in range(0, len(indices), 3):
                a, b, c = indices[i:i+3]
                face = cross(sub(pos[b], pos[a]), sub(pos[c], pos[a]))
                for j in (a, b, c):
                    assert abs(dot(normals[j], normals[j])-1) < 1e-5 and dot(face, normals[j]) > 0
                triangles += 1
            m = doc["materials"][part["material"]]
            pbr = m["pbrMetallicRoughness"]
            assert pbr["metallicFactor"] == 0 and 0 < pbr["roughnessFactor"] <= 1
            if m["name"] in ("+X", "+Y", "+Z"):
                tip = {"+X": (1, 0, 0), "+Y": (0, 1, 0), "+Z": (0, 0, -1)}[m["name"]]
                assert tip in (pos[i] for i in indices)
            if m["name"] == "UV":
                assert m["alphaMode"] == "MASK" and m["doubleSided"] and m["alphaCutoff"] == .5
                assert [(u, v) for u, v in map(uv.__getitem__, indices[:3])] == [(0, 1), (1, 0), (0, 0)]
                source = doc["textures"][pbr["baseColorTexture"]["index"]]["source"]
                image = doc["images"][source]
                assert image["mimeType"] == "image/png" and "uri" not in image
                checker(view(image["bufferView"]))
            elif m["name"] == "Filter":
                assert m["alphaMode"] == "BLEND" and abs(pbr["baseColorFactor"][3]-.43) < 1e-6
            else:
                assert m["alphaMode"] == "OPAQUE"
    assert {m["name"] for m in doc["materials"]} == {
        "Grout", "Slate", "+X", "+Y", "+Z", "Enamel", "Teal", "Ivory", "Stand", "UV", "Filter"}
    assert triangles == 196
    print(f"Calibration GLB passed with {triangles} triangles and {len(glb)} bytes")


def main(executable):
    if not __debug__:
        raise RuntimeError("The fixture check requires Python assertions")
    with tempfile.TemporaryDirectory() as directory:
        out = Path(directory)/"reference.glb"
        subprocess.run([executable, out], check=True)
        data = out.read_bytes()
        assert subprocess.run([executable, out], capture_output=True).returncode != 0
        assert subprocess.run([executable, out, out], capture_output=True).returncode != 0
        assert out.read_bytes() == data
        inspect(data)


if __name__ == "__main__":
    main(sys.argv[1])
