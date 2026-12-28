#!/usr/bin/env python3
"""Build original SHERP-inspired vehicle geometry with Blender 4.3+.
Run: blender -b --python tools/vehicle-models/generate_sherp.py -- --output assets/vehicles/sherp.glb
Optional: --blend editable.blend --preview preview-directory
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
# Front seating position is shared by the seats, tracks and preview eye.
# The Render cockpit camera uses the corresponding GLB +Z offset.
FRONT_SEAT_ADVANCE = .20
COCKPIT_EYE = (-.39, -.30-FRONT_SEAT_ADVANCE, 1.93)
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
# Separate footwell from the raised rear cargo/bench platform.
cube("Front footwell floor",(0,-.84,1.02),(1.22,1.34,.070),black,.014)
cube("Rear cargo floor",(0,.72,1.59),(1.34,1.47,.075),black,.02)
cube("Front to rear floor riser",(0,-.015,1.315),(1.22,.065,.51),hullmat,.012)
for side in [-1,1]:
    cube("Footwell inner wall",(side*.62,-.80,1.32),(.045,1.25,.58),lining,.012)
    cube("Front seat rail",(side*.43,-.32-FRONT_SEAT_ADVANCE,1.115),(.31,.44,.12),black,.014)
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
    sideplate("Equipment/passenger side wall",[(-.30,1.65),(1.53,1.65),(1.53,2.22),(1.0,2.32),(-.30,2.24)])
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
    # Original simple, non-branded accent panels.
    sideplate("Dark panel stripe",[(.03,1.72),(1.45,1.72),(1.45,1.80),(.03,1.80)],black,side*.778,.008,.002)
    sideplate("Safety marker stripe",[(.13,1.82),(.52,1.82),(.45,1.86),(.08,1.86)],accent,side*.782,.006,.001)
    # Flushed vent at rear side.
    sideplate("Service access cover",[(.76,1.88),(1.38,1.88),(1.38,2.14),(.76,2.14)],paint_dark,side*.778,.016)
    for z in np.linspace(1.94,2.09,5):
        cube("Vent slot",(side*.794,1.06,float(z)),(.012,.43,.014),black,.005)
    for y,z in [(-.30,1.70),(-.30,2.17),(1.45,1.70),(1.45,2.16),(.80,1.91),(1.34,1.91),(.80,2.11),(1.34,2.11)]:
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
# The inner face of the lowered front hatch doubles as a boarding step.
# In the closed position the plain steel treads and compact side rails fold
# with the existing door assembly; no geometry spans the central aisle.
frontplate("Inner hatch liner",[(-.58,1.10),(.58,1.10),(.58,1.53),(-.58,1.53)],black,-.023,.024,.004)
for x in [-.27,.27]:
    tube("Door ladder side rail",(x,fy(1.13)+.061,1.13),(x,fy(1.51)+.061,1.51),.019,steel)
for z in [1.18,1.33,1.48]:
    # One uninterrupted textured metal tread, not a row of separate keys.
    cube("Folded boarding tread",(0,fy(z)+.085,z),(.51,.105,.032),steel,.007)
for x in [-.52,.52]:
    cube("Interior door latch",(x,fy(1.49)+.047,1.49),(.07,.06,.045),steel,.006)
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

# Cab: two separate seats, low driver-side dashboard, clear centre
# entrance and realistic-scale hand and foot controls.
before=snapshot()
seat_objects_before=snapshot()
for side in [-1,1]:
    x=side*.39
    cube("Seat pedestal",(x,-.32,1.145),(.30,.35,.15),black,.022)
    cube("Seat slide rail",(x-.105,-.32,1.22),(.035,.38,.025),steel,.004)
    cube("Seat slide rail",(x+.105,-.32,1.22),(.035,.38,.025),steel,.004)
    cube("Seat cushion",(x,-.33,1.272),(.41,.44,.10),seatmat,.035)
    for dx in [-.155,.155]:
        cube("Cushion side bolster",(x+dx,-.33,1.30),(.075,.40,.09),seatmat,.035)
    cube("Seat back",(x,-.098,1.59),(.40,.10,.51),seatmat,.04,(math.radians(-9),0,0))
    cube("Head restraint",(x,-.055,1.90),(.23,.095,.15),seatmat,.032)
    for dx in [-.065,.065]:
        tube("Head restraint post",(x+dx,-.07,1.82),(x+dx,-.055,1.87),.009,steel)
    # Belt lies against the side of the seat, not across the camera or aisle.
    cube("Seat belt shoulder guide",(x+side*.20,-.085,1.82),(.045,.037,.07),black,.005)
    plate("Seat belt webbing",[(x+side*.19,-.138,1.82),(x+side*.147,-.138,1.82),
          (x+side*.13,-.17,1.32),(x+side*.173,-.17,1.32)],(0,-1,0),.005,beltmat,.001)
    cube("Seat belt buckle",(x-side*.19,-.21,1.34),(.04,.04,.065),black,.006)
    cube("Buckle release",(x-side*.19,-.21,1.376),(.027,.027,.009),red,.002)
# Translate the entire front seat assemblies (including belts and rails)
# forward as a unit. The rear benches and foot pedals remain unchanged.
for o in snapshot()-seat_objects_before:
    o.location.y -= FRONT_SEAT_ADVANCE
# No dashboard or controls across the access hatch. Driver can see over
# the console and between the levers; passenger can reach a small grab bar.
cube("Driver console body",(-.425,-1.205,1.515),(.37,.23,.22),dashmat,.024)
cube("Driver instrument face",(-.425,-1.078,1.593),(.355,.035,.12),black,.008,
     (math.radians(-12),0,0))
for x,z,r in [(-.535,1.607,.034),(-.455,1.607,.034),(-.370,1.608,.027),(-.305,1.608,.022)]:
    cylinder("Gauge bezel",(x,-1.05,z),r+.004,.012,steel,(0,1,0),32,.002)
    cylinder("Gauge face",(x,-1.04,z),r,.008,dialmat,(0,1,0),32,.001)
    for k in range(9):
        ang=math.radians(-130+32.5*k)
        a=(x+math.sin(ang)*r*.77,-1.034,z+math.cos(ang)*r*.77)
        b=(x+math.sin(ang)*r*.91,-1.034,z+math.cos(ang)*r*.91)
        tube("Gauge graduation",a,b,.0009,markmat,6)
    tube("Gauge needle",(x,-1.033,z),(x-r*.45,-1.033,z+r*.57),.0014,accent,8)
    cylinder("Gauge hub",(x,-1.032,z),.004,.003,steel,(0,1,0),12,.001)
for i,x in enumerate([-.55,-.49,-.43,-.37,-.31]):
    cylinder("Warning light",(x,-1.052,1.551),.007,.008,[red,amber,accent,amber,red][i],(0,1,0),12,.001)
for x in [-.54,-.48,-.42]:
    cylinder("Console switch",(x,-1.078,1.505),.009,.014,black,(0,1,0),12,.002)
cube("Passenger small utility shelf",(.43,-1.23,1.54),(.36,.20,.060),dashmat,.012)
polyline("Passenger grab handle",[(.24,-1.26,1.63),(.24,-1.19,1.63),(.59,-1.19,1.63),(.59,-1.26,1.63)],.012,gripmat)
# Hand levers: shafts roughly 14 mm diameter, 90 mm grips. Place their
# pivots ahead of the driver, with the grips near lap/waist level.
lever_objects_before=snapshot()
for x in [-.505,-.285]:
    cube("Steering lever pedestal",(x,-.775,1.125),(.105,.14,.14),black,.012)
    cylinder("Steering lever pivot",(x,-.775,1.205),.036,.025,gripmat,(0,0,1),20,.004)
    a=(x,-.775,1.21); b=(x,-.82,1.585); c=(x,-.84,1.675)
    tube("Steering lever shaft",a,b,.008,steel,16)
    tube("Steering lever grip",b,c,.016,gripmat,20)
    joint("Steering grip rounded end",c,.016,gripmat)
    for z in np.linspace(1.60,1.655,4):
        cylinder("Grip rib",(x,-.82-(float(z)-1.585)*.22,float(z)),.017,.006,trim,(0,-.22,1),16,.001)
# Keep the hand levers ahead of the moved seat cushions, with clearance
# from the fixed dashboard and pedals.
for o in snapshot()-lever_objects_before:
    o.location.y -= .14
# Manual gearbox selector, low and immediately inboard of the driver seat.
gear_y = -.56-FRONT_SEAT_ADVANCE
cube("Gear selector base",(-.20,gear_y,1.12),(.11,.14,.12),black,.012)
tube("Transmission lever",(-.20,gear_y,1.18),(-.19,gear_y,1.49),.008,steel)
joint("Gear selector knob",(-.19,gear_y,1.49),.024,gripmat)
for x,label in [(-.54,"Clutch"),(-.32,"Accelerator")]:
    tube(label+" pedal arm",(x,-1.23,1.075),(x,-1.11,1.175),.012,steel)
    cube(label+" pedal",(x,-1.10,1.185),(.075,.025,.13),gripmat,.006,(math.radians(-25),0,0))
    for z in [1.155,1.185,1.215]:
        cube(label+" pedal rib",(x,-1.081,z),(.063,.008,.008),black,.002)
# Interior grab rails and non-slip entry landing.
for side in [-1,1]:
    x=side*.60
    polyline("Doorway handrail",[(x,-1.40,1.54),(x,-1.36,1.70),(x,-1.29,1.94)],.012,gripmat)
for y in np.linspace(-1.42,-.19,18):
    cube("Footwell anti-slip rib",(0,float(y),1.06),(1.14,.015,.008),trim,.001)
# Inner lining against the cabin roof (same exterior surface/outline).
plate("Front headliner",[(-.62,-1.29,2.102),(.62,-1.29,2.102),(.62,-.28,2.404),(-.62,-.28,2.404)],(0,-.32,.94),.010,lining,.002)
plate("Rear headliner",[(-.62,-.28,2.406),(.62,-.28,2.406),(.62,1,2.406),(-.62,1,2.406)],(0,0,1),.010,lining,.002)
for x in [-.48,.48]:
    cube("Rear bench cushion",(x,.81,1.72),(.34,1.01,.14),seatmat,.035)
    cube("Rear bench back",(x+math.copysign(.13,x),.81,1.92),(.12,1.01,.30),seatmat,.03)
assembly("interior",before)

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
