"""Makes SWAT 3's own officer follow the hands of a first-person animation pack (.glb from Sketchfab).
Writes one file the viewmodel reads: for every moment of every movement, where the officer's arm and
finger bones, his weapon and its magazine are before the camera. Nothing of the pack's look is used.
Written for "M4 - FPS Weapon Animations Pack" by BarcodeGames (CC BY 4.0).
usage: python convert_arms.py pack.glb Swatdata.res out/swat3d11_m4.anim        needs numpy
Neither the pack nor the result belongs in the repository."""
import json, struct, sys, zipfile
import numpy as np

INCH = 100 / 2.54                       # the pack is in metres, the game in inches
ANCHOR = np.array([.17, .16, 6.95])     # in the rifle's bone (cm): barrel, above the middle of the magazine
CLIPS = ["Draw", "Holster", "Fire", "Reload", "Reload_Empty"]
FPS = 30
CURL = {9: (10, 24, 20), 28: (0, 6, 6)}  # the officer's fingers are longer: bent further, degrees per joint

# ---- the pack -------------------------------------------------------------------------------------
raw = open(sys.argv[1], "rb").read()
n, = struct.unpack("<I", raw[12:16])
J, B = json.loads(raw[20:20 + n]), raw[28 + n:]
N = J["nodes"]
TYPES = {5126: ("<f4", 4), 5123: ("<u2", 2), 5125: ("<u4", 4), 5121: ("u1", 1)}
COUNT = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT4": 16}

def acc(i):
    a = J["accessors"][i]; v = J["bufferViews"][a["bufferView"]]; t, s = TYPES[a["componentType"]]; c = COUNT[a["type"]]
    return np.ndarray((a["count"], c), t, B, v.get("byteOffset", 0) + a.get("byteOffset", 0), (v.get("byteStride") or s * c, s)).copy()

clips = {}
for a in J["animations"]:
    clips[a["name"]] = {(c["target"]["node"], c["target"]["path"]): (acc(a["samplers"][c["sampler"]]["input"])[:, 0], acc(a["samplers"][c["sampler"]]["output"])) for c in a["channels"]}

def sample(key, t, turn):
    T, V = key
    if t <= T[0]: return V[0]
    if t >= T[-1]: return V[-1]
    i = np.searchsorted(T, t) - 1; k = (t - T[i]) / (T[i + 1] - T[i]); a, b = V[i], V[i + 1]
    if turn and np.dot(a, b) < 0: b = -b
    r = a + (b - a) * k
    return r / np.linalg.norm(r) if turn else r

def matrix(q):
    x, y, z, w = np.array(q) / np.linalg.norm(q)
    return np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)], [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)], [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])

def world(clip, t):
    W = {}
    def go(i, P):
        x = N[i]
        if "matrix" in x: L = np.array(x["matrix"]).reshape(4, 4).T
        else:
            g = lambda p, d: sample(clip[(i, p)], t, p == "rotation") if (i, p) in clip else np.array(x.get(p, d), float)
            L = np.eye(4); L[:3, :3] = matrix(g("rotation", [0, 0, 0, 1])) * g("scale", [1, 1, 1]); L[:3, 3] = g("translation", [0, 0, 0])
        W[i] = P @ L
        for c in x.get("children", []): go(c, W[i])
    for r in J["scenes"][0]["nodes"]: go(r, np.eye(4))
    return W

def node(prefix): return next(i for i, x in enumerate(N) if x.get("name", "").startswith(prefix))
CAM, GUN, MAG = node("FPS_Camera_j"), node("Main_j"), node("Mag1_j")

# ---- the officer's bones --------------------------------------------------------------------------
def skeleton(d):
    p = 16 + 2 + 4; k, = struct.unpack_from("<H", d, p); p += 2 + k
    c, = struct.unpack_from("<H", d, p); p += 2; out = []
    for _ in range(c):
        p += 2; k, = struct.unpack_from("<H", d, p); p += 2 + k
        par, *f = struct.unpack_from("<H7f", d, p); p += 30; out.append((par, np.array(f[:3]), np.array(f[3:])))
    return out
z = zipfile.ZipFile(sys.argv[2])
bones = skeleton(z.read(next(x for x in z.namelist() if x.lower().endswith("/swt_blue_rifl_high.gsm"))))
assert len(bones) == 52
rest = []
for par, t, q in bones:
    L = np.eye(4); L[:3, :3] = matrix(q * [-1, -1, -1, 1]); L[:3, 3] = t; rest.append(L if par == 65535 else rest[par] @ L)

ARMS = [dict(up=7, fore=8, hand=9, fingers=[10 + 3 * k for k in range(5)], pu=37, pf=38, ph=39, pt=[40, 44, 48, 52, 56]),
        dict(up=26, fore=27, hand=28, fingers=[29 + 3 * k for k in range(5)], pu=14, pf=15, ph=16, pt=[17, 21, 25, 29, 33])]
OUT = list(range(7, 25)) + list(range(26, 44))

U = lambda v: v / np.linalg.norm(v)
def frame(d, s): d = U(d); s = U(s - d * (s @ d)); return np.array([d, s, np.cross(d, s)]).T
def rot(M): return np.array([U(c) for c in M[:3, :3].T]).T
def about(ax, a): K = np.array([[0, -ax[2], ax[1]], [ax[2], 0, -ax[0]], [-ax[1], ax[0], 0]]); return np.eye(3) + np.sin(a) * K + (1 - np.cos(a)) * K @ K

def refs(P, hand, st, last):
    """how hand and fingers lie in the axes of their own bones: along, and across the knuckles"""
    X = lambda i: P[i][:3, 3]
    kn = X(st[4]) - X(st[1]); mid = (X(st[1]) + X(st[4])) / 2
    o = {"hand": rot(P[hand]).T @ frame(mid - X(hand), kn)}; palm = np.cross(mid - X(hand), kn)
    for k in range(5):
        for j in range(3):
            i = st[k] + j; d = X(i + 1) - X(i) if j < 2 or last else rot(P[i])[:, 0]
            o[k, j] = rot(P[i]).T @ frame(d, palm if k == 0 else kn)
    return o
bindpose = world({}, 0)
for a in ARMS: a["rs"] = refs(rest, a["hand"], a["fingers"], False); a["rp"] = refs(bindpose, a["ph"], a["pt"], True)

def officer(W):
    out = {}
    for a in ARMS:
        X = lambda i: W[i][:3, 3] * INCH
        at = lambda i: bones[i][1]
        rs, rp = a["rs"], a["rp"]
        H = np.eye(4); H[:3, :3] = rot(W[a["ph"]]) @ rp["hand"] @ rs["hand"].T      # knuckles where the pack's are
        H[:3, 3] = (X(a["pt"][1]) + X(a["pt"][4])) / 2 - H[:3, :3] @ ((at(a["fingers"][1]) + at(a["fingers"][4])) / 2); out[a["hand"]] = H
        kn = X(a["pt"][4]) - X(a["pt"][1])
        bend = 1 if a["hand"] == 9 else -1
        for k in range(5):
            par, extra = H, 0
            for j in range(3):
                i = a["fingers"][k] + j; M = np.eye(4); R = rot(W[a["pt"][k] + j]) @ rp[k, j]
                if k:
                    extra += np.radians(CURL[a["hand"]][j]); R = about(R[:, 1], bend * extra) @ R
                M[:3, :3] = R @ rs[k, j].T; M[:3, 3] = (par @ np.r_[at(i), 1])[:3]; out[i] = M; par = M
        # forearm and upper arm along the pack's, hinged at the elbow as in the officer's own pose
        du = U(X(a["pf"]) - X(a["pu"])); df = U(X(a["ph"]) - X(a["pf"])); hinge = np.cross(du, df)
        su, sf, sh = rest[a["up"]], rest[a["fore"]], rest[a["hand"]]
        sd = sf[:3, 3] - su[:3, 3]; se = sh[:3, 3] - sf[:3, 3]; hs = np.cross(sd, se)
        n0 = np.cross(df, U(hinge)); t = np.arctan2(kn @ n0, kn @ U(hinge)) - np.pi / 2; t = (t + np.pi) % (2 * np.pi) - np.pi
        F = np.eye(4); F[:3, :3] = about(df, t / 2) @ frame(df, hinge) @ (sf[:3, :3].T @ frame(se, hs)).T      # half of the wrist's turn
        F[:3, 3] = H[:3, 3] - df * np.linalg.norm(at(a["hand"])); out[a["fore"]] = F
        M = np.eye(4); M[:3, :3] = frame(du, hinge) @ (su[:3, :3].T @ frame(sd, hs)).T; M[:3, 3] = F[:3, 3] - du * np.linalg.norm(at(a["fore"])); out[a["up"]] = M
    return out

# ---- the file -------------------------------------------------------------------------------------
def span(c): return min(k[0][0] for k in c.values()), max(k[0][-1] for k in c.values())
def view(W):                                        # world (inches) -> right, up, forward from the camera
    V = np.eye(4); V[:3, :3] = [[-1, 0, 0], [0, 1, 0], [0, 0, 1]]; V[:3, 3] = -V[:3, :3] @ W[CAM][:3, 3] * INCH; return V
# the weapon's own space: right, up, forward from the anchor, in inches -> the rifle's bone in the pack
G = np.eye(4); G[:3, :3] = np.diag([-2.54, 2.54, 2.54]); G[:3, 3] = ANCHOR
S = np.diag([INCH, INCH, INCH, 1])
def rows(M): return M[:3, :].T.astype("<f4").tobytes()      # where x, y and z go, then the shift
def gunspace(W): return S @ W[GUN] @ G

def build():
    first = world(clips["Fire"], span(clips["Fire"])[0]); magrest = np.linalg.inv(gunspace(first)) @ S @ first[MAG]
    out = bytearray(b"S3VMAN1\0") + struct.pack("<2i", len(OUT), len(CLIPS)) + bytes(OUT)
    for name in CLIPS:
        a, b = span(clips[name]); frames = int(round((b - a) * FPS)) + 1
        out += name.encode().ljust(16, b"\0") + struct.pack("<if", frames, FPS)
        for f in range(frames):
            W = world(clips[name], a + f / FPS); V = view(W); o = officer(W); g = gunspace(W)
            for i in OUT: out += rows(V @ o[i])
            out += rows(V @ g) + rows(np.linalg.inv(g) @ S @ W[MAG] @ np.linalg.inv(magrest))
        print(name, frames, "frames")
    return out

if __name__ == "__main__":
    d = build(); open(sys.argv[3], "wb").write(d); print(len(d), "bytes")
