#!/usr/bin/env python3
"""Minimal Cheat-Engine-style memory scanner for NFS11.exe running under Wine/Proton.

Reads the game's memory via /proc/<pid>/mem (needs kernel.yama.ptrace_scope=0 or root).
Scan state is kept in a .npz file between invocations so searches can be narrowed step by step.

Usage examples:
  memscan.py pid
  memscan.py read 0xe2e66c 16            # hex dump (also dwords + floats)
  memscan.py ptr "[[0xe2e66c]+0x10f0]"   # resolve a pointer expression
  memscan.py fscan 123.5 --tol 0.5        # first scan: floats near a value
  memscan.py fnext changed|unchanged|inc|dec|near V [--tol T]
  memscan.py list [N]                     # show current candidates
  memscan.py msnap A                      # snapshot all 4x4 transform matrices as set "A"
  memscan.py mdiff A B --min 1 --max 200  # matrices whose translation moved between snapshots
  memscan.py watch ADDR [count] [fmt]     # print values a few times per second
"""
import argparse, os, re, struct, sys, time
import numpy as np

EXE_TIMESTAMP = 1304508506  # NFS11.exe v1.0.5.0 (Steam)
STATE_DIR =os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "re", "scanstate")


def find_pid():
    best = None
    for p in os.listdir("/proc"):
        if not p.isdigit():
            continue
        try:
            cmd = open(f"/proc/{p}/cmdline", "rb").read().replace(b"\0", b" ")
        except OSError:
            continue
        if b"NFS11.exe" in cmd:
            # must actually have the exe image loaded at 0x400000 (filters out ghidra, shells...)
            try:
                with open(f"/proc/{p}/mem", "rb", buffering=0) as f:
                    f.seek(0x400000); hdr = f.read(0x400)
            except OSError:
                continue
            if hdr[:2] == b"MZ":
                pe = struct.unpack_from("<I", hdr, 0x3C)[0]
                if pe < 0x3F8 and struct.unpack_from("<I", hdr, pe + 8)[0] == EXE_TIMESTAMP:
                    best = int(p)
    if best is None:
        sys.exit("NFS11.exe not running")
    return best


def regions(pid, writable_only=True):
    out = []
    for line in open(f"/proc/{pid}/maps"):
        parts = line.split()
        lo, hi = (int(x, 16) for x in parts[0].split("-"))
        perms = parts[1]
        if hi > 0xFFFFFFFF or "r" not in perms:
            continue
        if writable_only and "w" not in perms:
            continue
        path = parts[5] if len(parts) > 5 else ""
        if path.endswith((".so", ".dll.so")) or "/usr/lib" in path:
            continue
        out.append((lo, hi, perms, path))
    return out


class Mem:
    def __init__(self, pid=None):
        self.pid = pid or find_pid()
        self.f = open(f"/proc/{self.pid}/mem", "rb", buffering=0)

    def read(self, addr, n):
        try:
            self.f.seek(addr)
            return self.f.read(n)
        except OSError:
            return None

    def u32(self, a):
        b = self.read(a, 4)
        return struct.unpack("<I", b)[0] if b and len(b) == 4 else None

    def chunks(self, writable_only=True, chunk=1 << 24):
        for lo, hi, perms, path in regions(self.pid, writable_only):
            a = lo
            while a < hi:
                n = min(chunk, hi - a)
                b = self.read(a, n)
                if b:
                    yield a, b
                a += n


def eval_ptr(m, expr):
    """Evaluate expressions like [[0xe2e66c]+0x10f0]+0x8bc"""
    expr = expr.strip()
    def ev(s):
        s = s.strip()
        # split top-level + / -
        depth, terms, cur, sign = 0, [], "", 1
        for ch in s:
            if ch == "[": depth += 1
            if ch == "]": depth -= 1
            if ch in "+-" and depth == 0 and cur.strip():
                terms.append((sign, cur)); cur = ""; sign = 1 if ch == "+" else -1
                continue
            cur += ch
        terms.append((sign, cur))
        total = 0
        for sg, t in terms:
            t = t.strip()
            if t.startswith("[") and t.endswith("]"):
                v = m.u32(ev(t[1:-1]))
                if v is None:
                    raise ValueError(f"unreadable pointer in {t}")
            else:
                v = int(t, 0)
            total += sg * v
        return total & 0xFFFFFFFF
    return ev(expr)


def hexdump(m, addr, n):
    b = m.read(addr, n) or b""
    for i in range(0, len(b), 16):
        row = b[i:i + 16]
        dws = struct.unpack(f"<{len(row)//4}I", row[: len(row) // 4 * 4])
        fl = struct.unpack(f"<{len(row)//4}f", row[: len(row) // 4 * 4])
        print(f"{addr+i:08x}  {row.hex(' ')}  | " + " ".join(f"{d:08x}" for d in dws) + "  | " +
              " ".join(f"{f:10.3f}" if abs(f) < 1e7 and (abs(f) > 1e-4 or f == 0) else "         ~" for f in fl))


# ---------- float value scans ----------

def state_path(name):
    os.makedirs(STATE_DIR, exist_ok=True)
    return os.path.join(STATE_DIR, name + ".npz")


def fscan(m, value, tol, step=4):
    addrs, vals = [], []
    for base, b in m.chunks():
        a = np.frombuffer(b[: len(b) // 4 * 4], dtype="<f4")
        with np.errstate(invalid="ignore"):
            idx = np.nonzero(np.abs(a - value) <= tol)[0]
        addrs.append(base + idx.astype(np.uint64) * 4); vals.append(a[idx])
    A = np.concatenate(addrs) if addrs else np.zeros(0, np.uint64)
    V = np.concatenate(vals) if vals else np.zeros(0, np.float32)
    np.savez(state_path("fscan"), a=A, v=V)
    print(f"{len(A)} candidates")


def read_many(m, A):
    out = np.full(len(A), np.nan, dtype=np.float32)
    # group by page for speed
    order = np.argsort(A)
    As = A[order]
    i = 0
    while i < len(As):
        start = int(As[i]) & ~0xFFF
        j = i
        while j < len(As) and int(As[j]) < start + 0x10000:
            j += 1
        b = m.read(start, 0x10000 + 4)
        if b:
            for k in range(i, j):
                off = int(As[k]) - start
                if off + 4 <= len(b):
                    out[order[k]] = struct.unpack_from("<f", b, off)[0]
        i = j
    return out


def fnext(m, mode, value=None, tol=0.0):
    st = np.load(state_path("fscan"))
    A, V = st["a"], st["v"]
    N = read_many(m, A)
    with np.errstate(invalid="ignore"):
        if mode == "changed": keep = N != V
        elif mode == "unchanged": keep = N == V
        elif mode == "inc": keep = N > V
        elif mode == "dec": keep = N < V
        elif mode == "near": keep = np.abs(N - value) <= tol
        else: sys.exit("bad mode")
    keep &= ~np.isnan(N)
    np.savez(state_path("fscan"), a=A[keep], v=N[keep])
    print(f"{keep.sum()} candidates (from {len(A)})")


def flist(m, n):
    st = np.load(state_path("fscan"))
    A = st["a"]
    N = read_many(m, A[:n])
    for a, v in zip(A[:n], N):
        print(f"{int(a):08x}  {v}")


# ---------- transform matrix scans ----------

def find_matrices(m):
    """Find 16-byte aligned row-major 4x4 affine matrices: orthonormal 3x3, w column (0,0,0,1)."""
    res_a, res_t = [], []
    for base, b in m.chunks():
        if base & 0xF:
            continue
        n = len(b) // 64 * 64
        if n == 0:
            continue
        # every 16-byte alignment: build views offset by 0,16,32,48
        f = np.frombuffer(b[:n], dtype="<f4")
        for off in range(4):
            g = f[off * 4:]
            k = len(g) // 16
            if k == 0:
                continue
            M = g[: k * 16].reshape(k, 16)
            with np.errstate(invalid="ignore", over="ignore"):
                # engine leaves junk in m[15] (and sometimes the w column), so only require a sane w column
                ok = (np.abs(M[:, 3]) < 2) & (np.abs(M[:, 7]) < 2) & (np.abs(M[:, 11]) < 2)
                idx = np.nonzero(ok)[0]
                if len(idx) == 0:
                    continue
                R = M[idx][:, [0, 1, 2, 4, 5, 6, 8, 9, 10]].reshape(-1, 3, 3).astype(np.float64)
                n2 = (R ** 2).sum(axis=2)
                good = np.all(np.abs(n2 - 1) < 1e-3, axis=1)
                d01 = np.abs((R[:, 0] * R[:, 1]).sum(1)); d02 = np.abs((R[:, 0] * R[:, 2]).sum(1))
                good &= (d01 < 1e-3) & (d02 < 1e-3)
                T = M[idx][:, 12:15].astype(np.float64)
                good &= np.all(np.abs(T) < 20000, axis=1) & np.any(np.abs(T) > 1, axis=1)
                # skip identity rotations (too common, mostly not interesting)
                good &= ~((R[:, 0, 0] == 1) & (R[:, 1, 1] == 1) & (R[:, 2, 2] == 1))
            sel = idx[good]
            res_a.append(base + off * 16 + sel.astype(np.uint64) * 64)
            res_t.append(M[sel][:, 12:15])
    A = np.concatenate(res_a) if res_a else np.zeros(0, np.uint64)
    T = np.concatenate(res_t) if res_t else np.zeros((0, 3), np.float32)
    return A, T


def msnap(m, name):
    A, T = find_matrices(m)
    np.savez(state_path("mat_" + name), a=A, t=T, time=time.time())
    print(f"snapshot {name}: {len(A)} matrices")


def mdiff(m, a, b, mn, mx, limit):
    sa, sb = np.load(state_path("mat_" + a)), np.load(state_path("mat_" + b))
    da = dict(zip(sa["a"].tolist(), sa["t"]))
    rows = []
    for addr, t in zip(sb["a"].tolist(), sb["t"]):
        if addr in da:
            d = float(np.linalg.norm(t - da[addr]))
            if mn <= d <= mx:
                rows.append((d, addr, da[addr], t))
    rows.sort(key=lambda r: -r[0])
    print(f"{len(rows)} matrices moved between {mn} and {mx} units")
    for d, addr, t0, t1 in rows[:limit]:
        print(f"{addr:08x}  moved {d:8.2f}   {np.round(t0,2)} -> {np.round(t1,2)}")


def watch(m, addr, count, fmt, interval):
    sz = struct.calcsize("<" + fmt)
    for _ in range(count):
        b = m.read(addr, sz)
        print(time.strftime("%H:%M:%S"), struct.unpack("<" + fmt, b) if b else None, flush=True)
        time.sleep(interval)


def main():
    ap = argparse.ArgumentParser()
    sub = ap.add_subparsers(dest="cmd", required=True)
    sub.add_parser("pid")
    p = sub.add_parser("read"); p.add_argument("addr"); p.add_argument("n", nargs="?", default="64")
    p = sub.add_parser("ptr"); p.add_argument("expr"); p.add_argument("n", nargs="?", default="0")
    p = sub.add_parser("fscan"); p.add_argument("value", type=float); p.add_argument("--tol", type=float, default=0.01)
    p = sub.add_parser("fnext"); p.add_argument("mode"); p.add_argument("value", nargs="?", type=float); p.add_argument("--tol", type=float, default=0.01)
    p = sub.add_parser("list"); p.add_argument("n", nargs="?", type=int, default=50)
    p = sub.add_parser("msnap"); p.add_argument("name")
    p = sub.add_parser("mdiff"); p.add_argument("a"); p.add_argument("b")
    p.add_argument("--min", type=float, default=0.5); p.add_argument("--max", type=float, default=1000); p.add_argument("--limit", type=int, default=60)
    p = sub.add_parser("watch"); p.add_argument("addr"); p.add_argument("count", nargs="?", type=int, default=10)
    p.add_argument("fmt", nargs="?", default="3f"); p.add_argument("--interval", type=float, default=0.5)
    args = ap.parse_args()

    m = Mem()
    if args.cmd == "pid":
        print(m.pid)
        for r in regions(m.pid, False):
            if "NFS11" in r[3]:
                print(f"{r[0]:08x}-{r[1]:08x} {r[2]} {r[3]}")
    elif args.cmd == "read":
        hexdump(m, eval_ptr(m, args.addr), int(args.n, 0))
    elif args.cmd == "ptr":
        v = eval_ptr(m, args.expr); print(f"{v:08x}")
        if int(args.n, 0): hexdump(m, v, int(args.n, 0))
    elif args.cmd == "fscan": fscan(m, args.value, args.tol)
    elif args.cmd == "fnext": fnext(m, args.mode, args.value, args.tol)
    elif args.cmd == "list": flist(m, args.n)
    elif args.cmd == "msnap": msnap(m, args.name)
    elif args.cmd == "mdiff": mdiff(m, args.a, args.b, args.min, args.max, args.limit)
    elif args.cmd == "watch": watch(m, eval_ptr(m, args.addr), args.count, args.fmt, args.interval)


if __name__ == "__main__":
    main()
