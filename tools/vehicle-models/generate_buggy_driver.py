"""Generate a seated, helmeted expedition buggy driver in GLB metric axes.
Run: blender -b -P tools/vehicle-models/generate_buggy_driver.py -- assets/vehicles/buggy-driver.glb
"""
import sys
import bpy
from mathutils import Vector

bpy.ops.object.select_all(action='SELECT')
bpy.ops.object.delete(use_global=False)
def point(p):
    # glTF export maps Blender (X,Y,Z) to (X,Z,-Y).
    return Vector((p[0],-p[2],p[1]))
def material(name,color,roughness=.65):
    m=bpy.data.materials.new(name); m.diffuse_color=(*color,1)
    m.use_nodes=True
    bs=m.node_tree.nodes.get('Principled BSDF')
    bs.inputs['Base Color'].default_value=(*color,1)
    bs.inputs['Roughness'].default_value=roughness
    return m
fabric=material('Slate riding jacket',(.11,.15,.17))
pants=material('Dark riding trousers',(.065,.075,.08))
pads=material('Anthracite protective panels',(.035,.042,.045))
helmet=material('Sand helmet',(.59,.53,.42),.38)
visor=material('Smoked visor',(.035,.055,.061),.22)
boot=material('Boot and gloves',(.028,.032,.035))
accent=material('Jacket seam',(.25,.28,.29))
def finish(obj,name,m):
    obj.name=name;obj.data.materials.append(m)
    for p in obj.data.polygons:p.use_smooth=True
    return obj
def oval(name,c,r,m,axis=None):
    bpy.ops.mesh.primitive_uv_sphere_add(segments=24,ring_count=14,location=point(c))
    obj=bpy.context.object
    # r contains (right, up, forward) radii.
    obj.scale=(r[0],r[2],r[1])
    if axis is not None:
        obj.rotation_euler=point(axis).to_track_quat('Z','Y').to_euler()
    return finish(obj,name,m)
def limb(name,a,b,width,depth,m):
    va,vb=point(a),point(b)
    bpy.ops.mesh.primitive_uv_sphere_add(segments=20,ring_count=12,location=(va+vb)*.5)
    ob=bpy.context.object
    ob.rotation_euler=(vb-va).to_track_quat('Z','Y').to_euler()
    ob.scale=(width,depth,(vb-va).length*.5+min(width,depth)*.63)
    return finish(ob,name,m)

# Left seat, top at 0.74 m; the eyes 0.78 m above it (MapGlobeBuggyEye in
# AOWIS-GUI-Render uses the same place). Feet in footwell, both hands on the wheel.
# Coordinate values: GLB right/up/forward metres.
x=-.34
oval('Pelvis on seat',(x,.82,-.10),(.16,.095,.13),pants)
limb('Driver jacket',(x,.88,-.14),(x,1.29,-.215),.19,.114,fabric)
oval('Shoulder panel',(x,1.27,-.22),(.17,.089,.109),fabric)
oval('Driver collar',(x,1.370,-.205),(.085,.068,.083),pads)
oval('Helmet',(x,1.50,-.20),(.112,.147,.13),helmet)
oval('Visor',(x,1.524,-.095),(.104,.069,.042),visor)
oval('Chin guard',(x,1.428,-.103),(.087,.057,.058),helmet)
for side in (-1,1):
    label='Left' if side<0 else 'Right'
    hip=(x+side*.105,.815,-.07)
    knee=(x+side*.105,.825,.235)
    ankle=(x+side*.105,.555,.33)
    shoulder=(x+side*.16,1.265,-.205)
    elbow=(x+side*.16,1.040,-.02)
    hand=(x+side*.145,1.115,.235)
    limb(label+' thigh',hip,knee,.086,.084,pants)
    oval(label+' knee protection',knee,(.075,.071,.074),pads)
    limb(label+' shin',knee,ankle,.063,.071,pants)
    oval(label+' boot',(x+side*.105,.535,.37),(.066,.06,.12),boot)
    oval(label+' shoulder',shoulder,(.078,.080,.080),pads)
    limb(label+' upper arm',shoulder,elbow,.060,.064,fabric)
    limb(label+' forearm',elbow,hand,.055,.057,fabric)
    oval(label+' glove',hand,(.05,.045,.054),boot)
bpy.ops.export_scene.gltf(filepath=sys.argv[sys.argv.index('--')+1],export_format='GLB',export_normals=True,export_materials='EXPORT')
