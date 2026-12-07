#!/usr/bin/env python3
"""Convert an OBJ triangle mesh into the compact .mesh a viewer app links in (viewer.c).

    python3 scripts/make_mesh.py teapot.obj src/models/teapot.mesh

--z-up stands up a model whose up is +z, turning it to the viewer's +y.

teapot.obj is the copy in https://github.com/alecjacobson/common-3d-test-models (data/); the Utah teapot is Martin
Newell's, 1975.

.mesh layout, little-endian, each array starting on a 4-byte boundary:
    "MESH", vertex count, triangle count, 0
    positions  int16 x, y, z per vertex: centred on the bounding box, the longest side scaled to -32767..32767
    normals    int8 x, y, z per vertex: area-weighted average of the faces around it, scaled to -127..127
    indices    uint16 a, b, c per triangle, counter-clockwise seen from outside
"""
import math
import struct
import sys


def read_obj(path):
    verts, faces = [], []
    with open(path) as f:
        for line in f:
            parts = line.split()
            if not parts:
                continue
            if parts[0] == 'v':
                verts.append(tuple(float(x) for x in parts[1:4]))
            elif parts[0] == 'f':
                idx = [int(p.split('/')[0]) - 1 for p in parts[1:]]
                for k in range(1, len(idx) - 1):   # fan out anything bigger than a triangle
                    faces.append((idx[0], idx[k], idx[k + 1]))
    return verts, faces


def main():
    args = sys.argv[1:]
    z_up = '--z-up' in args
    src, dst = [a for a in args if a != '--z-up']
    verts, faces = read_obj(src)
    if z_up:
        verts = [(x, z, -y) for x, y, z in verts]   # a quarter turn about x, so faces keep their winding
    if len(verts) > 65535:
        sys.exit(f'{len(verts)} vertices: 16-bit indices hold at most 65535')

    lo = [min(v[k] for v in verts) for k in range(3)]
    hi = [max(v[k] for v in verts) for k in range(3)]
    centre = [(lo[k] + hi[k]) / 2 for k in range(3)]
    half = max(hi[k] - lo[k] for k in range(3)) / 2

    normals = [[0.0, 0.0, 0.0] for _ in verts]
    for a, b, c in faces:
        pa, pb, pc = verts[a], verts[b], verts[c]
        u = [pb[k] - pa[k] for k in range(3)]
        w = [pc[k] - pa[k] for k in range(3)]
        n = (u[1] * w[2] - u[2] * w[1], u[2] * w[0] - u[0] * w[2], u[0] * w[1] - u[1] * w[0])  # length = 2 x area
        for i in (a, b, c):
            for k in range(3):
                normals[i][k] += n[k]

    out = bytearray(struct.pack('<4sIII', b'MESH', len(verts), len(faces), 0))
    for v in verts:
        out += struct.pack('<3h', *(round((v[k] - centre[k]) / half * 32767) for k in range(3)))
    out += b'\0' * (-len(out) % 4)
    for n in normals:
        length = math.sqrt(sum(x * x for x in n)) or 1.0
        out += struct.pack('<3b', *(round(x / length * 127) for x in n))
    out += b'\0' * (-len(out) % 4)
    for f in faces:
        out += struct.pack('<3H', *f)
    out += b'\0' * (-len(out) % 4)
    with open(dst, 'wb') as f:
        f.write(out)
    print(f'{dst}: {len(verts)} vertices, {len(faces)} triangles, {len(out)} bytes')


if __name__ == '__main__':
    main()
