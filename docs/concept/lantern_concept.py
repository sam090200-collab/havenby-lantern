# Havenby Lantern - concept render of what the device could look like.
# Not hardware: a picture. The screen image is a capture of the software
# running on QNX 8.0.   python3 scene.py <out.png> <width> <samples> [view]
import bpy, math, sys
from mathutils import Vector

out, W, SPP = sys.argv[1], int(sys.argv[2]), int(sys.argv[3])
view = sys.argv[4] if len(sys.argv) > 4 else "hero"

bpy.ops.wm.read_factory_settings(use_empty=True)
scene = bpy.context.scene
scene.render.engine = "CYCLES"
scene.cycles.device = "CPU"
scene.cycles.samples = SPP
scene.cycles.use_adaptive_sampling = True
scene.cycles.adaptive_threshold = 0.02
scene.cycles.use_denoising = True
scene.cycles.max_bounces = 6
scene.render.resolution_x = W
scene.render.resolution_y = W * 9 // 16
scene.render.filepath = out
scene.render.image_settings.file_format = "PNG"
scene.view_settings.view_transform = "Filmic" if "Filmic" in [v.name for v in type(scene.view_settings).bl_rna.properties["view_transform"].enum_items] else "AgX"
scene.view_settings.look = "None"
scene.view_settings.exposure = 0.35

def mat(name, color, rough=0.5, metal=0.0, emit=None, strength=0.0):
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    b = m.node_tree.nodes["Principled BSDF"]
    b.inputs["Base Color"].default_value = (*color, 1)
    b.inputs["Roughness"].default_value = rough
    b.inputs["Metallic"].default_value = metal
    if emit:
        b.inputs["Emission Color"].default_value = (*emit, 1)
        b.inputs["Emission Strength"].default_value = strength
    return m

def box(name, size, loc, m, bevel=0.0, seg=6, rot=(0, 0, 0), parent=None):
    bpy.ops.mesh.primitive_cube_add(size=1, location=loc, rotation=rot)
    o = bpy.context.object
    o.name = name
    o.scale = size
    bpy.ops.object.transform_apply(scale=True)
    if bevel > 0:
        mod = o.modifiers.new("bevel", "BEVEL")
        mod.width = bevel
        mod.segments = seg
        mod.limit_method = "ANGLE"
    o.data.materials.append(m)
    bpy.ops.object.shade_smooth()
    if parent:
        o.parent = parent
    return o

# ---- materials
def wood_mat(name, dark, light, rough):
    m = mat(name, dark, rough)
    nt = m.node_tree
    b = nt.nodes["Principled BSDF"]
    co = nt.nodes.new("ShaderNodeTexCoord")
    mp = nt.nodes.new("ShaderNodeMapping")
    mp.inputs["Scale"].default_value = (2.5, 38.0, 38.0)   # long grain along x
    no = nt.nodes.new("ShaderNodeTexNoise")
    no.inputs["Scale"].default_value = 6.0
    no.inputs["Detail"].default_value = 8.0
    no.inputs["Roughness"].default_value = 0.62
    ramp = nt.nodes.new("ShaderNodeValToRGB")
    ramp.color_ramp.elements[0].position = 0.36
    ramp.color_ramp.elements[0].color = (*dark, 1)
    ramp.color_ramp.elements[1].position = 0.70
    ramp.color_ramp.elements[1].color = (*light, 1)
    nt.links.new(co.outputs["Object"], mp.inputs["Vector"])
    nt.links.new(mp.outputs["Vector"], no.inputs["Vector"])
    nt.links.new(no.outputs["Fac"], ramp.inputs["Fac"])
    nt.links.new(ramp.outputs["Color"], b.inputs["Base Color"])
    return m

wood = wood_mat("walnut", (0.055, 0.028, 0.016), (0.17, 0.09, 0.045), 0.34)
wood2 = wood_mat("grip", (0.16, 0.085, 0.045), (0.34, 0.20, 0.10), 0.45)
body = mat("body", (0.035, 0.03, 0.04), 0.38, 0.6)
glass = mat("bezel", (0.004, 0.004, 0.006), 0.08)
brass = mat("brass", (0.72, 0.50, 0.22), 0.28, 1.0)
wall = mat("wall", (0.045, 0.04, 0.06), 0.9)
cloth = mat("cloth", (0.045, 0.05, 0.075), 0.95)
cup = mat("cup", (0.16, 0.13, 0.11), 0.30)
paper = mat("paper", (0.32, 0.28, 0.22), 0.8)

scr = bpy.data.materials.new("screen")
scr.use_nodes = True
nt = scr.node_tree
bsdf = nt.nodes["Principled BSDF"]
tex = nt.nodes.new("ShaderNodeTexImage")
tex.image = bpy.data.images.load("/home/claude/concept/screen.jpg")
tex.extension = "EXTEND"
bsdf.inputs["Base Color"].default_value = (0, 0, 0, 1)
bsdf.inputs["Roughness"].default_value = 0.12
gam = nt.nodes.new("ShaderNodeGamma")      # keep the screen's night dark, not grey
gam.inputs["Gamma"].default_value = 1.35
nt.links.new(tex.outputs["Color"], gam.inputs["Color"])
nt.links.new(gam.outputs["Color"], bsdf.inputs["Emission Color"])
bsdf.inputs["Emission Strength"].default_value = 5.0

# ---- room: a bedside table against a wall (metres; table top at z = 0)
box("table", (0.62, 0.46, 0.04), (0, 0, -0.02), wood, 0.006)
box("wall", (4, 0.05, 3), (0, 0.30, 1.0), wall)
box("floorshadow", (4, 4, 0.02), (0, 0, -0.75), wall)

# ---- the device, built upright at the origin, then tilted and placed
root = bpy.data.objects.new("device", None)
scene.collection.objects.link(root)
SW, SH = 0.155, 0.093            # 7-inch 5:3 screen, like the 1280x768 UI
BW, BH, BT = SW + 0.022, SH + 0.022, 0.016
box("body", (BW, BT, BH), (0, 0, BH / 2 + 0.018), body, 0.006, 8, parent=root)
box("bezel", (BW - 0.004, 0.0012, BH - 0.004), (0, -BT / 2 - 0.0003, BH / 2 + 0.018), glass, 0.004, 6, parent=root)
# the screen: a plane just proud of the glass, mapped with the capture
bpy.ops.mesh.primitive_plane_add(size=1, location=(0, -BT / 2 - 0.0011, BH / 2 + 0.018), rotation=(math.radians(90), 0, 0))
s = bpy.context.object
s.name = "screen"
s.scale = (SW, SH, 1)
bpy.ops.object.transform_apply(scale=True)
s.data.materials.append(scr)
s.parent = root
# foot: a block of walnut the body stands in
box("foot", (BW + 0.03, 0.062, 0.020), (0, 0.004, 0.010), wood, 0.008, 8, parent=root)
# a brass strip where body meets foot
box("strip", (BW - 0.01, BT + 0.003, 0.0025), (0, 0, 0.0205), brass, 0.001, 3, parent=root)

# the bail handle: a brass wire from one side over the top to the other
curve = bpy.data.curves.new("bail", "CURVE")
curve.dimensions = "3D"
curve.bevel_depth = 0.0022
curve.bevel_resolution = 6
sp = curve.splines.new("POLY")
pts = []
hx, top = BW / 2 + 0.004, BH + 0.018 + 0.046
pivot = BH * 0.62 + 0.018
for i in range(0, 41):
    a = math.pi * i / 40.0
    x = hx * math.cos(a)
    z = pivot + (top - pivot) * math.sin(a) ** 0.75
    pts.append((x, 0.0, z))
sp.points.add(len(pts) - 1)
for p, co in zip(sp.points, pts):
    p.co = (*co, 1)
bail = bpy.data.objects.new("bail", curve)
scene.collection.objects.link(bail)
bail.data.materials.append(brass)
bail.parent = root
for sx in (-1, 1):  # pivots
    bpy.ops.mesh.primitive_cylinder_add(radius=0.005, depth=0.006, location=(sx * (BW / 2 + 0.002), 0, pivot), rotation=(0, math.radians(90), 0))
    c = bpy.context.object
    c.data.materials.append(brass)
    bpy.ops.object.shade_smooth()
    c.parent = root
# wooden grip at the top of the bail
bpy.ops.mesh.primitive_cylinder_add(radius=0.0062, depth=0.058, location=(0, 0, top), rotation=(0, math.radians(90), 0))
g = bpy.context.object
g.data.materials.append(wood2)
bpy.ops.object.shade_smooth()
gb = g.modifiers.new("bevel", "BEVEL"); gb.width = 0.002; gb.segments = 4
g.parent = root

root.rotation_euler = (math.radians(-9), 0, math.radians(14))
root.location = (-0.03, 0.02, 0.0)

# ---- a few quiet things around it
box("book", (0.15, 0.21, 0.022), (0.20, 0.04, 0.011), cloth, 0.003, 4, rot=(0, 0, math.radians(-18)))
box("pages", (0.142, 0.20, 0.016), (0.202, 0.036, 0.011), paper, 0.001, 2, rot=(0, 0, math.radians(-18)))
bpy.ops.mesh.primitive_cylinder_add(radius=0.036, depth=0.082, location=(-0.215, 0.09, 0.041), vertices=64)
c = bpy.context.object
c.data.materials.append(cup)
bpy.ops.object.shade_smooth()
cb = c.modifiers.new("bevel", "BEVEL"); cb.width = 0.004; cb.segments = 5

# ---- light: the screen does most of it; a little cool moonlight from the right
world = bpy.data.worlds.new("night")
world.use_nodes = True
world.node_tree.nodes["Background"].inputs["Color"].default_value = (0.004, 0.005, 0.012, 1)
world.node_tree.nodes["Background"].inputs["Strength"].default_value = 1.0
scene.world = world

def area(name, loc, rot, size, color, power):
    d = bpy.data.lights.new(name, "AREA")
    d.size = size
    d.color = color
    d.energy = power
    o = bpy.data.objects.new(name, d)
    o.location = loc
    o.rotation_euler = rot
    scene.collection.objects.link(o)

area("moon", (0.9, -0.5, 0.9), (math.radians(55), 0, math.radians(60)), 0.8, (0.55, 0.65, 1.0), 5.0)
area("warm", (-0.5, -0.7, 0.5), (math.radians(65), 0, math.radians(-35)), 0.6, (1.0, 0.72, 0.45), 0.9)
area("rim", (0.25, 0.22, 0.45), (math.radians(-60), 0, math.radians(160)), 0.3, (1.0, 0.70, 0.40), 1.6)

# ---- camera
cam_d = bpy.data.cameras.new("cam")
cam = bpy.data.objects.new("cam", cam_d)
scene.collection.objects.link(cam)
scene.camera = cam
target = Vector((-0.02, 0.0, 0.075))
if view == "close":
    target = Vector((-0.04, 0.0, 0.07))
    cam.location = (0.30, -0.44, 0.115)
    cam_d.lens = 58
    cam_d.dof.aperture_fstop = 2.4
else:
    cam.location = (-0.26, -0.52, 0.17)
    cam_d.lens = 52
    cam_d.dof.aperture_fstop = 2.8
d = target - Vector(cam.location)
cam.rotation_euler = d.to_track_quat("-Z", "Y").to_euler()
cam_d.dof.use_dof = True
cam_d.dof.focus_distance = d.length
cam_d.sensor_width = 36

if len(sys.argv) > 5:
    bpy.ops.wm.save_as_mainfile(filepath=sys.argv[5])
bpy.ops.render.render(write_still=True)
