"""Small DCM1 v2 writer for rigid, vertex-coloured models. No input game files."""
from math import cos, sin, tau, sqrt
from struct import pack, pack_into

I = (1, 0, 0, 0, 1, 0, 0, 0, 1)
ORIGIN = (0, 0, 0)


def shade(rgb, amount):
    return 0xff000000 | sum(min(255, round(((rgb >> n) & 255) * amount)) << n
                            for n in (0, 8, 16))


class Mesh:
    """Local coordinates. Each strip belongs to one joint, palette[j] = world[j]."""

    def __init__(self, parents):
        if not 1 <= len(parents) <= 128 or parents[0] != -1:
            raise ValueError('Bad root or joint count')
        if any(not 0 <= p < j for j, p in enumerate(parents) if j):
            raise ValueError('Joints must be in parent-first order')
        self.parents = parents
        self.bind = [(ORIGIN, I) for _ in parents]
        self.strips = []
        self.vertices = bytearray()
        self.low = [float('inf')] * 3
        self.high = [-float('inf')] * 3

    def face(self, joint, color, points):
        # Strip order A B C D yields triangles ABC and CBD.
        if len(points) not in (3, 4) or not 0 <= joint < len(self.parents):
            raise ValueError('Invalid face')
        self.strips.append(pack('<IHH', len(self.vertices) // 32, len(points), len(points) - 3))
        for p in points:
            for i, x in enumerate(p):
                if not -128 < x < 128:
                    raise ValueError('Unexpected local coordinate')
                self.low[i] = min(self.low[i], x)
                self.high[i] = max(self.high[i], x)
            self.vertices.extend(pack('<3f2f3hBBI', *p, 0, 0, 0, 0, 0, joint, 1, color))

    def shell(self, joint, axis, center, radii, rings, sides=8, square=False):
        """Bevelled lathe. Ring = (axial position, relative radius, colour to next ring).
        Radial axes cycle XYZ. A zero-radius end produces a triangle fan.
        A negative colour requests a self-lit surface (visor and LEDs).
        """
        a, u, v = axis, (axis + 1) % 3, (axis + 2) % 3
        def ring(x, r):
            for k in range(sides):
                t = tau * (k + .5) / sides
                c, s = cos(t), sin(t)
                scale = r / max(abs(c), abs(s)) if square else r
                p = list(center)
                p[a] += x
                p[u] += radii[0] * c * scale
                p[v] += radii[1] * s * scale
                yield p
        # Baked highlights keep the silhouette readable at DS pixel scale.
        for (x, r, tint), (y, z, _) in zip(rings, rings[1:]):
            start, end = list(ring(x, r)), list(ring(y, z))
            for k in range(sides):
                p, q = start[k - 1], start[k]
                m, n = end[k - 1], end[k]
                strip = (p, n, m) if r == 0 else (p, q, m) if z == 0 else (p, q, m, n)
                t = k * tau / sides
                normal = [0., 0., 0.]
                normal[a] = r - z
                normal[u], normal[v] = (y-x)*cos(t)/radii[0], (y-x)*sin(t)/radii[1]
                length = sqrt(sum(c*c for c in normal))
                light = (-.38*normal[0] + .84*normal[1] + .27*normal[2])/length
                color = shade(abs(tint), 1 if tint < 0 else .84 + .29*light)
                self.face(joint, color, strip)

    def pod(self, joint, center, size, color, bevel=.24, sides=8, square=True, axis=1):
        """Closed pod with a chamfer at each end, size in half extents."""
        d = size[axis]
        end = 1 - bevel
        self.shell(joint, axis, center, (size[(axis+1)%3], size[(axis+2)%3]),
                   [(-d, 0, color), (-d, end, color), (-d*end, 1, color),
                    (d*end, 1, color), (d, end, color), (d, 0, None)], sides, square)

    def encode(self, name):
        data = bytearray(148)
        def put(blob):
            off = len(data)
            data.extend(blob)
            data.extend(bytes(-len(data) % 4))
            return off
        nj = len(self.parents)
        joints = put(b''.join(pack('<hBB15f', p, 0, (t != ORIGIN) | ((rot != I) << 1),
                                   *t, *rot, 1, 1, 1)
                              for p, (t, rot) in zip(self.parents, self.bind)))
        order = put(pack(f'<{nj}H', *range(nj)))
        palette = put(b''.join(pack('<BBHI', 0, 0, j, 0) for j in range(nj)))
        # One untextured material, no culling, no dynamic lights, full opacity.
        mat = put(pack('<HH4B4I4f', 0xffff, 0x20, 31, 0, 0, 0, 0xffffffff, 0, 0, 0, 1, 1, 0, 0))
        ns, nv = len(self.strips), len(self.vertices) // 32
        if not 0 < nv < 65536:
            raise ValueError('DCM vertex limit')
        draw = put(pack('<HBBHHII', 0xffff, 1, 0, 0, 0, 0, ns))
        strips = put(b''.join(self.strips))
        verts = put(self.vertices)
        data.extend(bytes(-len(data) % 32))
        nq = nv - ns * 3
        pack_into('<4sHHI16sBBH6H2I11I4H3I6fII', data, 0,
                  b'DCM1', 2, 148, len(data), name.encode('ascii'), 2, 1, 0,
                  nj, nj, 0, 1, 0, 1, ns, nv,
                  joints, order, palette, 0, 0, mat, 0, draw, strips, verts, len(data),
                  nv, ns, ns-nq, nq, nv, ns, ns+nq, *self.low, *self.high, 0, 0)
        return bytes(data)
