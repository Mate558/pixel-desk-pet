# =====================================================================
#  ClaudePet doboz – Blender generátor
#  Futtatás:  blender -b -P claudepet_doboz_blender.py -- <kimeneti mappa>
#  (vagy Blenderben: Scripting fül -> Open -> Run Script)
#  Két rész: HÁZ (felül zárt, alul nyitott) + ALAPLAP (alulról csavarozva)
#  Minden méret mm. A modulokat MÉRD LE, és írd át lent, ha eltér!
# =====================================================================
import bpy, bmesh, math, os, sys
from mathutils import Matrix, Vector
from mathutils.bvhtree import BVHTree

argv = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
OUT = argv[0] if argv else os.path.dirname(bpy.data.filepath or os.getcwd())
RENDER = "--norender" not in argv

# ---------------- Doboz ----------------
t, W, D, H = 2.8, 100.0, 62.0, 64.0   # wall, inner width (x), depth (y), height (z): Claude figure proportions (~1.5 : 1)

# ---------------- Claude figure (proportions of the pixel figure: body 44 x 28, eyes 5 x 8, arms 7 x 7, legs 5 x 6) ----------------
leg_h, leg_w, leg_in = 14.0, 12.0, 4.0      # legs: front/back wall continues down, thickened inward with a 45 deg slope
leg_cx = [W / 2 + k for k in (-36.0, -12.0, 12.0, 36.0)]
arm_out, arm_hz, arm_dy, arm_z0, arm_y0 = 16.0, 16.0, 14.0, 22.0, 6.0   # square arms (separate, plug in)
peg, peg_len = 6.0, 4.6                                                   # arm peg, hole = peg + 0.4
eye_w, eye_h, eye_dp, eye_dx, eye_z0 = 12.0, 18.0, 1.6, 20.4, 29.0      # big eyes = the face (black inserts optional)
r_out, top_ch, clr = 2.0, 0.8, 0.3

# ---------------- OLED 0.96" SSD1306 (elöl) ----------------
oled_w, oled_h = 27.5, 27.8
oled_hole_dx, oled_hole_dz = 23.3, 23.8   # rögzítőlyukak távolsága (középtől középig)
oled_peg_d, oled_stack = 1.8, 1.6         # tüske átmérő; üveg eleje -> panel eleje
win_w, win_h, win_dz = 24.0, 14.0, 1.0    # ablak; közepe ennyivel a panel közepe fölött
pcb = 1.6
oled_cx, oled_cz = W / 2, 15.0             # screen on the belly, under the eyes

# ---------------- TTP223 érintő (tető) ----------------
tp_w, tp_d = 15.5, 11.5       # modul (x hossz, y szélesség), lábak a +x oldalon
tp_thin, tp_frame = 1.0, 9.0  # tető vastagsága az érintő fölött; a zárt kamra mélysége
tp_wall, tp_gap = 1.6, 4.0    # kamrafal; ennyi szabad hely marad körülötte (más kábel ne jöjjön közelebb)
tp_cx, tp_cy = W / 2, 38.0
heart_s, heart_dp = 10.0, 0.4

# ---------------- ESP32 DevKit 30-pin: on its long edge along the right wall, pins inward, USB-C out the back ----------------
esp_len, esp_w = 51.8, 28.2                   # ESP32-WROOM-32 30-pin DevKit (DOIT V1), measured 51.8 x 28.2
esp_px1 = W - 6.0                              # outer face of the PCB (component side faces the right wall)
esp_px0 = esp_px1 - pcb
esp_y0 = 8.0                                   # just behind the front-right screw post
esp_y1 = esp_y0 + esp_len                      # USB end, at the back wall
esp_z0 = 4.0                                   # bottom edge of the board
esp_cz = esp_z0 + esp_w / 2
usb_w, usb_h = 13.0, 8.5

# ---------------- DHT11 (alaplapon, bal fal mellett) ----------------
dht_len, dht_hgt, dht_t, dht_y0 = 30.0, 13.0, 8.0, 8.0   # DHT11 on its blue module board: 28 mm board + pin header, lying along the left wall

# ---------------- Mikrofon (hátsó fal) / csipogó (jobb fal) ----------------
mic_d, mic_x, mic_z = 9.8, 14.0, H - 15
bz_d, bz_x, bz_y = 12.0, 57.0, 30.0             # buzzer: on the base plate, sounding DOWN through it (the top stays smooth)
sleeve_len, sleeve_wl = 3.0, 1.2

# ---------------- Kábelelosztó (alaplapon, elöl) ----------------
spl_w, spl_d, spl_h = 20.0, 10.0, 8.0     # 2 x 1 cm, magasság becsült
spl_x0, spl_y0 = 20.0, 46.0               # back left (the screen is now in front)

# ---------------- IR vevő (elöl, a kijelző alatt középen) ----------------
ir_y, ir_z, ir_hole, ir_in = 40.0, 28.0, 5.6, 7.4   # IR: left side, behind its own small grille above the DHT11 grille (tape / hot-glue it to the wall)   # lyuk a kupolának; a hüvely belső mérete a vevő testének

# ---------------- Kábelek ----------------
dup_len, bend = 15.0, 5.0                 # merev csatlakozóvég + hely a hajlításnak

# ---------------- Csavarok ----------------
post_d, post_h, screw_d, post_in = 7.0, 10.0, 2.5, 4.0   # screw_d 2.5 = M3 önmetsző
posts = [(post_in, post_in), (W - post_in, post_in), (post_in, D - post_in), (60.0, D - post_in)]   # back-right post moved: the ESP32 stands there
plate_t, lip_h, lip_w = 3.0, 3.0, 1.2

SEG = 48

# =====================================================================
for ob in list(bpy.data.objects):
    bpy.data.objects.remove(ob, do_unlink=True)
for c in list(bpy.data.collections):
    bpy.data.collections.remove(c)
scene = bpy.context.scene
scene.unit_settings.system = 'METRIC'
scene.unit_settings.scale_length = 0.001
scene.unit_settings.length_unit = 'MILLIMETERS'

def coll(name, hide=False):
    c = bpy.data.collections.new(name)
    scene.collection.children.link(c)
    c.hide_render = hide
    c.hide_viewport = hide
    return c

def to_obj(name, bm, c):
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    me = bpy.data.meshes.new(name)
    bm.to_mesh(me)
    bm.free()
    ob = bpy.data.objects.new(name, me)
    c.objects.link(ob)
    return ob

def loft(rings, cap=True):
    bm = bmesh.new()
    vr = [[bm.verts.new(p) for p in r] for r in rings]
    n = len(rings[0])
    for a, b in zip(vr, vr[1:]):
        for i in range(n):
            bm.faces.new((a[i], a[(i + 1) % n], b[(i + 1) % n], b[i]))
    if cap:
        bm.faces.new(list(reversed(vr[0])))
        bm.faces.new(vr[-1])
    return bm

def rrect_pts(x0, y0, sx, sy, r, n=10):
    pts = []
    for cx, cy, a0 in ((x0 + sx - r, y0 + r, -90), (x0 + sx - r, y0 + sy - r, 0),
                       (x0 + r, y0 + sy - r, 90), (x0 + r, y0 + r, 180)):
        for i in range(n + 1):
            a = math.radians(a0 + 90 * i / n)
            pts.append((cx + r * math.cos(a), cy + r * math.sin(a)))
    return pts

def circ_pts(r, n=SEG):
    return [(r * math.cos(2 * math.pi * i / n), r * math.sin(2 * math.pi * i / n)) for i in range(n)]

def prism(pts, z0, z1, M=Matrix()):
    bm = loft([[(x, y, z0) for x, y in pts], [(x, y, z1) for x, y in pts]])
    bm.transform(M)
    return bm

def box(x0, y0, z0, sx, sy, sz):
    return prism([(x0, y0), (x0 + sx, y0), (x0 + sx, y0 + sy), (x0, y0 + sy)], z0, z0 + sz)

def cyl(d1, h, M, d2=None):
    d2 = d1 if d2 is None else d2
    c = circ_pts(1)
    bm = loft([[(x * d1 / 2, y * d1 / 2, 0) for x, y in c], [(x * d2 / 2, y * d2 / 2, h) for x, y in c]])
    bm.transform(M)
    return bm

def tube(din, dout, h, M):
    bm = bmesh.new()
    c = circ_pts(1)
    ob_ = [bm.verts.new((x * dout / 2, y * dout / 2, 0)) for x, y in c]
    ot = [bm.verts.new((x * dout / 2, y * dout / 2, h)) for x, y in c]
    ib = [bm.verts.new((x * din / 2, y * din / 2, 0)) for x, y in c]
    it = [bm.verts.new((x * din / 2, y * din / 2, h)) for x, y in c]
    n = len(c)
    for i in range(n):
        j = (i + 1) % n
        bm.faces.new((ob_[i], ob_[j], ot[j], ot[i]))
        bm.faces.new((ib[j], ib[i], it[i], it[j]))
        bm.faces.new((ob_[j], ob_[i], ib[i], ib[j]))
        bm.faces.new((ot[i], ot[j], it[j], it[i]))
    bm.transform(M)
    return bm

T = Matrix.Translation
AX_PY = Matrix.Rotation(-math.pi / 2, 4, 'X')   # helyi z -> +y
AX_NY = Matrix.Rotation(math.pi / 2, 4, 'X')    # helyi z -> -y
AX_PX = Matrix.Rotation(math.pi / 2, 4, 'Y')    # helyi z -> +x
AX_NX = Matrix.Rotation(-math.pi / 2, 4, 'Y')   # helyi z -> -x

def heart_pts(s, n=16):
    # két kör + két érintő egyenes a csúcsig (tiszta, sarokmentes körvonal)
    R, a = s * 0.27, s * 0.2
    yc = math.sqrt(R * R - a * a)           # a két kör metszéspontja (bemélyedés)
    px, py = 0.0, -s * 0.55                 # alsó csúcs
    vx, vy = a - px, 0 - py
    L = math.hypot(vx, vy)
    ang = math.atan2(vy, vx) - math.asin(R / L)
    tl = math.sqrt(L * L - R * R)
    Tx, Ty = px + tl * math.cos(ang), py + tl * math.sin(ang)
    th0 = math.atan2(Ty, Tx - a)
    th1 = math.atan2(yc, -a)
    right = [(a + R * math.cos(th0 + (th1 - th0) * i / n), R * math.sin(th0 + (th1 - th0) * i / n)) for i in range(n + 1)]
    left = [(-x, y) for x, y in reversed(right)][1:]
    pts = [(px, py)] + right + left
    oy = s * 0.15
    return [(x, y + oy) for x, y in pts]

def boolean(base, objs, op):
    tmp = coll("tmp_" + base.name + op)
    for o in objs:
        for uc in o.users_collection:
            uc.objects.unlink(o)
        tmp.objects.link(o)
    m = base.modifiers.new("b", 'BOOLEAN')
    m.operation = op
    m.operand_type = 'COLLECTION'
    m.collection = tmp
    m.solver = 'EXACT'
    bpy.context.view_layer.objects.active = base
    with bpy.context.temp_override(object=base, active_object=base):
        bpy.ops.object.modifier_apply(modifier=m.name)
    for o in list(tmp.objects):
        bpy.data.objects.remove(o, do_unlink=True)
    bpy.data.collections.remove(tmp)

# ============================ HÁZ ============================
c_parts = coll("Alkatreszek")
c_work = coll("munka", hide=True)

ring0 = rrect_pts(-t, -t, W + 2 * t, D + 2 * t, r_out)
ring1 = rrect_pts(-t + top_ch, -t + top_ch, W + 2 * t - 2 * top_ch, D + 2 * t - 2 * top_ch, r_out - top_ch)
shell = to_obj("Haz", loft([[(x, y, -plate_t) for x, y in ring0],
                             [(x, y, H + t - top_ch) for x, y in ring0],
                             [(x, y, H + t) for x, y in ring1]]), c_parts)
boolean(shell, [to_obj("ureg", box(0, 0, -plate_t - 1, W, D, H + plate_t + 1), c_work)], 'DIFFERENCE')

add = []
# legs: front and back wall continue downward, thickened inward under a 45 deg slope (prints without support upside down)
z_top, z_bot = -plate_t, -plate_t - leg_h
for lx in leg_cx:
    for yw, s in ((-t, 1), (D + t, -1)):          # outer face of the wall, inward direction
        prof = [(yw, z_top + 0.5), (yw + s * (t + 0.01), z_top + 0.5), (yw + s * (t + 0.01), z_top),
                (yw + s * (t + leg_in), z_top - leg_in), (yw + s * (t + leg_in), z_bot), (yw, z_bot)]
        if s < 0:
            prof = list(reversed(prof))
        add.append(to_obj("leg", loft([[(lx - leg_w / 2, y, z) for y, z in prof],
                                       [(lx + leg_w / 2, y, z) for y, z in prof]]), c_work))
for i, (px, py) in enumerate(posts):
    add.append(to_obj(f"oszlop{i}", cyl(post_d, post_h, T((px, py, 0))), c_work))
    add.append(to_obj(f"kup{i}", cyl(post_d, post_d, T((px, py, post_h)), d2=0.5), c_work))
for sx in (-1, 1):
    for sz in (-1, 1):
        p = (oled_cx + sx * oled_hole_dx / 2, -0.5, oled_cz + sz * oled_hole_dz / 2)
        add.append(to_obj("tav", cyl(2.6, oled_stack + 0.5, T(p) @ AX_PY), c_work))
        add.append(to_obj("tuske", cyl(oled_peg_d, oled_stack + pcb + 1.7, T(p) @ AX_PY), c_work))
ix0, ix1 = tp_cx - tp_w / 2 - 0.2, tp_cx + tp_w / 2 + 0.2
iy0, iy1 = tp_cy - tp_d / 2 - 0.2, tp_cy + tp_d / 2 + 0.2
fz0, fh = H - tp_frame, tp_frame + 0.5
# zárt érintő-kamra: 4 oldalfal, a kábel csak a +x falon lévő résen jön ki a tető alatt
cw = tp_wall
add.append(to_obj("kamra_e", box(ix0 - cw, iy0 - cw, fz0, ix1 - ix0 + 2 * cw, cw, fh), c_work))
add.append(to_obj("kamra_h", box(ix0 - cw, iy1, fz0, ix1 - ix0 + 2 * cw, cw, fh), c_work))
add.append(to_obj("kamra_b", box(ix0 - cw, iy0 - cw, fz0, cw, iy1 - iy0 + 2 * cw, fh), c_work))
add.append(to_obj("kamra_j", box(ix1, iy0 - cw, fz0, cw, iy1 - iy0 + 2 * cw, fh), c_work))

add.append(to_obj("mic_huvely", tube(mic_d + 0.4, mic_d + 0.4 + 2 * sleeve_wl, sleeve_len + 0.5,
                                      T((mic_x, D + 0.5, mic_z)) @ AX_NY), c_work))


# ESP32 tipping stops on the component side, hanging from the roof (printed with the body, upside down):
# front: touches the free top corner of the board; back: 2.5 mm gap so the EN/BOOT buttons next to the USB stay clear
add.append(to_obj("esp_stop_front", box(esp_px1 + 0.3, esp_y0, esp_z0 + esp_w - 4, W - 2.2 - esp_px1 - 0.3, 5.0, H - esp_z0 - esp_w + 4.5), c_work))
add.append(to_obj("esp_stop_back", box(esp_px1 + 2.5, esp_y1 - 5.0, esp_z0 + esp_w - 4, W - 2.2 - esp_px1 - 2.5, 5.0, H - esp_z0 - esp_w + 4.5), c_work))
boolean(shell, add, 'UNION')

cut = []
wz = oled_cz + win_dz
def rect_ring_y(y, x0, x1, z0, z1):
    return [(x0, y, z0), (x1, y, z0), (x1, y, z1), (x0, y, z1)]
cut.append(to_obj("ablak", loft([
    rect_ring_y(0.5, oled_cx - win_w / 2, oled_cx + win_w / 2, wz - win_h / 2, wz + win_h / 2),
    rect_ring_y(0.0, oled_cx - win_w / 2, oled_cx + win_w / 2, wz - win_h / 2, wz + win_h / 2),
    rect_ring_y(-t - 0.01, oled_cx - win_w / 2 - t, oled_cx + win_w / 2 + t, wz - win_h / 2 - t, wz + win_h / 2 + t),
    rect_ring_y(-t - 1, oled_cx - win_w / 2 - t, oled_cx + win_w / 2 + t, wz - win_h / 2 - t, wz + win_h / 2 + t)]), c_work))
cut.append(to_obj("erinto_zseb", box(ix0, iy0, H - 1, ix1 - ix0, iy1 - iy0, 1 + t - tp_thin), c_work))
# kábelcsatorna a tető alján + rés a kamra +x falán az érintő csatlakozójának
cut.append(to_obj("erinto_csatorna", box(ix1 - 0.01, tp_cy - 4, H - 0.01, dup_len + bend + 1, 8, t - tp_thin + 0.01), c_work))
cut.append(to_obj("erinto_res", box(ix1 - 0.5, tp_cy - 4, H - 3.5, tp_wall + 1, 8, 3.6), c_work))
cut.append(to_obj("usb", box(esp_px1 + 1.6 - usb_h / 2, D - 1, esp_cz - usb_w / 2, usb_h, t + 2, usb_w), c_work))   # USB-C out the back

for i in range(5):
    y = dht_y0 + 8.25 + (i - 2) * 3          # vents in front of the sensor itself
    cut.append(to_obj("dht_res", box(-t - 1, y - 0.8, 2, t + 2, 1.6, dht_hgt - 2), c_work))
for i in range(5):
    y = ir_y + (i - 2) * 3                   # IR grille on the left side, same style as the DHT grille
    cut.append(to_obj("ir_res", box(-t - 1, y - 0.8, ir_z - 5, t + 2, 1.6, 10), c_work))
mic_holes = [(0, 0, 2.0)] + [(2.6 * math.cos(math.radians(a)), 2.6 * math.sin(math.radians(a)), 1.8) for a in range(0, 360, 60)]
for dx, dz, d in mic_holes:
    cut.append(to_obj("mic_lyuk", cyl(d, t + 2, T((mic_x + dx, D - 1, mic_z + dz)) @ AX_PY), c_work))
bz_holes = [(0, 0, 2.2)] + [(3.2 * math.cos(math.radians(a)), 3.2 * math.sin(math.radians(a)), 2.0) for a in range(0, 360, 60)]
for dx, dy, d in bz_holes:
    pass   # buzzer holes are in the base plate now

for side in (-1, 1):   # eyes (square pockets for the black inserts) + square holes for the arm pegs
    ex = oled_cx + side * eye_dx
    cut.append(to_obj("eye", box(ex - eye_w / 2, -t - 1, eye_z0, eye_w, eye_dp + 1, eye_h), c_work))
    hx = -t - 1 if side < 0 else W - 1
    cut.append(to_obj("arm_hole", box(hx, arm_y0 + arm_dy / 2 - (peg + 0.4) / 2, arm_z0 + arm_hz / 2 - (peg + 0.4) / 2,
                                      t + 2, peg + 0.4, peg + 0.4), c_work))
for i in range(6):
    x = W * 0.62 + (i - 2.5) * 3.5
    cut.append(to_obj("hatso_res", box(x - 0.9, D - 1, H - 10, 1.8, t + 2, 8), c_work))
for px, py in posts:
    cut.append(to_obj("csavarlyuk", cyl(screw_d, post_h + 1, T((px, py, -1))), c_work))
boolean(shell, cut, 'DIFFERENCE')

# ============================ ALAPLAP ============================
plate = to_obj("Alaplap", prism(rrect_pts(clr, clr, W - 2 * clr, D - 2 * clr, 1.0), -plate_t, 0), c_parts)   # sits inside the walls
add = [
    to_obj("perem_e1", box(12, clr, -0.5, oled_cx - 18 - 12, lip_w, lip_h + 0.5), c_work),   # gap for the screen pegs
    to_obj("perem_e2", box(oled_cx + 18, clr, -0.5, W - 12 - oled_cx - 18, lip_w, lip_h + 0.5), c_work),
    to_obj("perem_h", box(12, D - clr - lip_w, -0.5, W - 24, lip_w, lip_h + 0.5), c_work),
    to_obj("perem_b", box(clr, 42, -0.5, lip_w, 8, lip_h + 0.5), c_work),
    to_obj("perem_j", box(W - clr - lip_w, 8, -0.5, lip_w, 16, lip_h + 0.5), c_work),
    # ESP32 holder: ridge under the board's bottom edge + a U-clip at the front (antenna) end; the USB plug holds the back
    to_obj("esp_rail", box(esp_px0, esp_y0 + 2, -0.5, pcb, esp_len - 4, esp_z0 + 0.5), c_work),
    # standing rails at both ends on the pin side: the pins start only 8 mm from the ends, so a 5 mm rail fits there
    to_obj("esp_stand_front", box(esp_px0 - 3.2, esp_y0, -0.5, 3.0, 5.0, esp_z0 + esp_w + 0.5), c_work),
    to_obj("esp_stand_back", box(esp_px0 - 3.2, esp_y1 - 4.0, -0.5, 3.0, 4.0, esp_z0 + esp_w + 0.5), c_work),
    to_obj("esp_clip_out", box(esp_px1 + 0.2, esp_y0, -0.5, 2.0, 6, esp_z0 + 3.0), c_work),


    to_obj("dht_hat", box(dht_t + clr, dht_y0 - 1.5, -0.5, 1.5, dht_len + 1.5, dht_hgt - 1.5), c_work),
    to_obj("dht_eleje", box(clr, dht_y0 - 1.5 - clr, -0.5, dht_t + clr, 1.5, 6.5), c_work),
    # kábelelosztó fészek (alacsony keret, ragasztóval/kétoldalú szalaggal is rögzíthető)
    to_obj("eloszto_e", box(spl_x0 - 1.5, spl_y0 - 1.5, -0.5, spl_w + 3, 1.2, 3.5), c_work),
    to_obj("eloszto_h", box(spl_x0 - 1.5, spl_y0 + spl_d + 0.3, -0.5, spl_w + 3, 1.2, 3.5), c_work),
    to_obj("eloszto_b", box(spl_x0 - 1.5, spl_y0 - 1.5, -0.5, 1.2, spl_d + 3, 3.5), c_work),
    to_obj("eloszto_j", box(spl_x0 + spl_w + 0.3, spl_y0 - 1.5, -0.5, 1.2, spl_d + 3, 3.5), c_work),
    # buzzer sleeve: the buzzer sits upside down in it, its blue board on top
    to_obj("bz_huvely", tube(bz_d + 0.4, bz_d + 0.4 + 2 * sleeve_wl, sleeve_len + 0.5, T((bz_x, bz_y, -0.5))), c_work),
]
boolean(plate, add, 'UNION')

cut = []
for px, py in posts:
    cut.append(to_obj("post_clear", cyl(post_d + 1.0, 40, T((px, py, 0))), c_work))   # nothing of the base may reach into a screw post
    cut.append(to_obj("p_lyuk", cyl(3.4, plate_t + 2, T((px, py, -plate_t - 1))), c_work))
    cut.append(to_obj("p_sullyeszt", cyl(6.4, 1.5, T((px, py, -plate_t - 0.01)), d2=3.4), c_work))
for i in range(5):
    y = dht_y0 + 8.25 + (i - 2) * 3          # vents in front of the sensor itself
    cut.append(to_obj("p_dht_res", box(1.0, y - 0.8, -plate_t - 1, dht_t - 2, 1.6, plate_t + 2), c_work))
for dx, dy, d in bz_holes:   # buzzer sounds down, out under the figure (the legs keep it off the table)
    cut.append(to_obj("p_bz_lyuk", cyl(d, plate_t + 2, T((bz_x + dx, bz_y + dy, -plate_t - 1))), c_work))
boolean(plate, cut, 'DIFFERENCE')

# ============================ Plug-in parts: arms + eye inserts (assembled position) ============================
arms, eyes = [], []
pz = arm_z0 + arm_hz / 2 - peg / 2
py = arm_y0 + arm_dy / 2 - peg / 2
for side, name in ((-1, "Arm_L"), (1, "Arm_R")):
    if side < 0:
        a = to_obj(name, box(-t - arm_out, arm_y0, arm_z0, arm_out, arm_dy, arm_hz), c_parts)
        pg = to_obj("peg", box(-t - 0.5, py, pz, peg_len + 0.5, peg, peg), c_work)
    else:
        a = to_obj(name, box(W + t, arm_y0, arm_z0, arm_out, arm_dy, arm_hz), c_parts)
        pg = to_obj("peg", box(W + t - peg_len, py, pz, peg_len + 0.5, peg, peg), c_work)
    boolean(a, [pg], 'UNION')
    a.color = (0.85, 0.47, 0.34, 1)
    arms.append(a)
for side, name in ((-1, "Eye_L"), (1, "Eye_R")):
    ex = oled_cx + side * eye_dx
    e = to_obj(name, box(ex - (eye_w - 0.3) / 2, -t, eye_z0 + 0.15, eye_w - 0.3, eye_dp - 0.05, eye_h - 0.3), c_parts)
    e.color = (0.05, 0.05, 0.05, 1)
    eyes.append(e)

# ============================ Modulok (ellenőrzéshez) ============================
c_dum = coll("Modulok")
def dummy(name, bm, color):
    o = to_obj(name, bm, c_dum)
    o.color = color
    return o
dum = [
    dummy("OLED_panel", box(oled_cx - oled_w / 2, oled_stack, oled_cz - oled_h / 2, oled_w, pcb, oled_h), (0.1, 0.3, 0.9, 1)),
    dummy("OLED_uveg", box(oled_cx - 26.7 / 2, 0.0, oled_cz - 19.3 / 2 + 0.5, 26.7, oled_stack, 19.3), (0.02, 0.02, 0.02, 1)),
    # screen cable: rigid connectors straight back, then it bends UP (free space behind the eyes)
    dummy("OLED_kabel", box(oled_cx - 5, oled_stack + pcb, oled_cz + oled_h / 2 - 3.5, 10, 2.5 + dup_len, 3), (0.4, 0.4, 0.4, 1)),
    dummy("OLED_kabelhajlas", box(oled_cx - 5, oled_stack + pcb + 2.5 + dup_len - 4, oled_cz + oled_h / 2 - 3.5, 10, 4, 3 + bend + 4), (0.4, 0.4, 0.4, 1)),
    dummy("ESP32", box(esp_px0, esp_y0, esp_z0, pcb, esp_len, esp_w), (0.05, 0.4, 0.1, 1)),
    dummy("ESP32_parts", box(esp_px1, esp_y0, esp_z0 + 5, 3.2, esp_len - 8, esp_w - 10), (0.6, 0.6, 0.6, 1)),   # module + chips
    dummy("ESP32_USB", box(esp_px1, esp_y1 - 7.5, esp_cz - 4.5, 3.2, 8.0, 9), (0.8, 0.8, 0.8, 1)),
    dummy("ESP32_kabel1", box(esp_px0 - 2.5 - dup_len - bend, esp_y0 + 9.0, esp_z0 + 0.05, 2.5 + dup_len + bend, 38.1, 2.5), (0.3, 0.3, 0.3, 1)),
    dummy("ESP32_kabel2", box(esp_px0 - 2.5 - dup_len - bend, esp_y0 + 9.0, esp_z0 + esp_w - 2.55, 2.5 + dup_len + bend, 38.1, 2.5), (0.3, 0.3, 0.3, 1)),
    dummy("DHT11_kabel", box(clr + lip_w + 0.2, dht_y0 + dht_len, 3.5, dht_t - lip_w - 0.2, dup_len, dht_hgt - 6), (0.3, 0.3, 0.3, 1)),
    dummy("DHT11_kabelhajlas", box(dht_t + clr, dht_y0 + dht_len + dup_len - 4, 3.5, bend + 2, 4, dht_hgt - 6), (0.3, 0.3, 0.3, 1)),   # bends inward, away from the post
    dummy("TTP223_kabel", box(ix1 + 0.1, tp_cy - 3, H - 2.5, dup_len + bend, 6, 4.2), (0.3, 0.3, 0.3, 1)),
    dummy("Mikrofon_kabel", box(mic_x + 27, D - sleeve_len - 6.5 - pcb - 1, mic_z - 4, dup_len + bend, 3.6, 8), (0.3, 0.3, 0.3, 1)),
    dummy("Csipogo_kabel", box(bz_x - 25.5 - dup_len - bend, bz_y - 4, 8.2 + pcb, dup_len + bend, 8, 3.6), (0.3, 0.3, 0.3, 1)),
    dummy("IR_vevo", cyl(5.0, 6.0, T((0.2, ir_y, ir_z)) @ AX_PX), (0.2, 0.2, 0.2, 1)),
    dummy("IR_panel", box(6.5, ir_y - 7.5, ir_z - 5, pcb, 15, 19), (0.1, 0.5, 0.1, 1)),   # black KY-022 board 19 x 15, standing, pins up
    dummy("IR_kabel", box(6.5 + pcb, ir_y - 4, ir_z + 14, 3, 8, dup_len + bend), (0.3, 0.3, 0.3, 1)),
    dummy("Eloszto", box(spl_x0, spl_y0, 0, spl_w, spl_d, spl_h), (0.9, 0.9, 0.9, 1)),
    dummy("Eloszto_kabel", box(spl_x0, spl_y0, spl_h, spl_w, spl_d, dup_len + bend), (0.3, 0.3, 0.3, 1)),
    dummy("DHT11", box(clr, dht_y0, 0, dht_t, dht_len, dht_hgt), (0.3, 0.7, 1, 1)),
    dummy("TTP223", box(tp_cx - tp_w / 2, tp_cy - tp_d / 2, H + t - tp_thin - pcb, tp_w, tp_d, pcb), (0.9, 0.1, 0.1, 1)),
    dummy("Mikrofon", cyl(mic_d, 6.5, T((mic_x, D - sleeve_len + 0.2, mic_z)) @ AX_NY), (1, 0.55, 0, 1)),
    dummy("Mikrofon_panel", box(mic_x - 8, D - sleeve_len - 6.5 - pcb, mic_z - 7.5, 35, pcb, 15), (1, 0.55, 0, 1)),
    dummy("Csipogo", cyl(bz_d, 8, T((bz_x, bz_y, 0.2))), (1, 0.85, 0, 1)),
    dummy("Csipogo_panel", box(bz_x - 25.5, bz_y - 6.5, 8.2, 32, 13, pcb), (1, 0.85, 0, 1)),   # blue buzzer module 32 x 13, upside down
]
zones = [to_obj("TTP223_zona", box(ix0 - tp_wall - tp_gap, iy0 - tp_wall - tp_gap, fz0 - tp_gap, ix1 - ix0 + 2 * (tp_wall + tp_gap), iy1 - iy0 + 2 * (tp_wall + tp_gap), H - fz0 + tp_gap), c_work)]
shell.color = (0.85, 0.47, 0.34, 1)   # Claude orange
dum += arms + eyes
plate.color = (0.75, 0.75, 0.78, 1)

# ---------- ütközésvizsgálat: minden modult 0.15 mm-rel kisebbre véve ----------
def bvh(o, shrink=0.0):
    bm = bmesh.new()
    bm.from_mesh(o.data)
    if shrink:
        c = sum((v.co for v in bm.verts), Vector()) / len(bm.verts)
        for v in bm.verts:
            d = v.co - c
            v.co = c + Vector([x - math.copysign(min(shrink, abs(x)), x) for x in d])
    tr = BVHTree.FromBMesh(bm)
    bm.free()
    return tr
report = []
solids = {"Haz": bvh(shell), "Alaplap": bvh(plate)}
for o in dum:
    tr = bvh(o, 0.15)
    for n, s in solids.items():
        if tr.overlap(s):
            report.append(f"UTKOZES: {o.name} <-> {n}")
for i, a in enumerate(dum):
    for b in dum[i + 1:]:
        if a.name.split("_")[0] == b.name.split("_")[0]:
            continue
        if bvh(a, 0.15).overlap(bvh(b, 0.15)):
            report.append(f"UTKOZES: {a.name} <-> {b.name}")
for z in zones:
    for o in dum:
        if o.name.split("_")[0] != z.name.split("_")[0] and bvh(z).overlap(bvh(o, 0.15)):
            report.append(f"TUL KOZEL AZ ERINTOHOZ: {o.name}")
    bpy.data.objects.remove(z, do_unlink=True)
for n, o in (("Haz", shell), ("Alaplap", plate)):
    bm = bmesh.new(); bm.from_mesh(o.data)
    nm = sum(1 for e in bm.edges if not e.is_manifold)
    report.append(f"{n}: {len(bm.faces)} lap, nem-manifold el: {nm}")
    bm.free()
if bvh(plate, 0.15).overlap(solids["Haz"]): report.append("UTKOZES: Alaplap <-> Haz")
report.append(f"Outer size (with arms and legs): {W + 2 * t + 2 * arm_out:.1f} x {D + 2 * t:.1f} x {H + t + plate_t + leg_h:.1f} mm")
print("\n".join(report))
with open(os.path.join(OUT, "check.txt"), "w", encoding="utf-8") as f:
    f.write("\n".join(report) + "\n")

# ============================ STL export (nyomtatási helyzetben) ============================
def export(o, path, M):
    tmp = o.copy(); tmp.data = o.data.copy()
    scene.collection.objects.link(tmp)
    tmp.data.transform(M)
    for ob in scene.objects:
        ob.select_set(False)
    tmp.select_set(True)
    bpy.context.view_layer.objects.active = tmp
    bpy.ops.wm.stl_export(filepath=path, export_selected_objects=True, apply_modifiers=True)
    bpy.data.objects.remove(tmp, do_unlink=True)
export(shell, os.path.join(OUT, "ClaudeFigure_1_body.stl"), T((0, 0, H + t)) @ Matrix.Rotation(math.pi, 4, 'X'))
export(plate, os.path.join(OUT, "ClaudeFigure_2_base.stl"), T((0, 0, plate_t)))

def export_group(items, path):
    # each part rotated to lie flat, dropped to the bed, laid out next to each other
    tmps, cursor = [], 0.0
    for o, R in items:
        tmp = o.copy(); tmp.data = o.data.copy()
        scene.collection.objects.link(tmp)
        tmp.data.transform(R)
        xs = [v.co.x for v in tmp.data.vertices]; ys = [v.co.y for v in tmp.data.vertices]; zs = [v.co.z for v in tmp.data.vertices]
        tmp.data.transform(T((cursor - min(xs), -min(ys), -min(zs))))
        cursor += max(xs) - min(xs) + 6
        tmps.append(tmp)
    for ob in scene.objects:
        ob.select_set(False)
    for tmp in tmps:
        tmp.select_set(True)
    bpy.context.view_layer.objects.active = tmps[0]
    bpy.ops.wm.stl_export(filepath=path, export_selected_objects=True, apply_modifiers=True)
    for tmp in tmps:
        bpy.data.objects.remove(tmp, do_unlink=True)
RY = lambda a: Matrix.Rotation(math.radians(a), 4, 'Y')
export_group([(arms[0], RY(-90)), (arms[1], RY(90))], os.path.join(OUT, "ClaudeFigure_3_arms_x2.stl"))
export_group([(e, Matrix.Rotation(math.radians(90), 4, 'X')) for e in eyes], os.path.join(OUT, "ClaudeFigure_4_eyes_black_x2.stl"))

# ============================ Előnézeti képek ============================
if RENDER:
    scene.render.engine = 'BLENDER_WORKBENCH'
    sh = scene.display.shading
    sh.light = 'STUDIO'
    sh.color_type = 'OBJECT'
    sh.show_cavity = True
    sh.show_object_outline = True
    scene.render.resolution_x, scene.render.resolution_y = 1000, 800
    scene.render.film_transparent = False
    scene.world = scene.world or bpy.data.worlds.new("w")
    cam_data = bpy.data.cameras.new("cam")
    cam_data.type = 'ORTHO'
    cam = bpy.data.objects.new("cam", cam_data)
    scene.collection.objects.link(cam)
    scene.camera = cam
    target = Vector((W / 2, D / 2, H / 2))

    def shot(name, direction, scale, show, xray=False):
        for o in scene.objects:
            if o.type == 'MESH':
                o.hide_render = o not in show
        sh.show_xray = xray
        sh.xray_alpha = 0.25
        d = Vector(direction).normalized()
        cam.location = target + d * 300
        cam.rotation_euler = (-d).to_track_quat('-Z', 'Y').to_euler()
        cam_data.ortho_scale = scale
        scene.render.filepath = os.path.join(OUT, name)
        bpy.ops.render.render(write_still=True)

    shot("preview_front.png", (0.8, -1.4, 0.9), 150, [shell, plate] + arms + eyes)
    shot("preview_back.png", (1.2, 1.2, 0.7), 150, [shell, plate] + arms + eyes)
    shot("preview_inside_from_below.png", (0.6, -0.7, -1.4), 150, [shell] + dum)
    shot("preview_base.png", (0.5, -0.9, 1.2), 150, [plate] + [o for o in dum if o.name.startswith(("ESP", "DHT", "Eloszto", "Csipogo"))])
    shot("preview_straight_front.png", (0, -1, 0.05), 150, [shell, plate] + arms + eyes)
    shot("preview_xray.png", (0.9, -1.3, 0.8), 150, [shell, plate] + dum, xray=True)

bpy.ops.wm.save_as_mainfile(filepath=os.path.join(OUT, "ClaudeFigure.blend"))
print("KESZ")
