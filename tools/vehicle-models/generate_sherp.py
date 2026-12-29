#!/usr/bin/env python3
"""Build original SHERP-inspired vehicle geometry with Blender 4.3+.
Run: blender -b --python tools/vehicle-models/generate_sherp.py -- --output assets/vehicles/sherp.glb
Optional: --blend editable.blend --fit-blend ergonomic-reference.blend --preview preview-directory
          --entry-blend open-entry.blend --entry-preview preview-directory
No downloaded geometry, logos, textures or dependencies beyond Blender.
"""
import argparse
import math
import sys
from pathlib import Path

import bpy
import bmesh
import numpy as np
from mathutils import Vector, Matrix

P = argparse.ArgumentParser()
P.add_argument("--output", type=Path, required=True)
P.add_argument("--blend", type=Path)
P.add_argument("--fit-blend", type=Path, help="Save a separate editable scene with a seated ergonomic reference; never exported to GLB.")
P.add_argument("--preview", type=Path)
P.add_argument("--entry-blend", type=Path, help="Save a separate editable open-door inspection scene.")
P.add_argument("--entry-preview", type=Path, help="Render closed and fully deployed entrance inspection views.")
args = P.parse_args(sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else [])
bpy.ops.object.select_all(action="SELECT")
bpy.ops.object.delete(use_global=False)
for mat in list(bpy.data.materials):
    bpy.data.materials.remove(mat)
scene = bpy.context.scene
scene.unit_settings.system = "METRIC"
scene.unit_settings.length_unit = "METERS"

# Blender coordinates: X right, -Y forward, Z up. glTF: X right, +Z forward, Y up.
# Cabin layout in metres. Published SHERP Pro drawings establish the
# control arrangement, not exact dimensions. This is a fitted design
# with a simplified adult ergonomic reference (not a measured factory cab).
FRONT_FLOOR_Z = 1.055
SEAT_X = .36
SEAT_ADVANCE = .37
SEAT_RISE = -.05
SEAT_Y = -.58 - SEAT_ADVANCE
SEAT_CUSHION_TOP = 1.29 + SEAT_RISE
# Seated adult hip, knee, ankle, shoulder, eye and foot contact in metres.
# Hip is inside the cushion envelope, not at the rear edge of the pad.
SEAT_HIP = (-SEAT_X, -.875, 1.315)
DRIVER_KNEES = [(-.455,-1.143,1.555),(-.265,-1.143,1.555)]
DRIVER_ANKLES = [(-.46,-1.127,1.115),(-.27,-1.127,1.115)]
DRIVER_HEELS = [(-.46,-1.084,1.071),(-.27,-1.084,1.071)]
DRIVER_TOES = [(-.46,-1.303,1.172),(-.27,-1.303,1.172)]
DRIVER_SHOULDERS = [(-.535,-.865,1.718),(-.185,-.865,1.718)]
DRIVER_LEFT_ELBOW = (-.59,-.71,1.445)
DRIVER_GRIP = (-.588,-1.03,1.56)
DRIVER_RIGHT_ELBOW = (-.107,-.69,1.48)
DRIVER_GEAR_HAND = (-.15,-.654-SEAT_ADVANCE,1.515+SEAT_RISE)
DRIVER_HEAD = (-SEAT_X,-.905,1.865)
COCKPIT_EYE = (-SEAT_X,-.98,1.87)
# The Render cockpit camera uses the corresponding GLB +Z offset.
def distance(a,b):
    return math.dist(a,b)
def front_headliner_z(y):
    return 2.102 + (.302 / 1.01) * (y + 1.29)
# Simple segment-length and packaging checks; visualization below uses
# the very same landmarks. These are not engineering certification.
for knee,ankle in zip(DRIVER_KNEES,DRIVER_ANKLES):
    hip=(knee[0],SEAT_HIP[1],SEAT_HIP[2])
    assert .35 < distance(hip,knee) < .46
    assert .35 < distance(knee,ankle) < .46
assert .27 < distance(DRIVER_SHOULDERS[0],DRIVER_LEFT_ELBOW) < .36
assert .32 < distance(DRIVER_LEFT_ELBOW,DRIVER_GRIP) < .43
assert .26 < distance(DRIVER_SHOULDERS[1],DRIVER_RIGHT_ELBOW) < .36
assert .30 < distance(DRIVER_RIGHT_ELBOW,DRIVER_GEAR_HAND) < .40
assert .60 < COCKPIT_EYE[2] - SEAT_CUSHION_TOP < .80
# Short low-mounted cushion leaves the knees raised above the hips
# while still keeping the feet on the unchanged pedal/footwell plane.
assert .16 < SEAT_CUSHION_TOP - FRONT_FLOOR_Z < .22
assert front_headliner_z(DRIVER_HEAD[1]-.10) - (DRIVER_HEAD[2]+.12) > .07
# Knee front surface remains behind the compact low switch console.
assert DRIVER_KNEES[0][1]-.072 > -1.23
assert .04 < SEAT_HIP[1] - COCKPIT_EYE[1] < .14
assert SEAT_Y-.225 < COCKPIT_EYE[1] < SEAT_Y+.225
# The rear side shell and lining share aperture definitions. Openings
# are physical holes, not black rectangles or glass over opaque walls.
REAR_WINDOW_BOTTOM = 1.79
REAR_WINDOWS = [(-.20,.57),(.65,1.44)]
REAR_STATIONS = [-.30,-.20,.57,.65,1.0,1.44,1.53]
def rear_shoulder_z(y):
    if y <= 1.0:
        return 2.24 + (y+.30)*(.08/1.30)
    return 2.32 - (y-1.0)*(.10/.53)
def rear_window_top(y):
    return rear_shoulder_z(y)-.063
def rear_window_outline(lo,hi,inset=0):
    a,b=lo+inset,hi-inset
    kink=[1.0] if a < 1.0 < b else []
    return [(a,REAR_WINDOW_BOTTOM+inset),(b,REAR_WINDOW_BOTTOM+inset)]+[
        (y,rear_window_top(y)-inset) for y in [b]+kink+[a]]
def rear_side_bands():
    yield [(-.30,1.65),(1.53,1.65),(1.53,REAR_WINDOW_BOTTOM),(-.30,REAR_WINDOW_BOTTOM)]
    for a,b in zip(REAR_STATIONS,REAR_STATIONS[1:]):
        yield [(a,rear_window_top(a)),(b,rear_window_top(b)),(b,rear_shoulder_z(b)),(a,rear_shoulder_z(a))]
    for a,b in [(-.30,-.20),(.57,.65),(1.44,1.53)]:
        yield [(a,REAR_WINDOW_BOTTOM),(b,REAR_WINDOW_BOTTOM),(b,rear_window_top(b)),(a,rear_window_top(a))]
# Use an original utilitarian expedition colour scheme, no manufacturer's livery.
def rgb(hexcode):
    h = hexcode.strip("#")
    def linear(c):
        return c / 12.92 if c <= .04045 else ((c + .055) / 1.055) ** 2.4
    return tuple(linear(int(h[i:i+2],16)/255) for i in [0,2,4])

def material(name, color, metallic=0, rough=.5, variation=0, alpha=1):
    m = bpy.data.materials.new(name)
    m.diffuse_color = (*rgb(color), alpha)
    m.use_nodes = True
    nodes = m.node_tree.nodes
    bs = nodes.get("Principled BSDF")
    bs.inputs["Base Color"].default_value = (*rgb(color), 1)
    bs.inputs["Metallic"].default_value = metallic
    bs.inputs["Roughness"].default_value = rough
    bs.inputs["Alpha"].default_value = alpha
    if alpha < 1:
        m.surface_render_method = "DITHERED"
    if variation:
        # Tileable, lightly mottled physically based base colour. Image is packed
        # and subsequently embedded by the binary glTF exporter.
        n = 256
        rng = np.random.default_rng(sum(ord(c) for c in name))
        xx, yy = np.meshgrid(np.arange(n)*2*math.pi/n,np.arange(n)*2*math.pi/n)
        t = .42*np.sin(3*xx+2*yy+.8*np.sin(4*yy))+.21*np.sin(7*xx-5*yy)+.11*np.sin(15*xx+17*yy)
        t += .23*rng.standard_normal((n,n))
        # Image pixels use linear values; the export image stores sRGB.
        base = np.array(rgb(color))
        pixels = np.ones((n,n,4), np.float32)
        pixels[:,:,:3] = np.clip(base[None,None,:]*(1+variation*t[:,:,None]),0,1)
        # Fill an sRGB byte image via scene-linear pixel API.
        im = bpy.data.images.new(name+" - albedo", width=n, height=n, alpha=False)
        im.pixels.foreach_set(pixels.ravel())
        im.pack()
        tex = nodes.new("ShaderNodeTexImage")
        tex.image = im
        m.node_tree.links.new(tex.outputs["Color"],bs.inputs["Base Color"])
    return m

paint = material("Expedition ochre - painted aluminium","B88C4B",.34,.49,.09)
paint_dark = material("Lower ochre panels","8E6539",.30,.56,.14)
black = material("Charcoal powder-coated steel","32383A",.47,.56,.14)
hullmat = material("Protective hull coating","25292A",.17,.73,.19)
trim = material("Rubber seals and black trim","181C1D",0,.76)
rubber = material("Tire carcass - rubber","353738",0,.83,.25)
treadmat = material("Paddle-lug rubber","383B3A",0,.80,.28)
steel = material("Brushed grey steel","9AA0A0",.78,.41,.13)
hubmat = material("Wheel centre - coated steel","373B3C",.52,.52,.16)
glass = material("Clear laminated glazing","DCE9EB",0,.14,0,.085)
seatmat = material("Dark grey seat upholstery","40484B",0,.88,.13)
dashmat = material("Dashboard","343B3E",0,.65)
lining = material("Insulated cabin lining","747B78",0,.88,.12)
gripmat = material("Control grip rubber","24282A",0,.8)
dialmat = material("Instrument face","202729",0,.7)
markmat = material("Instrument markings","E5E9DF",0,.55)
beltmat = material("Seat belt webbing","3C4141",0,.92)
white = material("Headlight optics","DDE5E6",.28,.2)
red = material("Tail light lenses","AB201A",.2,.25)
amber = material("Amber side markers","D48B24",.18,.27)
accent = material("Safety accent","E7AD43",.1,.42)
# Each assembly is joined into one mesh; static pieces are still editable
# via separate assemblies, materials and reproducible geometry below.
def active(o):
    bpy.ops.object.select_all(action="DESELECT")
    o.select_set(True)
    bpy.context.view_layer.objects.active = o

def bevel(o, width=.015, segments=1):
    if width:
        mod=o.modifiers.new("Edge radii","BEVEL")
        mod.width=width
        mod.segments=segments
        mod.limit_method="ANGLE"
        mod.angle_limit=.3
        mod.harden_normals=True
        active(o)
        bpy.ops.object.modifier_apply(modifier=mod.name)
        mod=o.modifiers.new("Weighted normals","WEIGHTED_NORMAL")
        mod.keep_sharp=True
        bpy.ops.object.modifier_apply(modifier=mod.name)
    return o

def assign(o, m):
    o.data.materials.append(m)
    return o

def mesh(name, verts, faces, mat, smooth=False, uv_fn=None, radius=0):
    data = bpy.data.meshes.new(name)
    data.from_pydata(verts,[],faces)
    data.update()
    # Ensure coherent outward normals on closed meshes.
    bm=bmesh.new(); bm.from_mesh(data); bmesh.ops.recalc_face_normals(bm,faces=list(bm.faces)); bm.to_mesh(data); bm.free()
    o=bpy.data.objects.new(name,data); scene.collection.objects.link(o)
    assign(o,mat)
    uv=data.uv_layers.new(name="UVMap")
    for p in data.polygons:
        p.use_smooth=smooth
        n=p.normal
        axis=max(range(3),key=lambda j:abs(n[j]))
        for li in p.loop_indices:
            v=data.vertices[data.loops[li].vertex_index].co
            if uv_fn: uv.data[li].uv=uv_fn(v)
            else:
                axes=[i for i in range(3) if i!=axis]
                uv.data[li].uv=(v[axes[0]]*.7,v[axes[1]]*.7)
    return bevel(o,radius) if radius else o

def cube(name, p, dims, mat, edge=.012, rotation=None):
    bpy.ops.mesh.primitive_cube_add(size=1,location=p)
    o=bpy.context.object; o.name=name; o.dimensions=dims
    if rotation: o.rotation_euler=rotation
    bpy.ops.object.transform_apply(location=False,rotation=False,scale=True)
    assign(o,mat)
    return bevel(o,edge)

def cylinder(name,p,r,length,mat,axis=(0,0,1),segments=24,edge=.005):
    bpy.ops.mesh.primitive_cylinder_add(vertices=segments,radius=r,depth=length,location=p)
    o=bpy.context.object;o.name=name
    o.rotation_euler=Vector(axis).to_track_quat("Z","Y").to_euler()
    assign(o,mat)
    for face in o.data.polygons: face.use_smooth=len(face.vertices)==4
    return bevel(o,edge)

def tube(name, a,b,r,mat,segments=12):
    a,b=Vector(a),Vector(b)
    return cylinder(name,(a+b)*.5,r,(b-a).length,mat,b-a,segments,.002)

def joint(name,p,r,mat):
    bpy.ops.mesh.primitive_uv_sphere_add(segments=12,ring_count=6,radius=r,location=p)
    o=bpy.context.object;o.name=name;assign(o,mat)
    for face in o.data.polygons:face.use_smooth=True
    return o

def polyline(name, pts,r,mat):
    out=[]
    for a,b in zip(pts,pts[1:]):out.append(tube(name,a,b,r,mat))
    for p in pts[1:-1]:out.append(joint(name+" joint",p,r,mat))
    return out

def plate(name, pts, normal, thick, mat, edge=.005):
    # Planar polygon with constant thickness; no zero-thickness surfaces.
    norm=Vector(normal).normalized()
    verts=[Vector(p)-norm*thick/2 for p in pts]+[Vector(p)+norm*thick/2 for p in pts]
    n=len(pts)
    faces=[tuple(range(n-1,-1,-1)),tuple(range(n,2*n))]
    faces += [(i,(i+1)%n,(i+1)%n+n,i+n) for i in range(n)]
    return mesh(name,verts,faces,mat,radius=edge)

def join(name,objects,pivot=(0,0,0)):
    bpy.ops.object.select_all(action="DESELECT")
    for o in objects:o.select_set(True)
    bpy.context.view_layer.objects.active=objects[0]
    bpy.ops.object.join()
    o=bpy.context.object;o.name=name
    scene.cursor.location=pivot
    bpy.ops.object.origin_set(type="ORIGIN_CURSOR")
    bpy.ops.object.transform_apply(location=False,rotation=True,scale=True)
    return o

def snapshot():
    return set(bpy.data.objects)
def assembly(name,before,pivot=(0,0,0)):
    return join(name,sorted(set(bpy.data.objects)-before,key=lambda o:o.name),pivot)
def loft(name,sections,mat,open_top=False):
    # Sections along longitudinal axis: (y, bottom halfwidth, bottom z,
    # shoulder halfwidth, shoulder z, top halfwidth, top z)
    vs=[]
    for y,xb,zb,xs,zs,xt,zt in sections:
        vs.extend([(-xb,y,zb),(xb,y,zb),(xs,y,zs),(xt,y,zt),(-xt,y,zt),(-xs,y,zs)])
    f=[]
    if open_top:
        # Keep the outer side profile, but cut the front bulkhead down
        # to the entry sill: the front hatch must not conceal a solid hull.
        y,xb,zb,xs,zs,xt,zt=sections[0]
        i=len(vs)
        vs.extend([(xt,y,1.12),(-xt,y,1.12)])
        f.append((0,5,i+1,i,2,1))
        f.extend([(5,4,i+1),(2,i,3)])
    else:
        f.append(tuple(range(5,-1,-1)))
    for j in range(len(sections)-1):
        for i in range(6):
            if open_top and i==3: continue
            f.append((j*6+i,j*6+(i+1)%6,(j+1)*6+(i+1)%6,(j+1)*6+i))
    f.append(tuple(range(len(sections)*6-6,len(sections)*6)))
    return mesh(name,vs,f,mat,radius=.022)

# Watertight central hull, with tyres riding either side. Narrow below the mudguards.
before=snapshot()
loft("Central lower hull",[
    (-1.57,.48,.70,.61,1.02,.64,1.59),
    (-1.26,.49,.57,.61,.90,.64,1.63),
    (1.29,.49,.57,.61,.87,.64,1.63),
    (1.61,.48,.74,.61,1.04,.64,1.60)],hullmat,open_top=True)
cube("Underfloor skid plate",(0,.05,.577),(.85,2.44,.075),black,.02)
for side in [-1,1]:
    cube("Longitudinal frame beam",(side*.47,0,.75),(.10,2.55,.18),black,.025)
for y in [-.90,.90]:
    cylinder("Axle",(0,y,.80),.115,1.53,black,(1,0,0),24,.018)
    cube("Differential housing",(0,y,.80),(.32,.33,.31),black,.05)
# Front footwell and rear passenger/cargo aisle. Keep the floor inside
# the central lower hull; do not lower or alter the exterior chassis.
cube("Front footwell floor",(0,-.84,1.02),(1.22,1.34,.070),black,.014)
cube("Rear cargo floor",(0,.765,1.275),(1.22,1.56,.07),black,.016)
cube("Front to rear floor riser",(0,-.015,1.18),(1.22,.065,.25),hullmat,.008)
for side in [-1,1]:
    cube("Footwell inner wall",(side*.62,-.80,1.32),(.045,1.25,.58),lining,.012)
    cube("Rear lower inner wall",(side*.62,.765,1.45),(.045,1.56,.27),lining,.012)
# Mudguards: profiled plate drops into a step in the gap between the wheels.
for side in [-1,1]:
    profile=[(-1.65,1.58),(-1.42,1.72),(-.42,1.72),(-.25,1.49),
             (.23,1.49),(.41,1.72),(1.42,1.72),(1.65,1.59)]
    for (ya,za),(yb,zb) in zip(profile,profile[1:]):
        pts=[(side*.70,ya,za),(side*1.14,ya,za),(side*1.14,yb,zb),(side*.70,yb,zb)]
        plate("Formed mudguard",pts,(0,0,1),.027,black,.009)
        tube("Mudguard hem",(side*1.14,ya,za),(side*1.14,yb,zb),.012,steel)
    cube("Recessed boarding step",(side*.97,0,1.505),(.28,.39,.046),hullmat)
    for y in np.linspace(-.15,.15,5):
        cube("Step anti-slip ribs",(side*.97,float(y),1.532),(.235,.012,.013),steel,.003)
assembly("chassis",before)

# Cabin shell: separately modelled panels rather than a solid block.
# Base side x=.70; vertical cabin side x=.765. Roof is chamfered to .65.
before=snapshot()
for side in [-1,1]:
    x=side*.755
    def sideplate(name,yz,mat=paint,xx=x,thick=.032,edge=.004):
        return plate(name,[(xx,y,z) for y,z in yz],(side,0,0),thick,mat,edge)
    # Front side window aperture, lower sill, pillars, tall rear equipment wall.
    # Retain the outline and roof; thin the framing and reveal the full
    # height of the trapezoidal side glass rather than a narrow slit.
    outer=[(-1.415,1.68),(-.325,1.68),(-.325,2.208),(-1.302,2.069)]
    inner=[(-1.39,1.698),(-.344,1.698),(-.344,2.185),(-1.284,2.048)]
    sideplate("Front lower side panel",[(-1.46,1.65),(-.30,1.65),(-.30,1.68),(-1.415,1.68)])
    sideplate("Front A-pillar",[(-1.46,1.65),(-1.33,2.09),outer[3],outer[0]],black)
    sideplate("Window header",[(-1.33,2.09),(-.30,2.24),outer[2],outer[3]])
    sideplate("Rear cab pillar",[outer[1],(-.30,1.65),(-.30,2.24),outer[2]],paint_dark)
    for band in rear_side_bands():
        sideplate("Rear passenger side shell",band)
    for lo,hi in REAR_WINDOWS:
        aperture=rear_window_outline(lo,hi)
        clear=rear_window_outline(lo,hi,.022)
        for i in range(len(aperture)):
            j=(i+1)%len(aperture)
            sideplate("Rear window outer rubber gasket",[aperture[i],aperture[j],clear[j],clear[i]],trim,side*.777,.017,.001)
            sideplate("Rear window inner rubber gasket",[aperture[i],aperture[j],clear[j],clear[i]],trim,side*.718,.012,.001)
            # Bridge the wall thickness with a black jamb; no open seam
            # around the pane. Normal is perpendicular to the window edge.
            ya,za=clear[i];yb,zb=clear[j]
            plate("Rear window reveal",[(side*.718,ya,za),(side*.777,ya,za),
                (side*.777,yb,zb),(side*.718,yb,zb)],(0,-(zb-za),yb-ya),.008,trim,.001)
        sideplate("Rear passenger glazing",clear,glass,side*.782,.004,.001)
    shoulder=[(-1.33,2.09),(-.30,2.24),(1.0,2.32),(1.53,2.22)]
    crown=[(-1.31,2.13),(-.28,2.44),(1.0,2.44),(1.53,2.38)]
    for (ya,za),(yb,zb),(yc,zc),(yd,zd) in zip(shoulder,shoulder[1:],crown[1:],crown):
        plate("Upper chamfer",[(side*.755,ya,za),(side*.755,yb,zb),(side*.64,yc,zc),(side*.64,yd,zd)],
              (side,0,1),.038,paint,.006)
    for i in range(4):
        j=(i+1)%4
        sideplate("Side glass gasket",[outer[i],outer[j],inner[j],inner[i]],trim,side*.777,.016,.001)
    # Thin sliding divider, not a second structural pillar.
    sideplate("Sliding side window forward",[inner[0],(-.865,1.698),(-.865,2.109),inner[3]],glass,side*.782,.004,.001)
    sideplate("Sliding side window aft",[(-.853,1.698),inner[1],inner[2],(-.853,2.111)],glass,side*.782,.004,.001)
    sideplate("Sliding window vertical divider",[(-.865,1.698),(-.853,1.698),(-.853,2.111),(-.865,2.109)],trim,side*.785,.014,.001)
    # Keep the stripes and compact service ventilation below the
    # actual glass apertures, rather than covering the passenger view.
    sideplate("Dark panel stripe",[(.03,1.68),(1.45,1.68),(1.45,1.735),(.03,1.735)],black,side*.778,.008,.002)
    sideplate("Safety marker stripe",[(.13,1.747),(.52,1.747),(.45,1.769),(.08,1.769)],accent,side*.782,.006,.001)
    sideplate("Service access cover",[(.96,1.672),(1.40,1.672),(1.40,1.775),(.96,1.775)],paint_dark,side*.778,.016)
    for z in [1.700,1.722,1.744]:
        cube("Vent slot",(side*.794,1.18,z),(.012,.33,.009),black,.003)
    for y,z in [(-.30,1.70),(-.26,2.18),(.61,1.73),(.61,2.20),(1.49,1.70),(1.49,2.15)]:
        cylinder("Panel fastener",(side*.795,y,z),.010,.007,steel,(side,0,0),8,.001)
    # Marker/bracket under side windows.
    cube("Side marker backing",(side*.778,-.55,1.71),(.048,.15,.07),black,.011)
    cube("Side amber marker",(side*.807,-.55,1.71),(.017,.117,.037),amber,.008)
plate("Front roof slope",[(-.64,-1.31,2.13),(.64,-1.31,2.13),(.64,-.28,2.44),(-.64,-.28,2.44)],(0,-.32,.94),.045,paint,.012)
plate("Main roof",[(-.64,-.28,2.44),(.64,-.28,2.44),(.64,1.0,2.44),(-.64,1.0,2.44)],(0,0,1),.045,paint,.012)
plate("Tail roof slope",[(-.64,1.0,2.44),(.64,1.0,2.44),(.64,1.53,2.38),(-.64,1.53,2.38)],(0,.1,1),.045,paint,.012)
# Broad, flat front-facing door mount; tail pillars and thresholds.
def fy(z):return -1.64+.31*(z-1.0)
front_normal=Vector((0,-1,.31)).normalized()
def frontplate(name,xz,mat,offset=0,thick=.025,edge=.006):
    return plate(name,[(x,fy(z)-offset,z) for x,z in xz],front_normal,thick,mat,edge)
# Front entrance rig: fixed lamp cheeks; a drop-down hatch below a
# top-hinged full-width windshield. Positive Blender local X rotation
# lowers the hatch, negative X lifts the windshield. glTF uses the same
# local X hinge axis (right), so these signed angles carry across.
ENTRY_LEFT, ENTRY_RIGHT = -.305, .405
ENTRY_X = (ENTRY_LEFT+ENTRY_RIGHT)*.5
ENTRY_Z0, ENTRY_Z1 = 1.105, 1.555
LOWER_PIVOT = (0,fy(1.10)-.065,1.10)
UPPER_PIVOT = (0,fy(2.104)-.042,2.104)
LOWER_OPEN_DEG = 145.0
UPPER_OPEN_DEG = -88.0
LADDER_OPEN_DEG = 215.0  # unfold over the open hatch, never through it
EXTENSION_OPEN_DEG = 180.0
LADDER_PIVOT = (ENTRY_X,fy(1.505)+.083,1.505)
LADDER_DIRECTION = Vector((0,-.31,-1)).normalized()
LADDER_LENGTH = .305
EXTENSION_LENGTH = .295
# Nest the two sections in depth and width when stowed.
LADDER_INNER_NORMAL = Vector((0,1,-.31)).normalized()
EXTENSION_PIVOT = Vector(LADDER_PIVOT)+LADDER_DIRECTION*LADDER_LENGTH+LADDER_INNER_NORMAL*.058
STRUT_MOUNTS = {}
for side in [-1,1]:
    x0=side*.64;x1=side*.75
    frontplate("Front outer pillar",[(x0,.99),(x1,.99),(side*.69,2.09),(x0,2.09)],black)
    plate("Rear corner pillar",[(side*.64,1.57,1.04),(side*.75,1.57,1.04),(side*.75,1.57,2.24),(side*.64,1.57,2.36)],(0,1,0),.04,black,.008)
frontplate("Upper front door frame",[(-.69,2.104),(.69,2.104),(.65,2.132),(-.65,2.132)],paint_dark)
frontplate("Lower front sill",[(-.66,.96),(.66,.96),(.66,1.105),(-.66,1.105)],black)
# The outer door seam is a real aperture. Headlights, lamp housings and
# fixed hinge barrels remain on the stationary front bulkhead.
for a,b in [(-.64,ENTRY_LEFT),(ENTRY_RIGHT,.64)]:
    frontplate("Fixed front lamp cheek",[(a,1.075),(b,1.075),(b,ENTRY_Z1),(a,ENTRY_Z1)],paint_dark,.028,.045,.009)
for side in [-1,1]:
    x=side*.51;z=1.44
    cube("Fixed headlamp housing",(x,fy(z)-.055,z),(.181,.075,.125),black,.015,(-math.atan(.31),0,0))
    cube("Fixed headlamp clear lens",(x,fy(z)-.101,z),(.148,.025,.089),white,.009,(-math.atan(.31),0,0))
    for off in [-.042,0,.042]:
        cube("Headlamp lens divider",(x+off,fy(z)-.117,z),(.005,.008,.077),steel,.001,(-math.atan(.31),0,0))
# Fixed vertical seal lands and latch receivers. No opaque panel in the
# doorway beyond the structural sill; the driver switch console is left
# of this slightly right-offset entrance.
for x in [ENTRY_LEFT-.009,ENTRY_RIGHT+.009]:
    frontplate("Hatch seal land",[(x-.013,ENTRY_Z0),(x+.013,ENTRY_Z0),(x+.013,ENTRY_Z1),(x-.013,ENTRY_Z1)],trim,-.011,.020,.002)
    cube("Hatch latch receiver",(x,fy(1.505)+.029,1.505),(.035,.035,.038),steel,.005)
# Fixed lower hinge barrels and upper hinge pins are coaxial with moving leaves.
for x in [ENTRY_X-.225,ENTRY_X+.225]:
    cube("Fixed lower hinge leaf",(x,LOWER_PIVOT[1]+.027,LOWER_PIVOT[2]-.028),(.105,.058,.06),steel,.005)
    for dx in [-.043,.043]:
        cylinder("Fixed lower hinge knuckle",(x+dx,LOWER_PIVOT[1],LOWER_PIVOT[2]),.019,.032,steel,(1,0,0),16,.003)
    cylinder("Lower hinge pin",(x,LOWER_PIVOT[1],LOWER_PIVOT[2]),.011,.126,black,(1,0,0),16,.002)
for x in [-.43,.43]:
    cube("Fixed upper hinge leaf",(x,UPPER_PIVOT[1]+.023,UPPER_PIVOT[2]+.023),(.11,.055,.039),steel,.004)
    for dx in [-.041,.041]:
        cylinder("Fixed upper hinge knuckle",(x+dx,UPPER_PIVOT[1],UPPER_PIVOT[2]),.014,.028,steel,(1,0,0),16,.002)
    cylinder("Upper hinge pin",(x,UPPER_PIVOT[1],UPPER_PIVOT[2]),.009,.12,black,(1,0,0),16,.002)
# Two fixed boarding grips on the outer posts, accessible as the player
# climbs. Keep the existing cabin controls and side glass unobstructed.
for x in [-.687,.687]:
    polyline("Front boarding grab handle",[(x,fy(1.63)-.006,1.63),(x,fy(1.63)-.068,1.63),
      (x,fy(1.89)-.068,1.89),(x,fy(1.89)-.006,1.89)],.012,gripmat)
cube("Rear lower fixed fascia",(0,1.59,1.185),(1.34,.075,.22),paint_dark,.009)
cube("Rear threshold",(0,1.59,1.285),(1.34,.10,.045),black,.005)
cube("Rear header",(0,1.57,2.30),(1.35,.075,.14),paint)
assembly("cabin_shell",before)

# Lower door: pressed metal panel, structural edge flanges, a plain
# brushed-metal foot platform, latch hardware and folding ladder mounts.
before=snapshot()
x0,x1=ENTRY_LEFT+.010,ENTRY_RIGHT-.010
z0,z1=ENTRY_Z0+.006,ENTRY_Z1-.006
frontplate("Lower access hatch outer skin",[(x0,z0),(x1,z0),(x1,z1),(x0,z1)],paint_dark,.028,.035,.007)
frontplate("Inset hatch panel",[(x0+.055,z0+.055),(x1-.055,z0+.055),(x1-.055,z1-.055),(x0+.055,z1-.055)],paint,.050,.016,.006)
frontplate("Inner hatch standing surface",[(x0+.018,z0+.020),(x1-.018,z0+.020),(x1-.018,z1-.020),(x0+.018,z1-.020)],steel,-.016,.028,.004)
# Four metal edge channels, with a continuous rubber seal on their
# rear face. Keep the standing surface flat rather than a row of blocks.
for a,b in [(x0,x0+.027),(x1-.027,x1)]:
    frontplate("Hatch edge reinforcement",[(a,z0),(b,z0),(b,z1),(a,z1)],black,-.029,.026,.004)
for a,b in [(z0,z0+.025),(z1-.025,z1)]:
    frontplate("Hatch edge reinforcement",[(x0,a),(x1,a),(x1,b),(x0,b)],black,-.029,.026,.004)
for a,b in [(x0,x0+.013),(x1-.013,x1)]:
    frontplate("Hatch rubber gasket",[(a,z0),(b,z0),(b,z1),(a,z1)],trim,-.050,.013,.002)
frontplate("Hatch lower rubber gasket",[(x0,z0),(x1,z0),(x1,z0+.015),(x0,z0+.015)],trim,-.050,.013,.002)
frontplate("Hatch upper rubber gasket",[(x0,z1-.015),(x1,z1-.015),(x1,z1),(x0,z1)],trim,-.050,.013,.002)
# Flush external pull handle and interior latch release tied to the door.
cube("Recessed exterior handle bezel",(ENTRY_X,fy(1.43)-.062,1.43),(.155,.020,.055),black,.009)
tube("External hatch pull grip",(ENTRY_X-.061,fy(1.43)-.078,1.43),(ENTRY_X+.061,fy(1.43)-.078,1.43),.010,gripmat,16)
polyline("Inner hatch release grip",[(ENTRY_X-.064,fy(1.47)+.043,1.47),(ENTRY_X-.064,fy(1.47)+.078,1.47),
          (ENTRY_X+.064,fy(1.47)+.078,1.47),(ENTRY_X+.064,fy(1.47)+.043,1.47)],.010,gripmat)
for x in [x0+.025,x1-.025]:
    cube("Moving hatch latch tongue",(x,fy(1.505)+.044,1.505),(.042,.035,.025),steel,.004)
    for z in [z0+.050,z1-.05]:
        cylinder("Hatch panel rivet",(x,fy(z)+.039,z),.006,.005,steel,(0,1,-.31),12,.001)
for x in [ENTRY_X-.225,ENTRY_X+.225]:
    cylinder("Moving lower hinge knuckle",(x,LOWER_PIVOT[1],LOWER_PIVOT[2]),.019,.052,steel,(1,0,0),16,.003)
    # Leaf bridge: hinge outside, attached rigidly to panel bottom.
    polyline("Lower door hinge leaf",[(x,LOWER_PIVOT[1],LOWER_PIVOT[2]),(x,fy(z0)-.025,z0+.017),
        (x,fy(z0+.053)-.030,z0+.053)],.014,steel)
for side in [-1,1]:
    x=ENTRY_X+side*.238
    cube("Ladder anchor bracket",(x,LADDER_PIVOT[1]-.018,LADDER_PIVOT[2]),(.072,.050,.066),black,.006)
    cylinder("Ladder anchor pin",(x,LADDER_PIVOT[1],LADDER_PIVOT[2]),.015,.065,steel,(1,0,0),16,.002)
lower=assembly("door_front_lower",before,LOWER_PIVOT)
lower["open_angle_deg"]=LOWER_OPEN_DEG

# Foldable two-section ladder. The nested sections stow flat on the
# inner hatch; a rung near each section's tip becomes a usable steel
# step when deployed. Each section is its own rigid hinge-centred mesh.
def oriented_bar(name,a,b,width,depth,mat):
    a,b=Vector(a),Vector(b)
    d=b-a
    o=cube(name,(a+b)*.5,(width,depth,d.length),mat,.004)
    o.rotation_euler=d.to_track_quat("Z","Y").to_euler()
    return o
def ladder_point(origin,distance,dx=0,direction=LADDER_DIRECTION):
    return Vector(origin)+direction*distance+Vector((dx,0,0))
before=snapshot()
for side in [-1,1]:
    dx=side*.238
    oriented_bar("Upper ladder rail",ladder_point(LADDER_PIVOT,.012,dx),ladder_point(LADDER_PIVOT,LADDER_LENGTH,dx),.033,.030,steel)
    oriented_bar("Extension offset hinge cheek",ladder_point(LADDER_PIVOT,LADDER_LENGTH,dx),
                 ladder_point(EXTENSION_PIVOT,0,dx),.033,.028,steel)
    cylinder("Main ladder hinge knuckle",(ENTRY_X+dx,LADDER_PIVOT[1],LADDER_PIVOT[2]),.016,.036,steel,(1,0,0),16,.002)
    cylinder("Extension hinge pin",(ENTRY_X+dx,EXTENSION_PIVOT.y,EXTENSION_PIVOT.z),.014,.061,steel,(1,0,0),16,.002)
step=ladder_point(LADDER_PIVOT,.262)
cube("Upper ladder continuous step",step,(.474,.062,.032),black,.005)
cube("Upper ladder brushed tread",step+Vector((0,0,.018)),(.437,.051,.009),steel,.002)
ladder=assembly("door_front_ladder",before,LADDER_PIVOT)
ladder["open_angle_deg"]=LADDER_OPEN_DEG
before=snapshot()
folded_direction=-LADDER_DIRECTION
for side in [-1,1]:
    dx=side*.194
    a=ladder_point(EXTENSION_PIVOT,.010,dx,folded_direction)
    b=ladder_point(EXTENSION_PIVOT,EXTENSION_LENGTH,dx,folded_direction)
    oriented_bar("Nested lower ladder rail",a,b,.030,.025,steel)
    cylinder("Extension ladder hinge knuckle",(ENTRY_X+dx,EXTENSION_PIVOT.y,EXTENSION_PIVOT.z),.015,.036,steel,(1,0,0),16,.002)
step=ladder_point(EXTENSION_PIVOT,.252,0,folded_direction)
cube("Lower ladder continuous step",step,(.390,.060,.030),black,.005)
# This side faces upward after the extension turns 180 degrees.
cube("Lower ladder brushed tread",step-Vector((0,0,.018)),(.355,.048,.009),steel,.002)
extension=assembly("door_front_ladder_extension",before,EXTENSION_PIVOT)
extension["open_angle_deg"]=EXTENSION_OPEN_DEG

# Top windshield: slim full perimeter frame, clear pane, wipers,
# co-axial hinge leaves, lower seal and a pull strap/release grip.
before=snapshot()
zl,zh=1.56,2.104
frontplate("Outer window bottom",[(-.64,zl),(.64,zl),(.64,zl+.029),(-.64,zl+.029)],black,.027)
frontplate("Outer window top",[(-.64,zh-.026),(.64,zh-.026),(.64,zh),(-.64,zh)],black,.027)
for side in [-1,1]:
    a,b=sorted((side*.64,side*.610))
    frontplate("Glazing side seal",[(a,zl),(b,zl),(b,zh),(a,zh)],black,.027)
frontplate("Clear full-width windshield",[(-.610,zl+.029),(.610,zl+.029),(.610,zh-.026),(-.610,zh-.026)],glass,.035,.005,.001)
frontplate("Window inner lower seal",[(-.635,zl),(.635,zl),(.635,zl+.015),(-.635,zl+.015)],trim,-.005,.014,.002)
for x in [-.31,.31]:
    tube("Wiper arm",(x-.13,fy(1.59)-.065,1.59),(x+.10,fy(1.64)-.065,1.64),.006,black)
    tube("Wiper blade",(x-.07,fy(1.635)-.070,1.635),(x+.18,fy(1.66)-.070,1.66),.007,black)
for x in [-.43,.43]:
    cylinder("Moving upper hinge knuckle",(x,UPPER_PIVOT[1],UPPER_PIVOT[2]),.014,.052,steel,(1,0,0),16,.002)
    polyline("Upper window hinge leaf",[(x,UPPER_PIVOT[1],UPPER_PIVOT[2]),(x,fy(zh-.032)-.030,zh-.032)],.010,steel)
polyline("Window lower interior pull grip",[(ENTRY_X-.055,fy(1.58)+.018,1.58),(ENTRY_X-.055,fy(1.58)+.067,1.58),
    (ENTRY_X+.055,fy(1.58)+.067,1.58),(ENTRY_X+.055,fy(1.58)+.018,1.58)],.009,gripmat)
for side in [-1,1]:
    x=side*.626
    b=(x,fy(1.915)+.012,1.915)
    cube("Window strut mounting bracket",b,(.031,.03,.044),black,.004)
    joint("Window strut ball stud",b,.013,steel)
    a=(x,fy(1.575)+.040,1.575)
    STRUT_MOUNTS["left" if side<0 else "right"]=(Vector(a),Vector(b))
upper=assembly("door_front_upper",before,UPPER_PIVOT)
upper["open_angle_deg"]=UPPER_OPEN_DEG

# Telescoping windscreen struts: the cylinder base and rod tip are
# separate pivoted meshes. A later renderer can orient each toward
# the opposite anchor without scaling the solid metal parts.
for side,(a,b) in STRUT_MOUNTS.items():
    direction=(b-a).normalized()
    before=snapshot()
    joint("Fixed gas strut ball stud",a,.014,steel)
    tube("Gas strut barrel",a,a+direction*.265,.015,black,20)
    barrel=assembly("door_front_strut_"+side+"_body",before,a)
    before=snapshot()
    tube("Gas strut polished piston",b-direction*.305,b,.008,steel,16)
    joint("Gas strut rod socket",b,.012,black)
    rod=assembly("door_front_strut_"+side+"_rod",before,b)
    # Lengths and mounts are defined by the pivots, not bounding boxes.
    barrel["barrel_length_m"]=.265
    rod["rod_length_m"]=.305

# Classic Pro-style split rear entrance: the upper glazing raises on
# horizontal hinges and telescoping stays; the lower gate folds down to
# a level boarding platform on steel support cables. The optional
# two-section folding ladder is fitted to our model's dimensions.
REAR_UPPER_PIVOT = (0,1.625,2.273)
REAR_LOWER_PIVOT = (0,1.635,1.300)
REAR_LADDER_PIVOT = (0,1.680,1.815)
REAR_EXT_PIVOT = (0,1.735,1.355)
REAR_UPPER_DEG, REAR_LOWER_DEG, REAR_LADDER_DEG, REAR_EXT_DEG = 88., -90., 100., -180.
REAR_STRUTS = {}
REAR_CABLES = {}
def rearplate(name,xz,mat,offset=.025,thick=.027):
    return plate(name,[(x,1.57+offset,z) for x,z in xz],(0,1,0),thick,mat,.005)
def rotated_x(point,pivot,angle):
    return Vector(pivot)+Matrix.Rotation(math.radians(angle),3,"X")@(Vector(point)-Vector(pivot))
def cable_mid(a,b,total):
    a,b=Vector(a),Vector(b)
    d=b-a
    l=d.length
    sag=math.sqrt(max(0,(total*.5)**2-(l*.5)**2))
    perpendicular=Vector((0,d.z,-d.y)).normalized()
    return (a+b)*.5+perpendicular*sag

# Fixed hinge leaves and grab handles remain attached to the main body.
before=snapshot()
for x in [-.46,.46]:
    for pivot in [REAR_UPPER_PIVOT,REAR_LOWER_PIVOT]:
        y,z=pivot[1],pivot[2]
        cube("Rear fixed hinge leaf",(x,y-.025,z),(.105,.058,.045),steel,.005)
        for dx in [-.040,.040]:
            cylinder("Rear fixed hinge barrel",(x+dx,y,z),.018,.032,steel,(1,0,0),16,.002)
        cylinder("Rear hinge pin",(x,y,z),.010,.12,black,(1,0,0),16,.002)
for side in [-1,1]:
    x=side*.645
    polyline("Rear boarding grip",[(x,1.60,1.42),(x,1.67,1.42),(x,1.67,1.77),(x,1.60,1.77)],.012,black)
    cube("Rear hatch latch receiver",(x,1.59,1.81),(.032,.035,.060),steel,.004)
assembly("rear_entrance_fixed",before)

# Lower metal gate, with a flat nonslip interior surface and perimeter
# gasket. The top plane becomes the rear threshold after a quarter turn.
before=snapshot()
z0,z1=1.31,1.82
rearplate("Rear tailgate outer skin",[(-.62,z0),(.62,z0),(.62,z1),(-.62,z1)],paint_dark,.027,.030)
rearplate("Rear tailgate inner platform",[(-.59,z0+.014),(.59,z0+.014),(.59,z1-.014),(-.59,z1-.014)],steel,.004,.018)
for x0,x1 in [(-.62,-.592),(.592,.62)]:
    rearplate("Tailgate side edge",[(x0,z0),(x1,z0),(x1,z1),(x0,z1)],black,.016,.034)
    rearplate("Tailgate side rubber",[(x0,z0),(x1,z0),(x1,z1),(x0,z1)],trim,-.009,.014)
for z in [z0+.013,z1-.013]:
    rearplate("Tailgate horizontal edge",[(-.62,z-.012),(.62,z-.012),(.62,z+.012),(-.62,z+.012)],black,.014,.032)
for x in [-.38,.38]:
    cube("Tailgate pressed reinforcement",(x,1.626,1.56),(.037,.022,.40),paint,.006)
for x in [-.46,.46]:
    cylinder("Rear moving lower hinge",(x,REAR_LOWER_PIVOT[1],REAR_LOWER_PIVOT[2]),.018,.050,steel,(1,0,0),16,.002)
    cube("Rear moving hinge bridge",(x,1.613,1.332),(.080,.041,.045),steel,.004)
polyline("Tailgate release handle",[(-.075,1.628,1.78),(-.075,1.663,1.78),(.075,1.663,1.78),(.075,1.628,1.78)],.010,black)
for side in [-1,1]:
    x=side*.565
    a=Vector((x,1.53,1.805))
    b=Vector((x,1.57,1.805))
    joint("Tailgate support cable eye",b,.013,steel)
    REAR_CABLES["left" if side<0 else "right"]=(a,b)
for x in [-.245,.245]:
    cylinder("Rear ladder anchor",(x,REAR_LADDER_PIVOT[1],REAR_LADDER_PIVOT[2]),.016,.055,steel,(1,0,0),16,.002)
    cube("Rear ladder mounting cheek",(x,1.646,1.782),(.055,.078,.073),black,.006)
rear_lower=assembly("door_rear_lower",before,REAR_LOWER_PIVOT)

# Top hinged rear windshield; keep the window unobstructed when raised.
before=snapshot()
zl,zh=1.845,2.266
rearplate("Rear glazing bottom rail",[(-.62,zl),(.62,zl),(.62,zl+.029),(-.62,zl+.029)],black)
rearplate("Rear glazing top rail",[(-.62,zh-.026),(.62,zh-.026),(.62,zh),(-.62,zh)],black)
for x0,x1 in [(-.62,-.585),(.585,.62)]:
    rearplate("Rear glazing side rail",[(x0,zl),(x1,zl),(x1,zh),(x0,zh)],black)
rearplate("Clear rear windshield",[(-.585,zl+.029),(.585,zl+.029),(.585,zh-.026),(-.585,zh-.026)],glass,.033,.007)
for x in [-.46,.46]:
    cylinder("Rear moving upper hinge",(x,REAR_UPPER_PIVOT[1],REAR_UPPER_PIVOT[2]),.018,.050,steel,(1,0,0),16,.002)
    cube("Rear upper hinge bridge",(x,1.610,2.245),(.080,.035,.049),steel,.004)
polyline("Rear windshield pull",[(-.07,1.584,1.87),(-.07,1.541,1.87),(.07,1.541,1.87),(.07,1.584,1.87)],.009,black)
for side in [-1,1]:
    x=side*.603
    a=Vector((x,1.52,1.86));b=Vector((x,1.585,2.11))
    joint("Rear upper stay ball stud",b,.012,steel)
    REAR_STRUTS["left" if side<0 else "right"]=(a,b)
rear_upper=assembly("door_rear_upper",before,REAR_UPPER_PIVOT)

# Two ladder sections stowed on the outer face of the gate. When the
# horizontal gate deploys, the ladder turns down from its outboard edge.
before=snapshot()
for x in [-.245,.245]:
    oriented_bar("Rear main ladder rail",(x,1.68,1.797),(x,1.68,1.355),.032,.032,steel)
    oriented_bar("Rear extension hinge bridge",(x,1.68,1.355),(x,1.735,1.355),.032,.027,steel)
    cylinder("Rear extension hinge",(x,1.735,1.355),.014,.054,steel,(1,0,0),16,.002)
cube("Rear main tread",(0,1.68,1.414),(.49,.075,.034),steel,.006)
rear_ladder=assembly("door_rear_ladder",before,REAR_LADDER_PIVOT)
before=snapshot()
for x in [-.197,.197]:
    oriented_bar("Rear lower ladder rail",(x,1.735,1.367),(x,1.735,1.802),.030,.025,steel)
    cylinder("Rear lower ladder hinge",(x,1.735,1.355),.014,.041,steel,(1,0,0),16,.002)
cube("Rear lower tread",(0,1.735,1.747),(.40,.070,.031),steel,.005)
rear_extension=assembly("door_rear_ladder_extension",before,REAR_EXT_PIVOT)

# Separate rigid stay segments; the polished rod follows the window
# while the barrel remains at its stationary ball.
for side,(a,b) in REAR_STRUTS.items():
    direction=(b-a).normalized()
    before=snapshot()
    joint("Rear fixed stay ball",a,.012,steel)
    tube("Rear gas stay barrel",a,a+direction*.22,.013,black,20)
    assembly("door_rear_strut_"+side+"_body",before,a)
    before=snapshot()
    tube("Rear gas stay piston",b-direction*.26,b,.0075,steel,16)
    joint("Rear stay socket",b,.011,black)
    assembly("door_rear_strut_"+side+"_rod",before,b)

# Folding steel support cables: two fixed-length segments per side.
# Endpoints never detach; slack is represented by a folded midpoint in
# the jamb and becomes nearly straight as the tailgate reaches level.
for side,(a,b) in REAR_CABLES.items():
    total=(rotated_x(b,REAR_LOWER_PIVOT,REAR_LOWER_DEG)-a).length+.004
    mid=cable_mid(a,b,total)
    before=snapshot()
    joint("Fixed rear cable eye",a,.012,steel)
    tube("Rear upper support cable",a,mid,.005,steel,12)
    assembly("door_rear_cable_"+side+"_fixed",before,a)
    before=snapshot()
    tube("Rear lower support cable",b,mid,.005,steel,12)
    assembly("door_rear_cable_"+side+"_moving",before,b)

# Guard tubes, foot step, lighting, roof fittings.
before=snapshot()
for side in [-1,1]:
    x=side*.75
    polyline("External roof guard",[(x,-1.66,1.00),(x,-1.36,2.16),(x,-.27,2.48),(x,1.35,2.48),(x,1.60,2.39),(x,1.64,1.10)],.036,black)
    # amber and red rear marker lights
    for i,mat in enumerate([red,white,amber]):
        cube("Tail lamp housing",(side*(.66+i*.028),1.624,1.73),(.037,.045,.085),black,.005)
        cube("Tail light",(side*(.66+i*.028),1.651,1.73),(.027,.014,.067),mat,.004)
    tube("Tie down loop", (side*.43,-1.60,.91),(side*.43,-1.70,.96),.029,steel)
for y,z in [(-.27,2.48),(1.35,2.48)]:
    tube("Roof crossmember",(-.75,y,z),(.75,y,z),.036,black)
tube("Front bumper",(-.68,-1.69,1.005),(.68,-1.69,1.005),.033,black)
tube("Rear bumper",(-.68,1.66,1.04),(.68,1.66,1.04),.031,black)
cube("Front auxiliary light bar",(0,-1.335,2.17),(.80,.076,.085),black,.012)
for x in np.linspace(-.355,.355,12):
    cube("LED optic",(float(x),-1.379,2.17),(.048,.011,.046),white,.006)
for x in [-.49,.49]:
    cube("Roof mounting pad",(x,.85,2.468),(.13,.22,.025),black,.005)
assembly("exterior_fittings",before)

# Cab: original geometry arranged from the factory control-location and
# assembly drawings, with dimensions fitted to this model's available space.
before=snapshot()
seat_before=snapshot()
for side in [-1,1]:
    x=side*SEAT_X + (.035 if side>0 else 0)
    # The low seats sit on a continuous under-seat equipment plinth;
    # adjustable rails, a padded bucket seat and a slightly reclined
    # integral backrest match the catalogue's two separate front seats.
    for dx in [-.135,.135]:
        cube("Seat slide rail",(x+dx,(SEAT_Y + SEAT_ADVANCE),1.195),(.035,.43,.028),steel,.004)
    cube("Seat cushion base",(x,(SEAT_Y + SEAT_ADVANCE),1.228),(.405,.46,.085),dashmat,.022)
    cube("Seat cushion",(x,(SEAT_Y + SEAT_ADVANCE),1.253),(.40,.45,.074),seatmat,.032)
    for dx in [-.155,.155]:
        cube("Cushion side bolster",(x+dx,(SEAT_Y + SEAT_ADVANCE),1.280),(.064,.41,.075),seatmat,.032)
    # Integrated high back, no oversized separate headrest. The tapered
    # silhouette is shaped by the narrow shoulder zone and side bolsters.
    lean=math.radians(-12)
    cube("Backrest shell",(x,-.285,1.595),(.375,.095,.64),dashmat,.038,(lean,0,0))
    cube("Backrest pad",(x,-.331,1.598),(.35,.087,.60),seatmat,.040,(lean,0,0))
    for dx in [-.145,.145]:
        cube("Backrest side bolster",(x+dx,-.371,1.574),(.065,.064,.49),seatmat,.028,(lean,0,0))
    cube("Upper backrest pad",(x,-.251,1.885),(.30,.078,.115),seatmat,.036,(lean,0,0))
    # Small belt fittings remain out of the default eye and knee space.
    cube("Seat belt shoulder guide",(x+side*.21,-.276,1.83),(.046,.036,.053),black,.006)
    plate("Seat belt webbing",[(x+side*.214,-.300,1.83),(x+side*.174,-.300,1.83),
          (x+side*.165,-.405,1.29),(x+side*.207,-.405,1.29)],(0,-1,0),.004,beltmat,.001)
    cube("Seat belt buckle",(x-side*.216,-.375,1.33),(.034,.04,.063),black,.008)
    cube("Buckle release",(x-side*.216,-.375,1.365),(.023,.026,.008),red,.002)

# Move each complete seat, its rails, bolsters and belt fittings together.
# Keep the lowered rail mount above the original floor, not embedded
# in it. The narrower low plinth also clears the steering housing.
for obj in snapshot()-seat_before:
    obj.location.y -= SEAT_ADVANCE
    obj.location.z += SEAT_RISE
rail_bottom = 1.195 + SEAT_RISE - .014
pedestal_height = rail_bottom - FRONT_FLOOR_Z
assert pedestal_height > .04
for side in [-1,1]:
    cube("Low seat pedestal",(side*SEAT_X,SEAT_Y,FRONT_FLOOR_Z+pedestal_height*.5),
         (.34,.41,pedestal_height),black,.009)

# Four small round instruments on the overhead driver's pod (manual p.20).
# Keep them flush to the sloping front headliner, as far forward as its
# fixed roof allows. The case itself follows the roof, with no hanging
# arms and no artificial lowering into the windshield sightline.
POD_Y = -1.270
POD_TILT = math.radians(-12)
POD_RADIUS = .027
POD_DIAL_X = [-.129,-.043,.043,.129]
POD_TOP = .037
pod_sin,pod_cos = math.sin(POD_TILT),math.cos(POD_TILT)
# Top of the instrument face meets the inner roof surface. The shallow
# case tapers at its forward edge to follow the same roof slope.
POD_ORIGIN = (-SEAT_X,POD_Y,
              front_headliner_z(POD_Y-pod_sin*POD_TOP)-.003-pod_cos*POD_TOP)
pod_pose = Matrix.Translation(Vector(POD_ORIGIN)) @ Matrix.Rotation(POD_TILT,4,"X")
pod_before = snapshot()
def pod_roof_z(y):
    slope=.302/1.01
    return (front_headliner_z(POD_Y+pod_cos*y)-.003-POD_ORIGIN[2]-pod_sin*y)/(pod_cos+slope*pod_sin)
# The visible black face occupies y=-.006..+.002 in pod coordinates.
# Recess the enclosure's rear wall 5 mm behind it. The two solids
# still overlap inside the housing, but their visible planes no longer
# coincide (which previously caused depth-buffer z-fighting).
face_y,face_depth=-.002,.008
face_surface_y=face_y+face_depth/2
face_clearance=.005
case_front,case_back=-.024,face_surface_y-face_clearance
case_width,case_bottom=.1825,-.0365
assert face_y-face_depth/2 < case_back < face_surface_y
case_verts=[(-case_width,case_front,case_bottom),(case_width,case_front,case_bottom),
            (case_width,case_back,case_bottom),(-case_width,case_back,case_bottom),
            (-case_width,case_front,pod_roof_z(case_front)),(case_width,case_front,pod_roof_z(case_front)),
            (case_width,case_back,pod_roof_z(case_back)),(-case_width,case_back,pod_roof_z(case_back))]
for point in case_verts[4:]:
    roof_point=pod_pose@Vector(point)
    assert -1.29<=roof_point.y<=-.28 and abs(roof_point.z-front_headliner_z(roof_point.y)+.003)<1e-5, (
        "Instrument enclosure must meet the fixed headliner",roof_point)
instrument_enclosure=mesh("Overhead instrument enclosure",case_verts,
     [(0,1,2,3),(4,7,6,5),(0,4,5,1),(1,5,6,2),(2,6,7,3),(3,7,4,0)],
     dashmat,radius=.004)
instrument_face=cube("Overhead instrument face",(0,face_y,0),(.353,face_depth,.064),black,.003)

# Check actual bevelled mesh surfaces before rotating and joining the pod.
# Rays from the cabin must hit the black plate well before the backing
# wall, including the spaces between the instruments.
bpy.context.view_layer.update()
def pod_surface_y(obj,x,z):
    inv=obj.matrix_world.inverted()
    hit,point,_,_=obj.ray_cast(inv@Vector((x,.10,z)),
                               inv.to_3x3()@Vector((0,-1,0)),distance=.20)
    assert hit, ("Missing overhead panel surface",obj.name,x,z)
    return (obj.matrix_world@point).y
for x in (-.165,-.086,0,.086,.165):
    for z in (-.020,0,.020):
        clearance=pod_surface_y(instrument_face,x,z)-pod_surface_y(instrument_enclosure,x,z)
        assert clearance >= face_clearance-.0001, (
            "Overhead instrument face overlaps enclosure surface",x,z,clearance)
print("Overhead instrument panel: 15 surface checks confirm 5 mm depth separation.")
def dial(name,x,y,z,r):
    cylinder(name+" bezel",(x,y,z),r+.003,.010,steel,(0,1,0),32,.002)
    cylinder(name+" face",(x,y+.006,z),r,.006,dialmat,(0,1,0),32,.001)
    for k in range(9):
        ang=math.radians(-130+32.5*k)
        a=(x+math.sin(ang)*r*.76,y+.010,z+math.cos(ang)*r*.76)
        b=(x+math.sin(ang)*r*.91,y+.010,z+math.cos(ang)*r*.91)
        tube("Gauge graduation",a,b,.0008,markmat,6)
    tube("Gauge needle",(x,y+.011,z),(x-r*.45,y+.011,z+r*.56),.0011,accent,8)
    cylinder("Gauge hub",(x,y+.012,z),.003,.003,steel,(0,1,0),12,.001)
for x,name in zip(POD_DIAL_X,["Hour meter","Voltmeter","Fuel","Temperature"]):
    dial(name,x,0,0,POD_RADIUS)
bpy.context.view_layer.update()
for obj in snapshot()-pod_before:
    obj.matrix_world = pod_pose @ obj.matrix_world
# One separately mounted tyre pressure dial on the left windscreen pillar.
dial("Tyre pressure",-.649,-1.304,1.866,.025)
# Compact low switch panel below windscreen, on the driver side only.
# Keep the right hand side and central front hatch unobstructed.
cube("Driver switch console",(-.421,-1.312,1.498),(.363,.115,.13),dashmat,.010)
cube("Driver switch face",(-.421,-1.249,1.505),(.344,.022,.111),black,.005)
for i in range(7):
    x=-.557+i*.045
    cube("Console rocker switch",(x,-1.230,1.486),(.024,.012,.030),gripmat,.002)
    cylinder("Console indicator",(x,-1.230,1.531),.005,.006,
             [amber,red,accent,amber,accent,red,amber][i],(0,1,0),12,.001)
cube("Switch panel label strip",(-.421,-1.229,1.548),(.303,.002,.006),markmat,.001)
polyline("Passenger grab handle",[(.43,-1.381,1.505),(.43,-1.325,1.505),
         (.60,-1.325,1.505),(.60,-1.381,1.505)],.010,gripmat)

# Two adjacent steering control arms at the left sill. The real mechanism
# has bent rectangular metal arms and short transverse rubber handles.
# Both grips are near the left hand, not in front of the driver's eyes.
cube("Steering mechanism housing",(-.590,-1.115,1.111),(.104,.22,.11),black,.011)
for x,dy in [(-.628,0),(-.552,-.025)]:
    cylinder("Steering arm pivot",(x,-1.126+dy,1.176),.024,.029,steel,(1,0,0),20,.003)
    pts=[(x,-1.126+dy,1.176),(x,-1.118+dy,1.345),(x,DRIVER_GRIP[1]+dy,DRIVER_GRIP[2])]
    for a,b in zip(pts,pts[1:]):
        d=Vector(b)-Vector(a)
        o=cube("Bent steering control arm",(Vector(a)+Vector(b))*.5,
               (.018,.027,d.length+.014),black,.003)
        o.rotation_euler=d.to_track_quat("Z","Y").to_euler()
    # Transverse handle, 83 mm long and 32 mm diameter.
    a=pts[-1]; b=(x+.080,a[1],a[2])
    tube("Steering control handle",a,b,.016,gripmat,20)
    joint("Steering handle end",b,.016,gripmat)

# Compact control pod alongside the driver seat: keep the central
# passage open; gear stick and handbrake remain within reach.
centre_before=snapshot()
console_top = 1.31+SEAT_RISE
console_height = console_top-FRONT_FLOOR_Z
cube("Centre equipment console",(0,-.635,FRONT_FLOOR_Z+console_height*.5-SEAT_RISE),
     (.115,.275,console_height),dashmat,.014)
cube("Centre upper control panel",(0,-.635,1.318),(.105,.255,.024),black,.006)
# Rubber gearbox gaiter: stacked tapered rounded profiles, not a long stem.
for i,(w,d) in enumerate([(.080,.105),(.071,.091),(.060,.073),(.045,.054),(.029,.033)]):
    cube("Gear selector gaiter",(0,-.688,1.34+i*.014),(w,d,.020),gripmat,.006)
tube("Transmission lever",(0,-.688,1.40),(0,-.654,1.515),.008,steel,16)
joint("Gear selector knob",(0,-.654,1.515),.024,gripmat)
cube("Parking brake boot",(.026,-.568,1.337),(.058,.093,.027),gripmat,.009)
tube("Handbrake shaft",(.026,-.531,1.35),(.026,-.612,1.417),.011,steel,16)
tube("Handbrake grip",(.026,-.575,1.395),(.026,-.642,1.447),.015,gripmat,20)
for x,y,mat in [(-.036,-.60,red),(.036,-.705,black),(-.036,-.565,steel),(-.036,-.53,accent)]:
    cylinder("Centre panel control",(x,y,1.34),.013,.018,mat,(0,0,1),20,.003)
for obj in snapshot()-centre_before:
    obj.location.x -= .15
# Small storage/vent face under the leading edge of the seats as depicted
# in the manual; these are low, and do not fill the front entry landing.
cube("Driver underseat access",(-SEAT_X,-.804,1.158),(.35,.027,.090),hullmat,.004)
cube("Passenger underseat ventilation", (SEAT_X,-.804,1.158),(.30,.024,.087),gripmat,.004)
for i in range(6):
    cube("Ventilation grille slat",(SEAT_X,-.819,1.127+i*.013),(.26,.008,.003),steel,.001)
for z in [1.14,1.22]:
    cylinder("Heater round outlet",(-.15,-.78,z),.031,.011,black,(0,-1,0),24,.003)
    for dx in [-.014,0,.014]:
        cube("Heater vent vane",(dx-.15,-.789,z),(.003,.004,.044),steel,.001)

for obj in snapshot()-centre_before:
    obj.location.y -= SEAT_ADVANCE
    obj.location.z += SEAT_RISE

# Two pedals in the driver's footwell only, approx. shoe width.
for x,label in [(-.46,"Clutch"),(-.27,"Accelerator")]:
    # The pedal faces tilt toward the toe, at reachable ball-of-foot
    # positions rather than requiring the leg to be extended.
    a=math.radians(42)
    tube(label+" pedal arm",(x,-1.34,1.075),(x,-1.237,1.13),.009,steel)
    cube(label+" pedal",(x,-1.235,1.15),(.076,.024,.108),gripmat,.006,(a,0,0))
    for offset in [-.028,0,.028]:
        cube(label+" pedal rib",(x,-1.235-math.sin(a)*offset+.014*math.cos(a),
            1.15+math.cos(a)*offset+.014*math.sin(a)),(.063,.006,.003),black,.001,(a,0,0))
# Slim grab handles at front outer posts, not across the glazing.
for side in [-1,1]:
    x=side*.666
    polyline("Doorway handrail",[(x,-1.412,1.55),(x,-1.363,1.71),(x,-1.306,1.87)],.010,gripmat)
# Recessed/continuous non-slip floor rather than large raised ribs.
for x in [-SEAT_X,SEAT_X]:
    cube("Rubber footwell mat",(x,-1.23,1.060),(.43,.40,.010),gripmat,.004)

# Continuous interior sill caps join the narrower hull to the cabin
# sides and close the gaps behind the door posts and rear lining.
for side in [-1,1]:
    cube("Interior sill cap",(side*.682,.035,1.633),(.146,2.95,.040),lining,.006)

# Insulated lining follows the unchanged roof and rear window apertures.
plate("Front headliner",[(-.62,-1.29,2.102),(.62,-1.29,2.102),(.62,-.28,2.404),(-.62,-.28,2.404)],(0,-.32,.94),.010,lining,.002)
plate("Rear headliner",[(-.62,-.28,2.406),(.62,-.28,2.406),(.62,1,2.406),(-.62,1,2.406)],(0,0,1),.010,lining,.002)
plate("Tail headliner",[(-.62,1,2.406),(.62,1,2.406),(.62,1.50,2.347),(-.62,1.50,2.347)],(0,.1,1),.010,lining,.002)
for side in [-1,1]:
    for band in rear_side_bands():
        plate("Rear side insulated panel",[(side*.727,y,z) for y,z in band],(side,0,0),.018,lining,.004)
    # Extend the facing benches into the recovered space behind the
    # shifted front seats. Their tops and back pads stay below glass.
    x=side*.448
    cube("Rear storage bench base",(x,.685,1.437),(.342,1.51,.254),dashmat,.010)
    cube("Rear shelf aluminium frame",(x,.685,1.573),(.360,1.54,.035),steel,.006)
    cube("Rear bench cushion",(x,.685,1.618),(.324,1.49,.066),seatmat,.019)
    for y in [-.02,1.36]:
        cube("Rear storage latch",(x-side*.184,y,1.512),(.022,.050,.035),black,.004)
    cube("Rear padded side bolster",(side*.662,.685,1.731),(.075,1.49,.18),seatmat,.023)
    tube("Rear side grab rail",(side*.687,-.03,1.756),(side*.687,1.40,1.756),.012,black)
# A transverse insulated engine enclosure directly behind the front
# seats, above the lower footwell and the raised cargo floor. It is a
# real step-over surface, with a removable non-slip access lid.
cube("Engine compartment housing",(0,.125,1.425),(.58,.60,.29),dashmat,.016)
cube("Raised engine service cover",(0,.125,1.582),(.56,.58,.024),hullmat,.007)
for x in [-.21,.21]:
    for y in [-.12,.37]:
        cylinder("Engine cover flush fastener",(x,y,1.596),.008,.003,steel,(0,0,1),12,.001)
for x in [-.20,.20]:
    cube("Recessed engine cover latch",(x,.414,1.535),(.06,.018,.036),black,.003)
assembly("interior",before)

# Ray-check each new rear pane at multiple y/z positions: from inside,
# the first shell hit must be glass and no opaque lining may cover it.
bpy.context.view_layer.update()
shell=bpy.data.objects["cabin_shell"]
interior=bpy.data.objects["interior"]
for side in [-1,1]:
    for lo,hi in REAR_WINDOWS:
        for fraction in [.18,.5,.82]:
            y=lo+(hi-lo)*fraction
            for z in [REAR_WINDOW_BOTTOM+.10,rear_window_top(y)-.10]:
                ray_origin=Vector((side*.38,y,z))
                ray_direction=Vector((side,0,0))
                hit,location,normal,face=shell.ray_cast(ray_origin,ray_direction,distance=.46)
                assert hit and shell.data.materials[shell.data.polygons[face].material_index]==glass, (side,y,z)
                assert not interior.ray_cast(ray_origin,ray_direction,distance=.46)[0], (side,y,z)
print("Rear window aperture and lining ray checks passed (24 sightlines).")
# Crouched traversal: head/shoulder corridor is clear ABOVE the
# raised engine cover. The cover deliberately obstructs the lower aisle.
for x in [-.12,0,.12]:
    for z in [1.75,1.90,2.02]:
        assert not interior.ray_cast(Vector((x,1.49,z)),Vector((0,-1,0)),distance=2.19)[0], (x,z)
print("Raised engine cover: overhead passage checked (9 longitudinal sightlines).")


# Wheel: custom radial carcass and broad curved paddle lugs, not a generic car tyre.
# The same mesh is reused by all four wheels and kept at an axle-centred pivot.
before=snapshot()
profile=[(-.25,.285),(-.286,.355),(-.303,.46),(-.31,.54),(-.292,.62),(-.25,.68),(-.17,.717),
         (-.09,.735),(0,.741),(.09,.735),(.17,.717),(.25,.68),(.292,.62),(.31,.54),
         (.303,.46),(.286,.355),(.25,.285)]
# Close the inner rim cylinder; 80 circumferential segments.
n=80;v=[];f=[]
for x,r in profile:
    for j in range(n):
        a=2*math.pi*j/n;v.append((x,r*math.sin(a),r*math.cos(a)))
for k in range(len(profile)):
    nk=(k+1)%len(profile)
    for j in range(n):f.append((k*n+j,k*n+(j+1)%n,nk*n+(j+1)%n,nk*n+j))
def wheel_uv(v):
    return (math.atan2(v.y,v.z)/math.tau%1,(v.x+.31)/.62)
carcass=mesh("Inflated tyre casing",v,f,rubber,True,wheel_uv)
# Repair cylindrical UV seam so interpolation stays local.
for poly in carcass.data.polygons:
    uv=carcass.data.uv_layers.active.data
    us=[uv[i].uv.x for i in poly.loop_indices]
    if max(us)-min(us)>.5:
        for i in poly.loop_indices:
            if uv[i].uv.x<.5:uv[i].uv.x+=1
# Tread fins taper and sweep towards the shoulder. 24 individual paddle lugs.
stations=[(-.275,.645,.681),(-.24,.681,.749),(-.15,.712,.789),(-.07,.732,.8),
          (0,.736,.8),(.07,.732,.8),(.15,.712,.789),(.24,.681,.749),(.275,.645,.681)]
for k in range(24):
    ang=2*math.pi*k/24
    vs=[];fs=[]
    for x,root,tip in stations:
        sweep=.16*(abs(x)/.275)**1.35
        centre=ang+sweep
        for r,a in [(root,centre-.058),(tip,centre-.030),(tip,centre+.007),(root,centre+.071)]:
            vs.append((x,r*math.sin(a),r*math.cos(a)))
    fs.append((0,3,2,1))
    for i in range(len(stations)-1):
        for j in range(4):fs.append((i*4+j,i*4+(j+1)%4,(i+1)*4+(j+1)%4,(i+1)*4+j))
    fs.append(tuple(range(len(vs)-4,len(vs))))
    mesh("Moulded paddle lug",vs,fs,treadmat,radius=.006)
# Axle centre and beadlock ring, outer face only. Inner hub plain.
cylinder("Wheel barrel",(0,0,0),.288,.53,hubmat,(1,0,0),48,.018)
cylinder("Outer beadlock disc",(.270,0,0),.335,.031,steel,(1,0,0),64,.006)
cylinder("Inset wheel cover",(.284,0,0),.274,.025,hubmat,(1,0,0),64,.012)
cylinder("Raised wheel centre",(.297,0,0),.151,.019,black,(1,0,0),48,.010)
cylinder("Hub cap",(.305,0,0),.104,.010,hubmat,(1,0,0),48,.009)
# Beadlock fasteners surround the recessed cover.
for k in range(16):
    a=math.tau*k/16
    cylinder("Beadlock bolt",(.287,.306*math.sin(a),.306*math.cos(a)),.013,.014,hubmat,(1,0,0),8,.002)
cylinder("Inner wheel disc",(-.27,0,0),.278,.036,hubmat,(-1,0,0),48,.008)
wheel=assembly("wheel_FR",before)
wheel.location=(.95,-.90,.80)
for name,loc,angle in [("wheel_FL",(-.95,-.90,.80),math.pi),("wheel_RR",(.95,.90,.80),0),("wheel_RL",(-.95,.90,.80),math.pi)]:
    o=wheel.copy();o.data=wheel.data;o.name=name;scene.collection.objects.link(o)
    o.location=loc;o.rotation_euler.z=angle

# Root has its origin on the ground, at the centre between the axles.
root=bpy.data.objects.new("sherp",None);scene.collection.objects.link(root)
root.empty_display_type="PLAIN_AXES"
root["units"]="metres";root["forward_blender"]="-Y";root["ground_origin"]=True
for o in scene.objects:
    if o!=root:o.parent=root
# Assign ladder parents using local translation rather than a compensating
# parent-inverse matrix; exported glTF nodes have true hinge-relative origins.
def attach_preserving_world(obj,parent):
    bpy.context.view_layer.update()
    world=obj.matrix_world.copy()
    obj.parent=parent
    obj.matrix_parent_inverse=Matrix.Identity(4)
    obj.matrix_world=world
    bpy.context.view_layer.update()
attach_preserving_world(ladder,lower)
attach_preserving_world(extension,ladder)
attach_preserving_world(rear_ladder,rear_lower)
attach_preserving_world(rear_extension,rear_ladder)

def set_rear_pose(upper_deg,lower_deg,ladder_deg,ext_deg):
    rear_upper.rotation_euler.x=math.radians(upper_deg)
    rear_lower.rotation_euler.x=math.radians(lower_deg)
    rear_ladder.rotation_euler.x=math.radians(ladder_deg)
    rear_extension.rotation_euler.x=math.radians(ext_deg)
    bpy.context.view_layer.update()
    for side,(a,b) in REAR_STRUTS.items():
        end=rear_upper.matrix_world@(b-Vector(REAR_UPPER_PIVOT))
        rotation=(b-a).normalized().rotation_difference((end-a).normalized()).to_euler()
        barrel=bpy.data.objects["door_rear_strut_"+side+"_body"]
        rod=bpy.data.objects["door_rear_strut_"+side+"_rod"]
        barrel.rotation_euler=rotation;rod.rotation_euler=rotation;rod.location=end
        assert .20 < (end-a).length < .48
    for side,(a,b) in REAR_CABLES.items():
        end=rear_lower.matrix_world@(b-Vector(REAR_LOWER_PIVOT))
        total=(rotated_x(b,REAR_LOWER_PIVOT,REAR_LOWER_DEG)-a).length+.004
        rest_mid=cable_mid(a,b,total)
        mid=cable_mid(a,end,total)
        first=bpy.data.objects["door_rear_cable_"+side+"_fixed"]
        second=bpy.data.objects["door_rear_cable_"+side+"_moving"]
        first.rotation_euler=(rest_mid-a).normalized().rotation_difference((mid-a).normalized()).to_euler()
        second.rotation_euler=(rest_mid-b).normalized().rotation_difference((mid-end).normalized()).to_euler()
        second.location=end
        assert abs((mid-a).length-total*.5)<1e-5 and abs((mid-end).length-total*.5)<1e-5
    bpy.context.view_layer.update()

# Record rest pivots and validate both poses before exporting the closed
# runtime asset. Poses are preview-only; the current renderer stays static.
def set_entry_pose(opened):
    lower.rotation_euler.x=math.radians(LOWER_OPEN_DEG if opened else 0)
    upper.rotation_euler.x=math.radians(UPPER_OPEN_DEG if opened else 0)
    ladder.rotation_euler.x=math.radians(LADDER_OPEN_DEG if opened else 0)
    extension.rotation_euler.x=math.radians(EXTENSION_OPEN_DEG if opened else 0)
    bpy.context.view_layer.update()
    for side,(a,b) in STRUT_MOUNTS.items():
        end=upper.matrix_world @ (b-Vector(UPPER_PIVOT))
        old=(b-a).normalized()
        new=(end-a).normalized()
        rotation=old.rotation_difference(new).to_euler()
        barrel=bpy.data.objects["door_front_strut_"+side+"_body"]
        rod=bpy.data.objects["door_front_strut_"+side+"_rod"]
        barrel.rotation_euler=rotation
        rod.location=end
        rod.rotation_euler=rotation
        assert .33 < (end-a).length < .57, (side,(end-a).length)
    bpy.context.view_layer.update()

# Apply and check the open pose: hinge locations, two distinct ladder
# rung levels and a passage reasonably sized for the future boarding pose.
set_entry_pose(True)
upper_step=ladder.matrix_world @ (ladder_point(LADDER_PIVOT,.262)-Vector(LADDER_PIVOT))
lower_step=extension.matrix_world @ (ladder_point(EXTENSION_PIVOT,.252,0,-LADDER_DIRECTION)-EXTENSION_PIVOT)
assert .22 < lower_step.z < .55 and .50 < upper_step.z < .85, (lower_step,upper_step)
assert .20 < upper_step.z-lower_step.z < .40
assert ENTRY_RIGHT-ENTRY_LEFT > .65
# No opaque wall across the opening above the sill in the fully raised pose.
for x in [ENTRY_X-.17,ENTRY_X,ENTRY_X+.17]:
    for z in [1.22,1.46,1.70,1.94]:
        for obj in (bpy.data.objects["cabin_shell"],lower,upper):
            inv=obj.matrix_world.inverted()
            origin=inv @ Vector((x,-2.45,z))
            direction=inv.to_3x3() @ Vector((0,1,0))
            assert not obj.ray_cast(origin,direction,distance=.97)[0], (obj.name,x,z)
print("Entrance rig open pose checked: ladder rungs %.3f m / %.3f m; clear hatch aperture." % (lower_step.z,upper_step.z))
set_entry_pose(False)
set_rear_pose(REAR_UPPER_DEG,REAR_LOWER_DEG,REAR_LADDER_DEG,REAR_EXT_DEG)
# Platform should meet the higher rear floor, and the rungs descend
# into the space behind the vehicle without touching the tyres.
main_step=rear_ladder.matrix_world@(Vector((0,1.68,1.414))-Vector(REAR_LADDER_PIVOT))
bottom_step=rear_extension.matrix_world@(Vector((0,1.735,1.747))-Vector(REAR_EXT_PIVOT))
assert .25 < bottom_step.z < .55 and .70 < main_step.z < 1.00, (main_step,bottom_step)
for x in [-.20,0,.20]:
    for z in [1.48,1.72,1.95,2.08]:
        for obj in (bpy.data.objects["cabin_shell"],rear_lower,rear_upper,rear_ladder,rear_extension):
            inv=obj.matrix_world.inverted()
            assert not obj.ray_cast(inv@Vector((x,3.15,z)),inv.to_3x3()@Vector((0,-1,0)),
                                    distance=1.65)[0], (obj.name,x,z)
print("Rear split entrance checked: %.3f m / %.3f m rungs and clear aperture."%(bottom_step.z,main_step.z))
set_rear_pose(0,0,0,0)
# In the CLOSED driving pose, check actual first-hit materials along
# a small forward viewing cone from the same eye supplied to Render.
# An opaque dashboard, roof pod, or door panel cannot silently
# replace the clear windscreen in the driver's main field of view.
eye = Vector(COCKPIT_EYE)

def cockpit_first_hit(direction,max_distance=1.5):
    nearest_distance=max_distance
    nearest_material=None
    nearest_object=None
    for obj in scene.objects:
        if obj.type!="MESH":
            continue
        inv=obj.matrix_world.inverted()
        hit,point,normal,face=obj.ray_cast(inv@eye,inv.to_3x3()@direction,distance=max_distance)
        if hit:
            d=(obj.matrix_world@point-eye).length
            if d<nearest_distance:
                nearest_distance=d
                nearest_object=obj.name
                nearest_material=obj.data.materials[obj.data.polygons[face].material_index]
    return nearest_distance,nearest_object,nearest_material

for yaw_deg in (-20,0,20):
    for pitch_deg in (-10,0,10):
        yaw,pitch=math.radians(yaw_deg),math.radians(pitch_deg)
        direction=Vector((math.sin(yaw)*math.cos(pitch),
                          -math.cos(yaw)*math.cos(pitch),math.sin(pitch)))
        _,nearest_object,nearest_material=cockpit_first_hit(direction)
        assert nearest_object=="door_front_upper" and nearest_material==glass, (
            yaw_deg,pitch_deg,nearest_object,nearest_material)
print("Closed cockpit field of view checked (9 windshield sightlines).")

# The ceiling-mounted gauges are intentionally above the default
# forward viewing cone. Verify the whole row fits when the driver looks
# up (45-degree vertical FOV, 4:3 reference aspect), and ray-test the
# actual dial faces from the unchanged eye instead of lowering the case.
tan_half_vertical=math.tan(math.radians(45/2))
look_up=math.radians(28)
look_forward=Vector((0,-math.cos(look_up),math.sin(look_up)))
look_vertical=Vector((0,math.sin(look_up),math.cos(look_up)))
for x in POD_DIAL_X:
    for k in range(32):
        angle=2*math.pi*k/32
        target=pod_pose@Vector((x+(POD_RADIUS+.003)*math.cos(angle),.005,
                                (POD_RADIUS+.003)*math.sin(angle)))
        delta=target-eye
        depth=delta.dot(look_forward)
        assert depth>0 and abs(delta.dot(look_vertical))<depth*tan_half_vertical and abs(delta.x)<depth*tan_half_vertical*4/3, (
            "Overhead gauge outside upward cockpit view",x,target)
    for dx,dz in [(0,0),(.014,0),(-.014,0),(0,.014),(0,-.014)]:
        target=pod_pose@Vector((x+dx,.009,dz))
        delta=target-eye
        d,obj,mat=cockpit_first_hit(delta.normalized())
        assert obj=="interior" and mat in (dialmat,markmat,accent,steel) and abs(d-delta.length)<.015, (
            "Obstructed overhead gauge",x,dx,dz,obj,mat,d)
print("Ceiling-mounted gauges fit the upward cockpit view; 20 actual dial sightlines passed.")
bpy.ops.object.select_all(action="SELECT")
bpy.context.view_layer.objects.active=root
args.output.parent.mkdir(parents=True,exist_ok=True)
bpy.ops.export_scene.gltf(filepath=str(args.output.resolve()),export_format="GLB",
                          use_selection=True,export_yup=True,export_extras=True,
                          export_materials="EXPORT",export_animations=False)
if args.blend:
    args.blend.parent.mkdir(parents=True,exist_ok=True)
    bpy.ops.wm.save_as_mainfile(filepath=str(args.blend.resolve()))
# Optional entrance approval deliverables. The game asset above is
# always closed and contains no preview camera, lighting or animation.
if args.entry_blend or args.entry_preview:
    if args.entry_preview:
        args.entry_preview.mkdir(parents=True,exist_ok=True)
        ground=material("Entry preview floor","69756F",0,.85)
        cube("Entry preview ground",(0,0,-.063),(200,200,.10),ground,0)
        scene.world.use_nodes=True
        scene.world.node_tree.nodes["Background"].inputs["Color"].default_value=(.36,.40,.48,1)
        scene.world.node_tree.nodes["Background"].inputs["Strength"].default_value=.85
        def entry_look(obj,target):
            obj.rotation_euler=(Vector(target)-obj.location).to_track_quat("-Z","Y").to_euler()
        for name,pos,power,size in [("Key",(-4,-6,6),1800,5),("Fill",(4,-5,4),1300,4),("Rim",(0,4,5),1400,4)]:
            bpy.ops.object.light_add(type="AREA",location=pos)
            light=bpy.context.object;light.name=name
            light.data.energy=power;light.data.shape="DISK";light.data.size=size
            entry_look(light,(0,-.6,1.3))
        bpy.ops.object.camera_add()
        camera=bpy.context.object;scene.camera=camera
        camera.data.type="ORTHO";camera.data.ortho_scale=4.25
        scene.render.engine="CYCLES";scene.cycles.samples=24;scene.cycles.use_denoising=False
        scene.render.resolution_x=1100;scene.render.resolution_y=900;scene.render.resolution_percentage=100
        scene.render.image_settings.file_format="PNG"
        scene.view_settings.view_transform="AgX"
        def entry_render(name,pos,target,scale):
            camera.location=pos;entry_look(camera,target);camera.data.ortho_scale=scale
            scene.render.filepath=str((args.entry_preview/(name+".png")).resolve())
            bpy.ops.render.render(write_still=True)
        entry_render("entry-closed",(-4,-7,3.8),(0,-.25,1.25),4.6)
    set_entry_pose(True)
    if args.entry_blend:
        args.entry_blend.parent.mkdir(parents=True,exist_ok=True)
        bpy.ops.wm.save_as_mainfile(filepath=str(args.entry_blend.resolve()))
    if args.entry_preview:
        entry_render("entry-open",(-3.9,-6,3.0),(0,-.5,1.25),4.7)
        entry_render("entry-front",(0,-7,2.6),(0,-.95,1.24),3.12)
        entry_render("entry-side",(-7,-1.7,2.7),(0,-.9,1.23),4.45)
        for obj in list(scene.objects):
            if obj.name.startswith("Entry preview") or obj in [camera] or obj.type=="LIGHT":
                bpy.data.objects.remove(obj,do_unlink=True)
    set_entry_pose(False)
# Deliberately called ONLY after the GLB and normal editable scene
# have been written. The mannequin is a reusable approximate fit aid.
def add_ergonomic_reference():
    previous=snapshot()
    suit=material("Fit reference - fabric","547BA3",0,.8)
    skin=material("Fit reference - landmarks","E8B287",0,.8)
    shoe=material("Fit reference - shoes","2B3641",0,.8)
    def ellipsoid(name,center,radii,mat,axis=None):
        bpy.ops.mesh.primitive_uv_sphere_add(segments=24,ring_count=12,location=center)
        o=bpy.context.object
        o.name="FIT "+name;o.scale=radii
        if axis is not None:
            o.rotation_euler=Vector(axis).to_track_quat("Z","Y").to_euler()
        assign(o,mat)
        for face in o.data.polygons:face.use_smooth=True
        return o
    def segment(name,a,b,width,depth,mat):
        a,b=Vector(a),Vector(b)
        return ellipsoid(name,(a+b)*.5,(width,depth,(b-a).length*.5+.022),mat,b-a)
    hip=Vector(SEAT_HIP)
    shoulder_center=(Vector(DRIVER_SHOULDERS[0])+Vector(DRIVER_SHOULDERS[1]))*.5
    ellipsoid("pelvis",hip,(.168,.097,.100),suit)
    segment("torso",hip,shoulder_center,.176,.093,suit)
    segment("neck",shoulder_center+Vector((0,0,.018)),Vector(DRIVER_HEAD)-Vector((0,0,.093)),.048,.045,skin)
    ellipsoid("head",DRIVER_HEAD,(.080,.100,.120),skin)
    ellipsoid("nose",(COCKPIT_EYE[0],DRIVER_HEAD[1]-.103,COCKPIT_EYE[2]-.028),(.026,.030,.026),skin)
    for i,knee in enumerate(DRIVER_KNEES):
        h=(knee[0],hip.y,hip.z)
        segment("thigh",h,knee,.069,.073,suit)
        ellipsoid("knee",knee,(.063,.068,.064),suit)
        segment("shin",knee,DRIVER_ANKLES[i],.046,.048,suit)
        segment("shoe",DRIVER_HEELS[i],DRIVER_TOES[i],.047,.042,shoe)
    for shoulder,elbow,hand in [(DRIVER_SHOULDERS[0],DRIVER_LEFT_ELBOW,DRIVER_GRIP),
                               (DRIVER_SHOULDERS[1],DRIVER_RIGHT_ELBOW,DRIVER_GEAR_HAND)]:
        # Wrist is 8 cm behind the grasp contact.
        wrist=Vector(hand)+(Vector(elbow)-Vector(hand)).normalized()*.08
        segment("upper arm",shoulder,elbow,.045,.045,suit)
        segment("forearm",elbow,wrist,.037,.036,suit)
        segment("hand",wrist,hand,.040,.026,skin)
    # The eye target is a separate marker for correspondence with Render.
    ellipsoid("camera eye",COCKPIT_EYE,(.018,.018,.018),skin)
    collection=bpy.data.collections.new("Ergonomic reference (preview only)")
    scene.collection.children.link(collection)
    for obj in snapshot()-previous:
        for old in list(obj.users_collection):
            old.objects.unlink(obj)
        collection.objects.link(obj)
    return collection

if args.fit_blend:
    ref=add_ergonomic_reference()
    args.fit_blend.parent.mkdir(parents=True,exist_ok=True)
    bpy.ops.wm.save_as_mainfile(filepath=str(args.fit_blend.resolve()))
    # Keep normal preview frames vehicle-only.
    ref.hide_render=True
else:
    ref=None
if args.preview:
    args.preview.mkdir(parents=True,exist_ok=True)
    ground=material("Preview floor","727C81",0,.85)
    cube("Preview ground",(0,0,-.063),(200,200,.10),ground,0)
    scene.world.color=(.24,.24,.24)
    scene.world.use_nodes=True
    scene.world.node_tree.nodes["Background"].inputs["Color"].default_value=(.24,.29,.34,1)
    scene.world.node_tree.nodes["Background"].inputs["Strength"].default_value=.65
    def look(o,target):o.rotation_euler=(Vector(target)-o.location).to_track_quat("-Z","Y").to_euler()
    for name,p,power,size in [("Key",(-4,-6,7),1800,5),("Fill",(5,-1,5),1100,4),("Rim",(0,5,6),2000,3)]:
        bpy.ops.object.light_add(type="AREA",location=p)
        o=bpy.context.object;o.name=name;o.data.energy=power;o.data.shape="DISK";o.data.size=size
        look(o,(0,0,1.0))
    bpy.ops.object.camera_add()
    cam=bpy.context.object;scene.camera=cam;cam.data.type="ORTHO";cam.data.ortho_scale=5.25
    scene.render.engine="CYCLES";scene.cycles.samples=32;scene.cycles.use_denoising=False
    scene.render.resolution_x=1000;scene.render.resolution_y=820;scene.render.resolution_percentage=100
    scene.render.image_settings.file_format="PNG"
    scene.view_settings.view_transform="AgX"
    for name,pos in [("front",(5.4,-7.2,4.0)),("rear",(-5.4,7.2,4)),("side",(8,0,1.6))]:
        cam.location=pos;look(cam,(0,0,1.22));scene.render.filepath=str((args.preview/(name+".png")).resolve())
        bpy.ops.render.render(write_still=True)

    cam.data.type="PERSP"; cam.data.lens=18
    scene.render.resolution_y=562
    cam.location=COCKPIT_EYE
    look(cam,(COCKPIT_EYE[0],COCKPIT_EYE[1]-2,COCKPIT_EYE[2]))
    scene.render.filepath=str((args.preview/"cockpit.png").resolve())
    bpy.ops.render.render(write_still=True)


    # Rear occupant view with glazing and unblocked apertures.
    cam.location=(0,.98,1.98)
    look(cam,(-.70,.22,1.99))
    scene.render.filepath=str((args.preview/"rear-passenger.png").resolve())
    bpy.ops.render.render(write_still=True)

    # Side cutaway view of the same reference landmarks used above.
    if ref is None:
        ref=add_ergonomic_reference()
    ref.hide_render=False
    for name in ("chassis","cabin_shell","door_front_lower","door_front_upper",
                 "door_rear_upper","door_rear_lower","door_rear_ladder","door_rear_ladder_extension","exterior_fittings","wheel_FL","wheel_FR","wheel_RL","wheel_RR"):
        bpy.data.objects[name].hide_render=True
    cam.data.type="ORTHO";cam.data.ortho_scale=2.12
    cam.location=(-4,-.79,1.60)
    look(cam,(-SEAT_X,-.79,1.60))
    scene.render.filepath=str((args.preview/"ergonomic-fit.png").resolve())
    bpy.ops.render.render(write_still=True)
