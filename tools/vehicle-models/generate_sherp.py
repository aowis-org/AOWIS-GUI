#!/usr/bin/env python3
"""Build original SHERP-inspired vehicle geometry with Blender 4.3+.
Run: blender -b --python tools/vehicle-models/generate_sherp.py -- --output assets/vehicles/sherp.glb
Optional: --blend editable.blend --fit-blend ergonomic-reference.blend --preview preview-directory
No downloaded geometry, logos, textures or dependencies beyond Blender.
"""
import argparse
import math
import sys
from pathlib import Path

import bpy
import bmesh
import numpy as np
from mathutils import Vector

P = argparse.ArgumentParser()
P.add_argument("--output", type=Path, required=True)
P.add_argument("--blend", type=Path)
P.add_argument("--fit-blend", type=Path, help="Save a separate editable scene with a seated ergonomic reference; never exported to GLB.")
P.add_argument("--preview", type=Path)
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
SEAT_ADVANCE = .25
SEAT_RISE = .05
SEAT_Y = -.58 - SEAT_ADVANCE
SEAT_CUSHION_TOP = 1.29 + SEAT_RISE
# Seated adult hip, knee, ankle, shoulder, eye and foot contact in metres.
# Hip is inside the cushion envelope, not at the rear edge of the pad.
SEAT_HIP = (-SEAT_X, -.755, 1.43)
DRIVER_KNEES = [(-.455,-1.137,1.503),(-.265,-1.137,1.503)]
DRIVER_ANKLES = [(-.46,-1.127,1.105),(-.27,-1.127,1.105)]
DRIVER_HEELS = [(-.46,-1.084,1.071),(-.27,-1.084,1.071)]
DRIVER_TOES = [(-.46,-1.303,1.172),(-.27,-1.303,1.172)]
DRIVER_SHOULDERS = [(-.535,-.676,1.825),(-.185,-.676,1.825)]
DRIVER_LEFT_ELBOW = (-.570,-.600,1.552)
DRIVER_GRIP = (-.588,-.967,1.64)
DRIVER_RIGHT_ELBOW = (-.107,-.580,1.540)
DRIVER_GEAR_HAND = (0,-.904,1.565)
DRIVER_HEAD = (-SEAT_X,-.635,2.025)
COCKPIT_EYE = (-SEAT_X,-.71,2.03)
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
assert .25 < SEAT_CUSHION_TOP - FRONT_FLOOR_Z < .36
assert front_headliner_z(DRIVER_HEAD[1]-.10) - (DRIVER_HEAD[2]+.12) > .07
# Knee front surface remains behind the compact low switch console.
assert DRIVER_KNEES[0][1]-.072 > -1.23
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
cube("Rear cargo floor",(0,.72,1.095),(1.22,1.47,.07),black,.016)
cube("Front to rear floor riser",(0,-.015,1.076),(1.22,.065,.09),hullmat,.008)
for side in [-1,1]:
    cube("Footwell inner wall",(side*.62,-.80,1.32),(.045,1.25,.58),lining,.012)
    cube("Rear lower inner wall",(side*.62,.72,1.36),(.045,1.47,.50),lining,.012)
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
for side in [-1,1]:
    x0=side*.64;x1=side*.75
    frontplate("Front outer pillar",[(x0,.99),(x1,.99),(side*.69,2.09),(x0,2.09)],black)
    plate("Rear corner pillar",[(side*.64,1.57,1.04),(side*.75,1.57,1.04),(side*.75,1.57,2.24),(side*.64,1.57,2.36)],(0,1,0),.04,black,.008)
frontplate("Upper front door frame",[(-.69,2.104),(.69,2.104),(.65,2.132),(-.65,2.132)],paint_dark)
frontplate("Lower front sill",[(-.66,.96),(.66,.96),(.66,1.065),(-.66,1.065)],black)
cube("Rear threshold",(0,1.60,1.065),(1.34,.09,.13),black)
cube("Rear header",(0,1.57,2.30),(1.35,.075,.14),paint)
assembly("cabin_shell",before)

# Front lower door (incl. lamps) and separately pivoted glazed upper hatch.
before=snapshot()
frontplate("Lower access hatch",[(-.625,1.075),(.625,1.075),(.625,1.555),(-.625,1.555)],paint_dark,.028,.045,.009)
frontplate("Inset hatch panel",[(-.41,1.12),(.41,1.12),(.41,1.50),(-.41,1.50)],paint,.055,.022,.005)
for side in [-1,1]:
    x=side*.50;z=1.44
    cube("Headlamp housing",(x,fy(z)-.055,z),(.211,.075,.125),black,.015,(-math.atan(.31),0,0))
    cube("Headlamp clear lens",(x,fy(z)-.101,z),(.175,.025,.089),white,.009,(-math.atan(.31),0,0))
    for off in [-.051,0,.051]:
        cube("Headlamp lens divider",(x+off,fy(z)-.117,z),(.005,.008,.077),steel,.001,(-math.atan(.31),0,0))
    cube("Door hinge",(side*.29,fy(1.09)-.075,1.09),(.15,.06,.05),steel,.009)
    tube("Hinge pin",(side*.29-.085,fy(1.09)-.108,1.09),(side*.29+.085,fy(1.09)-.108,1.09),.015,black)
polyline("Hatch handle",[(.0,fy(1.43)-.08,1.50),(.0,fy(1.43)-.14,1.50),(.0,fy(1.35)-.14,1.34),(.0,fy(1.35)-.08,1.34)],.017,black)
# Factory drop-front entry door: a simple inner steel panel and two
# shallow horizontal step/grab channels. They move with the door.
# Keep the existing exterior hatch outline, lamps and hinge.
frontplate("Inner hatch metal liner",[(-.58,1.10),(.58,1.10),(.58,1.53),(-.58,1.53)],steel,-.023,.024,.004)
# Close the hatch-to-pillar seam with a compressed inner gasket, instead
# of leaving visible daylight through the closed-door edges.
for side in [-1,1]:
    x0,x1=sorted((side*.607,side*.655))
    frontplate("Inner hatch side seal",[(x0,1.075),(x1,1.075),(x1,1.555),(x0,1.555)],trim,-.016,.025,.002)
frontplate("Inner hatch lower seal",[(-.64,1.055),(.64,1.055),(.64,1.095),(-.64,1.095)],trim,-.012,.025,.002)
for z in [1.24,1.43]:
    # Continuous formed channels, no ladder-like rows of raised blocks.
    cube("Folded hatch channel",(0,fy(z)+.050,z),(.47,.055,.025),black,.005,
         (math.radians(-17),0,0))
for x in [-.52,.52]:
    cube("Interior door latch",(x,fy(1.49)+.047,1.49),(.07,.06,.045),black,.006)
for x in [-.55,.55]:
    for z in [1.15,1.49]:
        cylinder("Door liner fastener",(x,fy(z)+.041,z),.008,.005,black,(0,1,-.31),12,.001)
assembly("door_front_lower",before,(0,fy(1.09)-.065,1.09))

before=snapshot()
zl,zh=1.56,2.104
frontplate("Outer window bottom",[(-.64,zl),(.64,zl),(.64,zl+.026),(-.64,zl+.026)],black,.027)
frontplate("Outer window top",[(-.64,zh-.022),(.64,zh-.022),(.64,zh),(-.64,zh)],black,.027)
for side in [-1,1]:
    x0,x1=sorted((side*.64,side*.615))
    frontplate("Glazing side seal",[(x0,zl),(x1,zl),(x1,zh),(x0,zh)],black,.027)
frontplate("Clear full-width windshield",[(-.615,zl+.026),(.615,zl+.026),(.615,zh-.022),(-.615,zh-.022)],glass,.035,.005,.001)
# Park wipers near the bottom seal in the default view.
for x in [-.31,.31]:
    tube("Wiper arm",(x-.13,fy(1.59)-.065,1.59),(x+.10,fy(1.64)-.065,1.64),.006,black)
    tube("Wiper blade",(x-.07,fy(1.635)-.070,1.635),(x+.18,fy(1.66)-.070,1.66),.007,black)
for x in [-.37,.37]:
    cube("Window hinge",(x,fy(zh)-.05,zh),(.09,.046,.026),steel,.004)
assembly("door_front_upper",before,(0,fy(zh)-.03,zh))

# Rear access door, rear window, latch and lamp assemblies.
before=snapshot()
def rearplate(name,xz,mat,offset=.025,thick=.027):
    return plate(name,[(x,1.57+offset,z) for x,z in xz],(0,1,0),thick,mat,.005)
rearplate("Rear lower door",[(-.62,1.12),(.62,1.12),(.62,1.82),(-.62,1.82)],paint_dark)
for x in [-.38,0,.38]:
    cube("Pressed rear reinforcement",(x,1.625,1.47),(.045,.037,.58),paint,.011)
rearplate("Rear glazing bottom rail",[(-.62,1.82),(.62,1.82),(.62,1.87),(-.62,1.87)],black)
rearplate("Rear glazing top rail",[(-.62,2.23),(.62,2.23),(.62,2.28),(-.62,2.28)],black)
for x0,x1 in [(-.62,-.565),(.565,.62)]:
    rearplate("Rear glazing side rail",[(x0,1.85),(x1,1.85),(x1,2.25),(x0,2.25)],black)
rearplate("Dark rear window",[(-.565,1.87),(.565,1.87),(.565,2.23),(-.565,2.23)],glass,.033,.009)
for z in [1.24,2.13]:
    cube("Rear external hinge",(-.615,1.63,z),(.16,.049,.043),steel,.005)
polyline("Rear pull handle",[(.50,1.63,1.55),(.50,1.70,1.55),(.50,1.70,1.69),(.50,1.63,1.69)],.014,black)
assembly("door_rear",before,(-.62,1.605,1.12))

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
    x=side*SEAT_X
    # The low seats sit on a continuous under-seat equipment plinth;
    # adjustable rails, a padded bucket seat and a slightly reclined
    # integral backrest match the catalogue's two separate front seats.
    cube("Seat pedestal",(x,(SEAT_Y + SEAT_ADVANCE),1.116),(.43,.43,.122),black,.016)
    for dx in [-.135,.135]:
        cube("Seat slide rail",(x+dx,(SEAT_Y + SEAT_ADVANCE),1.195),(.035,.43,.028),steel,.004)
    cube("Seat cushion base",(x,(SEAT_Y + SEAT_ADVANCE),1.228),(.45,.46,.085),dashmat,.022)
    cube("Seat cushion",(x,(SEAT_Y + SEAT_ADVANCE),1.253),(.435,.45,.074),seatmat,.032)
    for dx in [-.174,.174]:
        cube("Cushion side bolster",(x+dx,(SEAT_Y + SEAT_ADVANCE),1.280),(.083,.41,.075),seatmat,.032)
    # Integrated high back, no oversized separate headrest. The tapered
    # silhouette is shaped by the narrow shoulder zone and side bolsters.
    lean=math.radians(-12)
    cube("Backrest shell",(x,-.285,1.595),(.43,.095,.64),dashmat,.038,(lean,0,0))
    cube("Backrest pad",(x,-.331,1.598),(.396,.087,.60),seatmat,.040,(lean,0,0))
    for dx in [-.163,.163]:
        cube("Backrest side bolster",(x+dx,-.371,1.574),(.088,.064,.49),seatmat,.028,(lean,0,0))
    cube("Upper backrest pad",(x,-.251,1.885),(.30,.078,.115),seatmat,.036,(lean,0,0))
    # Small belt fittings remain out of the default eye and knee space.
    cube("Seat belt shoulder guide",(x+side*.21,-.276,1.83),(.046,.036,.053),black,.006)
    plate("Seat belt webbing",[(x+side*.214,-.300,1.83),(x+side*.174,-.300,1.83),
          (x+side*.165,-.405,1.29),(x+side*.207,-.405,1.29)],(0,-1,0),.004,beltmat,.001)
    cube("Seat belt buckle",(x-side*.216,-.375,1.33),(.034,.04,.063),black,.008)
    cube("Buckle release",(x-side*.216,-.375,1.365),(.023,.026,.008),red,.002)

# Move each complete seat, its rails, bolsters and belt fittings together.
# Extend the pedestal down to the original floor as the cushion rises.
for obj in snapshot()-seat_before:
    obj.location.y -= SEAT_ADVANCE
    obj.location.z += SEAT_RISE
for side in [-1,1]:
    cube("Seat pedestal riser",(side*SEAT_X,SEAT_Y,1.081),(.36,.38,.052),black,.008)

# Four small round instruments on the overhead driver's pod (manual p.20).
# Panel top follows the roof; the gauges stay above the main sightline.
cube("Overhead instrument enclosure",(-.385,-1.035,2.139),(.365,.092,.073),dashmat,.010)
cube("Overhead instrument face",(-.385,-.983,2.139),(.353,.019,.071),black,.006)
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
for i,name in enumerate(["Hour meter","Voltmeter","Fuel","Temperature"]):
    dial(name,-.514+i*.086,-.965,2.139,.027)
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

# Narrow centre panel between the seats: gear stick toward the front,
# ignition/battery controls and handbrake behind it (manual p.21).
centre_before=snapshot()
cube("Centre equipment console",(0,-.512,1.185),(.225,.52,.25),dashmat,.014)
cube("Centre upper control panel",(0,-.512,1.318),(.211,.49,.024),black,.006)
# Rubber gearbox gaiter: stacked tapered rounded profiles, not a long stem.
for i,(w,d) in enumerate([(.095,.105),(.081,.091),(.065,.073),(.045,.054),(.029,.033)]):
    cube("Gear selector gaiter",(0,-.688,1.34+i*.014),(w,d,.020),gripmat,.006)
tube("Transmission lever",(0,-.688,1.40),(0,-.654,1.515),.008,steel,16)
joint("Gear selector knob",(0,-.654,1.515),.024,gripmat)
cube("Parking brake boot",(0,-.349,1.337),(.058,.093,.027),gripmat,.009)
tube("Handbrake shaft",(0,-.318,1.35),(0,-.421,1.417),.011,steel,16)
tube("Handbrake grip",(0,-.386,1.395),(0,-.472,1.447),.015,gripmat,20)
for x,y,mat in [(-.068,-.57,red),(.065,-.57,black),(.065,-.506,steel),(-.065,-.505,accent)]:
    cylinder("Centre panel control",(x,y,1.34),.013,.018,mat,(0,0,1),20,.003)
# Small storage/vent face under the leading edge of the seats as depicted
# in the manual; these are low, and do not fill the front entry landing.
cube("Driver underseat access",(-SEAT_X,-.804,1.13),(.35,.027,.090),hullmat,.004)
cube("Passenger underseat ventilation", (SEAT_X,-.804,1.13),(.30,.024,.087),gripmat,.004)
for i in range(6):
    cube("Ventilation grille slat",(SEAT_X,-.819,1.096+i*.013),(.26,.008,.003),steel,.001)
for z in [1.14,1.22]:
    cylinder("Heater round outlet",(0,-.78,z),.031,.011,black,(0,-1,0),24,.003)
    for dx in [-.014,0,.014]:
        cube("Heater vent vane",(dx,-.789,z),(.003,.004,.044),steel,.001)

for obj in snapshot()-centre_before:
    obj.location.y -= SEAT_ADVANCE
    obj.location.z += SEAT_RISE
# Fill the newly raised under-console support, retaining an open landing.
cube("Centre lower console support",(0,-.512-SEAT_ADVANCE,1.085),(.205,.48,.06),black,.006)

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
    cube("Rear storage bench base",(x,.685,1.237),(.342,1.51,.214),dashmat,.010)
    cube("Rear shelf aluminium frame",(x,.685,1.353),(.360,1.54,.035),steel,.006)
    cube("Rear bench cushion",(x,.685,1.398),(.324,1.49,.066),seatmat,.019)
    for y in [-.02,1.36]:
        cube("Rear storage latch",(x-side*.184,y,1.312),(.022,.050,.035),black,.004)
    cube("Rear padded side bolster",(side*.662,.685,1.60),(.075,1.49,.25),seatmat,.023)
    tube("Rear side grab rail",(side*.687,-.03,1.756),(side*.687,1.40,1.756),.012,black)
# Power unit enclosure behind the front seats: flat service cover and
# a remaining aft passage between the rear storage shelves.
cube("Engine service enclosure",(0,.116,1.306),(.49,.33,.352),dashmat,.018)
cube("Engine service cover",(0,.116,1.49),(.47,.31,.027),black,.008)
for x in [-.17,.17]:
    cube("Engine cover latch",(x,.28,1.49),(.052,.031,.018),steel,.004)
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
bpy.ops.object.select_all(action="SELECT")
bpy.context.view_layer.objects.active=root
args.output.parent.mkdir(parents=True,exist_ok=True)
bpy.ops.export_scene.gltf(filepath=str(args.output.resolve()),export_format="GLB",
                          use_selection=True,export_yup=True,export_extras=True,
                          export_materials="EXPORT",export_animations=False)
if args.blend:
    args.blend.parent.mkdir(parents=True,exist_ok=True)
    bpy.ops.wm.save_as_mainfile(filepath=str(args.blend.resolve()))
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
                 "door_rear","exterior_fittings","wheel_FL","wheel_FR","wheel_RL","wheel_RR"):
        bpy.data.objects[name].hide_render=True
    cam.data.type="ORTHO";cam.data.ortho_scale=2.12
    cam.location=(-4,-.79,1.60)
    look(cam,(-SEAT_X,-.79,1.60))
    scene.render.filepath=str((args.preview/"ergonomic-fit.png").resolve())
    bpy.ops.render.render(write_still=True)
