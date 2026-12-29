"""Generate a posed, helmeted AOWIS motorcycle dummy in the bike's metric axes.
Run: blender -b -P tools/vehicle-models/generate_motorbike_rider.py -- assets/vehicles/motorbike-rider.glb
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
# Seat top ~0.94 m. Torso is slightly forward, shoulders relaxed.
oval('Pelvis on saddle',(0,1.015,-.48),(.18,.115,.145),pants)
limb('Riding jacket',(0,1.075,-.45),(0,1.43,-.24),.225,.125,fabric)
oval('Back protector',(0,1.27,-.49),(.17,.18,.065),pads)
oval('Jacket collar',(0,1.47,-.23),(.105,.075,.10),pads)
oval('Helmet',(0,1.61,-.19),(.122,.153,.143),helmet)
oval('Visor',(0,1.635,-.075),(.111,.077,.055),visor)
oval('Chin guard',(0,1.535,-.08),(.092,.061,.071),helmet)
for side in (-1,1):
    label='Left' if side<0 else 'Right'
    hip=(side*.12,1.02,-.48); knee=(side*.25,.76,-.07); ankle=(side*.26,.49,-.35)
    shoulder=(side*.19,1.395,-.25); elbow=(side*.36,1.20,.005); hand=(side*.39,1.25,.36)
    limb(label+' thigh',hip,knee,.10,.10,pants)
    oval(label+' knee protection',knee,(.09,.088,.10),pads)
    limb(label+' shin',knee,ankle,.073,.077,pants)
    oval(label+' boot',(side*.27,.49,-.26),(.065,.075,.15),boot)
    oval(label+' shoulder',shoulder,(.10,.10,.10),pads)
    limb(label+' upper arm',shoulder,elbow,.072,.077,fabric)
    oval(label+' elbow protector',elbow,(.074,.070,.075),pads)
    limb(label+' forearm',elbow,hand,.061,.061,fabric)
    oval(label+' glove',hand,(.052,.048,.067),boot)
bpy.ops.export_scene.gltf(filepath=sys.argv[sys.argv.index('--')+1],export_format='GLB',export_normals=True,export_materials='EXPORT')
