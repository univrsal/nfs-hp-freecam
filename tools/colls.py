#!/usr/bin/env python3
"""List loaded PolygonSoupList collision resources and check car/camera coverage."""
import sys, struct, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import memscan as m, numpy as np

def find_lists(M):
    out = []
    for base, b in M.chunks():
        if base & 0xF: continue
        n = len(b) // 16 * 16
        if n < 0x30: continue
        f = np.frombuffer(b[:n], dtype='<f4').reshape(-1, 4); u = np.frombuffer(b[:n], dtype='<u4').reshape(-1, 4)
        k = len(f) - 3
        mn = f[:k, :3]; mx = f[1:k+1, :3]; tail = u[2:k+2]
        with np.errstate(all='ignore'):
            ok = np.all(mn < mx, 1) & np.all(np.abs(mn) < 15000, 1) & np.all(np.abs(mx) < 15000, 1) & np.all((mx - mn) < 5000, 1)
            ok &= (tail[:, 0] > 0x10000) & (tail[:, 1] > 0x10000) & (tail[:, 2] > 0) & (tail[:, 2] < 5000) & (tail[:, 3] > 0x30) & (tail[:, 3] < 0x1000000)
        for i in np.nonzero(ok)[0]:
            soups = int(tail[i, 0]); p0 = M.u32(soups)
            h = M.read(p0, 0x10) if p0 else None
            if not h: continue
            pp, pv, dsz, ox, oy, oz, nq, tot, nv = struct.unpack('<IIHbbbBBB', h)
            if pv != p0 + 0x10 or tot == 0 or nq > tot: continue
            out.append((base + i * 16, mn[i].copy(), mx[i].copy(), int(tail[i, 2])))
    return out

if __name__ == '__main__':
    M = m.Mem()
    L = find_lists(M)
    cam = M.u32(M.u32(0xe25274) + 4); cp = np.array(struct.unpack('<3f', M.read(cam + 0x140, 12)))
    g = M.u32(0xe2e66c); p = M.u32(g + 0x5f04); v = M.u32(g + 0x19ac + p * 0x9c0)
    c = M.u32(0xe25264); base = M.u32(M.u32(c + 4) + 0x2c7c); body = M.u32(0xe1b47c + (base + v) * 4)
    car = np.array(struct.unpack('<3f', M.read(body + 0x40, 12)))
    print('camera', np.round(cp, 1), ' car', np.round(car, 1))
    for a, mn, mx, ns in sorted(L, key=lambda x: x[1][0]):
        tag = (' <-CAM' if np.all(mn[[0,2]] <= cp[[0,2]]) and np.all(cp[[0,2]] <= mx[[0,2]]) else '') + \
              (' <-CAR' if np.all(mn[[0,2]] <= car[[0,2]]) and np.all(car[[0,2]] <= mx[[0,2]]) else '')
        print(f'{a:08x} x[{mn[0]:8.1f},{mx[0]:8.1f}] z[{mn[2]:8.1f},{mx[2]:8.1f}] soups {ns}{tag}')
    print(len(L), 'lists')
