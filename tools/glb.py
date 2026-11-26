"""Minimal GLB (glTF 2.0 binary) reader: returns triangles with baked node transforms.
Only what Crazy Cattle's models need: POSITION/NORMAL/TEXCOORD_0/indices + baseColor image."""
import json, struct, io
import numpy as np

COMP = {5120: np.int8, 5121: np.uint8, 5122: np.int16, 5123: np.uint16, 5125: np.uint32, 5126: np.float32}
NCOMP = {'SCALAR': 1, 'VEC2': 2, 'VEC3': 3, 'VEC4': 4, 'MAT4': 16}


def _quat_to_mat(q):
    x, y, z, w = q
    return np.array([
        [1-2*(y*y+z*z), 2*(x*y-z*w), 2*(x*z+y*w), 0],
        [2*(x*y+z*w), 1-2*(x*x+z*z), 2*(y*z-x*w), 0],
        [2*(x*z-y*w), 2*(y*z+x*w), 1-2*(x*x+y*y), 0],
        [0, 0, 0, 1]], dtype=np.float64)


def _node_matrix(n):
    if 'matrix' in n:
        return np.array(n['matrix'], dtype=np.float64).reshape(4, 4).T
    t = np.eye(4)
    t[:3, 3] = n.get('translation', [0, 0, 0])
    r = _quat_to_mat(n.get('rotation', [0, 0, 0, 1]))
    s = np.diag(list(n.get('scale', [1, 1, 1])) + [1])
    return t @ r @ s


def load_glb(path):
    data = open(path, 'rb').read()
    magic, ver, length = struct.unpack_from('<4sII', data, 0)
    assert magic == b'glTF', 'not a GLB'
    off = 12
    js = None
    binch = b''
    while off < len(data):
        clen, ctype = struct.unpack_from('<II', data, off)
        chunk = data[off+8: off+8+clen]
        if ctype == 0x4E4F534A:
            js = json.loads(chunk.decode('utf8'))
        elif ctype == 0x004E4942:
            binch = chunk
        off += 8 + clen

    def accessor(i):
        a = js['accessors'][i]
        bv = js['bufferViews'][a['bufferView']]
        dt = np.dtype(COMP[a['componentType']])
        nc = NCOMP[a['type']]
        base = bv.get('byteOffset', 0) + a.get('byteOffset', 0)
        stride = bv.get('byteStride', 0)
        cnt = a['count']
        if stride and stride != dt.itemsize * nc:
            raw = np.frombuffer(binch, dtype=np.uint8, count=stride*cnt, offset=base).reshape(cnt, stride)
            arr = np.ascontiguousarray(raw[:, :dt.itemsize*nc]).view(dt).reshape(cnt, nc)
        else:
            arr = np.frombuffer(binch, dtype=dt, count=cnt*nc, offset=base).reshape(cnt, nc)
        if a.get('normalized'):
            info = np.iinfo(dt)
            arr = np.maximum(arr.astype(np.float32) / info.max, -1.0)
        return arr

    def image_bytes(tex_index):
        img = js['images'][js['textures'][tex_index]['source']]
        if 'bufferView' in img:
            bv = js['bufferViews'][img['bufferView']]
            o = bv.get('byteOffset', 0)
            return binch[o:o+bv['byteLength']]
        return None

    prims = []  # each: dict(pos, nrm, uv, idx, image(bytes|None), color)

    def walk(ni, parent):
        n = js['nodes'][ni]
        m = parent @ _node_matrix(n)
        if 'mesh' in n:
            for p in js['meshes'][n['mesh']]['primitives']:
                at = p['attributes']
                pos = accessor(at['POSITION']).astype(np.float64)
                nrm = accessor(at['NORMAL']).astype(np.float64) if 'NORMAL' in at else np.tile([0, 1, 0], (len(pos), 1)).astype(np.float64)
                uv = accessor(at['TEXCOORD_0']).astype(np.float64) if 'TEXCOORD_0' in at else np.zeros((len(pos), 2))
                idx = accessor(p['indices']).astype(np.uint32).reshape(-1) if 'indices' in p else np.arange(len(pos), dtype=np.uint32)
                ph = np.c_[pos, np.ones(len(pos))] @ m.T
                nm = nrm @ np.linalg.inv(m[:3, :3]).T
                nm /= np.maximum(np.linalg.norm(nm, axis=1, keepdims=True), 1e-9)
                img = None
                color = (1.0, 1.0, 1.0, 1.0)
                if 'material' in p:
                    mat = js['materials'][p['material']]
                    pbr = mat.get('pbrMetallicRoughness', {})
                    color = tuple(pbr.get('baseColorFactor', [1, 1, 1, 1]))
                    if 'baseColorTexture' in pbr:
                        img = image_bytes(pbr['baseColorTexture']['index'])
                prims.append(dict(pos=ph[:, :3].astype(np.float32), nrm=nm.astype(np.float32),
                                  uv=uv.astype(np.float32), idx=idx, image=img, color=color))
        for c in n.get('children', []):
            walk(c, m)

    scene = js['scenes'][js.get('scene', 0)]
    for r in scene['nodes']:
        walk(r, np.eye(4))
    return prims


if __name__ == '__main__':
    import sys
    for f in sys.argv[1:]:
        ps = load_glb(f)
        allp = np.concatenate([p['pos'] for p in ps])
        print(f, 'prims', len(ps), 'verts', sum(len(p['pos']) for p in ps), 'tris', sum(len(p['idx'])//3 for p in ps),
              'bbox', allp.min(0).round(2), allp.max(0).round(2), 'img', [None if p['image'] is None else len(p['image']) for p in ps])
