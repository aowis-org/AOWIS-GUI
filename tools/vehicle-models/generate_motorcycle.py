#!/usr/bin/env python3
"""Original AOWIS heavy adventure motorcycle. Run with Blender 4.3+:
blender -b -t 8 -P generate_motorcycle.py -- --output-dir ./output
No external models, textures or renderer dependencies other than Blender.
This is a visual asset, not a motorcycle engineering model.
"""
import bpy
import math
import argparse
import sys
import json
from pathlib import Path
from mathutils import Vector, Matrix, Euler
from math import sin, cos, pi, sqrt

parser=argparse.ArgumentParser()
parser.add_argument("--output-dir",default="output")
parser.add_argument("--no-render",action="store_true")
parser.add_argument("--samples",type=int,default=32)
parser.add_argument("--view",choices=['all','front','side','rear'],default='all')
args=parser.parse_args(sys.argv[sys.argv.index("--")+1:] if "--" in sys.argv else [])
OUT=Path(args.output_dir).resolve()
OUT.mkdir(parents=True,exist_ok=True)
bpy.ops.object.select_all(action="SELECT")
bpy.ops.object.delete(use_global=False)
for block in bpy.data.materials:
    bpy.data.materials.remove(block)

SCENE=bpy.context.scene
SCENE.unit_settings.system="METRIC"
SCENE.unit_settings.length_unit="METERS"
ASSET=bpy.data.collections.new("MOTORCYCLE | Original expedition motorcycle")
SCENE.collection.children.link(ASSET)
STUDIO=bpy.data.collections.new("STUDIO | Preview only")
SCENE.collection.children.link(STUDIO)

def move_collection(obj,coll):
    for old in list(obj.users_collection):
        old.objects.unlink(obj)
    coll.objects.link(obj)
    return obj

def mat(name, rgb, rough=.42, metal=0, coat=0, emission=None, transmission=0):
    m=bpy.data.materials.new(name)
    m.diffuse_color=(*rgb,1)
    m.use_nodes=True
    p=m.node_tree.nodes.get('Principled BSDF')
    p.inputs['Base Color'].default_value=(*rgb,1)
    p.inputs['Roughness'].default_value=rough
    p.inputs['Metallic'].default_value=metal
    p.inputs['Coat Weight'].default_value=coat
    p.inputs['Transmission Weight'].default_value=transmission
    if emission:
        p.inputs['Emission Color'].default_value=(*rgb,1)
        p.inputs['Emission Strength'].default_value=emission
    return m

SAND=mat('01 Desert sand | satin paint',(.43,.34,.21),.34,.31,.25)
SAND_L=mat('02 Warm stone | accent paint',(.57,.48,.32),.39,.24,.14)
BLACK=mat('03 Anthracite | powder coated frame',(.038,.044,.046),.39,.65)
PLASTIC=mat('04 Graphite | molded trim',(.028,.031,.033),.47,.05)
RUBBER=mat('05 Rubber | sidewall',(.018,.021,.022),.66)
TREAD=mat('06 Rubber | tread',(.027,.030,.031),.72)
SEAT=mat('07 Charcoal | upholstery',(.035,.040,.041),.75)
SEAM=mat('08 Upholstery seam',(.10,.105,.10),.73)
ALUM=mat('09 Brushed aluminum',(.48,.50,.50),.29,.87)
DARKMET=mat('10 Cast engine alloy',(.14,.155,.16),.43,.78)
STEEL=mat('11 Machined stainless',(.63,.66,.67),.23,.9)
TITAN=mat('12 Exhaust titanium',(.37,.33,.28),.32,.82)
GOLD=mat('13 Fork anodized bronze',(.42,.28,.10),.28,.72)
RED=mat('14 Tail lamp | deep red',(.49,.012,.008),.25,.1,.4,emission=.24)
AMBER=mat('15 Indicator | amber',(.8,.24,.025),.24,.15,.3,emission=.22)
LIGHT=mat('16 Headlamp | neutral optical white',(.8,.87,.9),.18,.24,.25,emission=.65)
GLASS=mat('17 Windscreen | neutral smoked polycarbonate',(.37,.48,.53),.14,.0,.2,transmission=.90)
MIRROR=mat('18 Mirror coated glass',(.55,.65,.70),.08,.94)
SCREEN=mat('19 Instrument display',(.045,.092,.11),.25,.08,.2,emission=.24)
LCD=mat('20 Display graphics',(.58,.8,.86),.32,0,emission=.8)
BLUE=mat('21 Accent | desaturated petrol blue',(.059,.16,.18),.38,.33,.14)
CHAIN=mat('22 Drive chain',(.18,.18,.16),.37,.85)
DARKRIM=mat('23 Graphite | wheel alloy',(.066,.077,.081),.35,.8)

def root(name,pos=(0,0,0),parent=None,axis=None):
    e=bpy.data.objects.new(name,None)
    ASSET.objects.link(e)
    e.empty_display_type='ARROWS'
    e.empty_display_size=.10
    world=Matrix.Translation(Vector(pos))
    if axis is not None:
        world=world @ Vector(axis).normalized().to_track_quat('Z','Y').to_matrix().to_4x4()
    if parent: e.parent=parent
    e.matrix_world=world
    bpy.context.view_layer.update()
    return e

R=0.365
RR=0.349
F=Vector((.805,0,R))
B=Vector((-.795,0,RR))
STEM=Vector((.418,0,1.145))
AXIS=Vector((-.43,0,.90)).normalized()
CHASSIS=root('00 CHASSIS | origin at ground center')
STEER=root('10 STEERING | local Z steering axis',STEM,CHASSIS,AXIS)
FORK=root('11 FRONT_SUSPENSION | local Z fork axis',(.713,0,.55),STEER,AXIS)
FW=root('12 FRONT_WHEEL | local Y axle',F,FORK)
SWING=root('20 REAR_SWINGARM | local Y pivot',(-.35,0,.49),CHASSIS)
RW=root('21 REAR_WHEEL | local Y axle',B,SWING)
STAND=root('30 SIDE_STAND | folded',(-.34,-.235,.32),CHASSIS)
G=CHASSIS

def finish(obj,name,m,smooth=False,group=None):
    obj.name=name
    if m: obj.data.materials.append(m)
    move_collection(obj,ASSET)
    if smooth:
        for p in obj.data.polygons: p.use_smooth=True
    world=obj.matrix_basis.copy()
    obj.parent=group or G
    obj.matrix_world=world
    return obj

def mesh(name,verts,faces,m,smooth=False,group=None):
    me=bpy.data.meshes.new(name)
    me.from_pydata(verts,[],faces)
    me.update()
    # Consistent outward normals, including custom closed profiles.
    import bmesh
    bm=bmesh.new()
    bm.from_mesh(me)
    bmesh.ops.recalc_face_normals(bm,faces=list(bm.faces))
    bm.to_mesh(me)
    bm.free()
    obj=bpy.data.objects.new(name,me)
    ASSET.objects.link(obj)
    if m: me.materials.append(m)
    if smooth:
        for p in me.polygons: p.use_smooth=True
    obj.parent=group or G
    obj.matrix_parent_inverse=(group or G).matrix_world.inverted()
    return obj

def bevel(obj,width=.008,segments=3):
    mod=obj.modifiers.new('Machined edge radius','BEVEL')
    mod.width=width
    mod.segments=segments
    mod.limit_method='ANGLE'
    mod.angle_limit=.42
    n=obj.modifiers.new('Weighted corner normals','WEIGHTED_NORMAL')
    n.keep_sharp=True
    return obj

def box(name,loc,dimensions,m,r=.006,rot=None,group=None):
    hx,hy,hz=(d/2 for d in dimensions)
    verts=[(-hx,-hy,-hz),(hx,-hy,-hz),(hx,hy,-hz),(-hx,hy,-hz),
           (-hx,-hy,hz),(hx,-hy,hz),(hx,hy,hz),(-hx,hy,hz)]
    M=(rot if isinstance(rot,Matrix) else Euler(rot).to_matrix()) if rot is not None else Matrix.Identity(3)
    verts=[tuple(Vector(loc)+M@Vector(v)) for v in verts]
    faces=[(0,3,2,1),(4,5,6,7),(0,1,5,4),(1,2,6,5),(2,3,7,6),(3,0,4,7)]
    ob=mesh(name,verts,faces,m,False,group)
    if r: bevel(ob,r,3)
    return ob

def cyl(name,a,b,r,m,n=24,r2=None,edge=0,group=None):
    a=Vector(a);b=Vector(b);d=b-a
    if d.length<1e-8: return
    q=d.normalized()
    u=q.cross(Vector((0,0,1) if abs(q.z)<.87 else (0,1,0))).normalized()
    v=q.cross(u)
    verts=[]
    for p,radius in [(a,r),(b,r if r2 is None else r2)]:
        for i in range(n):
            angle=2*pi*i/n
            verts.append(tuple(p+radius*(cos(angle)*u+sin(angle)*v)))
    faces=[(i,(i+1)%n,(i+1)%n+n,i+n) for i in range(n)]
    faces += [tuple(range(n-1,-1,-1)),tuple(n+i for i in range(n))]
    ob=mesh(name,verts,faces,m,False,group)
    for p in ob.data.polygons:
        if len(p.vertices)==4: p.use_smooth=True
    if edge: bevel(ob,edge,2)
    return ob

def sphere(name,loc,scale,m,group=None,seg=32,rings=16,rotation=None):
    bpy.ops.mesh.primitive_uv_sphere_add(segments=seg,ring_count=rings,radius=1,location=loc)
    ob=bpy.context.object
    ob.scale=scale
    if rotation: ob.rotation_euler=rotation
    bpy.ops.object.transform_apply(location=False,rotation=False,scale=True)
    return finish(ob,name,m,True,group)

def sweep(name,points,r,m,group=None,segments=12,radii=None,closed=False):
    """Tube with parallel-transport frame for clean bent steel tubing."""
    pts=[Vector(p) for p in points]
    verts=[]; faces=[]; u=None
    for i,p in enumerate(pts):
        before=pts[i-1] if i>0 else (pts[-1] if closed else p)
        after=pts[(i+1)%len(pts)] if i+1<len(pts) or closed else p
        d=(after-before).normalized()
        if u is None:
            seed=Vector((0,0,1)) if abs(d.z)<.87 else Vector((0,1,0))
            u=d.cross(seed).normalized()
        else:
            u=(u-d*u.dot(d)).normalized()
        v=d.cross(u)
        rr=radii[i] if radii else r
        for j in range(segments):
            theta=2*pi*j/segments
            verts.append(tuple(p+rr*(cos(theta)*u+sin(theta)*v)))
    end=len(pts) if closed else len(pts)-1
    for i in range(end):
        k=(i+1)%len(pts)
        for j in range(segments):
            l=(j+1)%segments
            faces.append((i*segments+j,i*segments+l,k*segments+l,k*segments+j))
    if not closed:
        faces.extend([tuple(range(segments-1,-1,-1)),tuple((len(pts)-1)*segments+j for j in range(segments))])
    return mesh(name,verts,faces,m,True,group)

def rounded_path(points,frac=.23,sub=5):
    """Rounded polyline corners by quadratic Bezier arcs."""
    ps=[Vector(p) for p in points]
    out=[ps[0]]
    for i in range(1,len(ps)-1):
        a,b,c=ps[i-1:i+2]
        p=b.lerp(a,frac);q=b.lerp(c,frac)
        for j in range(sub+1):
            t=j/sub
            out.append((1-t)**2*p+2*t*(1-t)*b+t*t*q)
    out.append(ps[-1])
    return out

def bent(name,points,r,m,group=None,segments=12,frac=.24):
    return sweep(name,rounded_path(points,frac),r,m,group,segments)

def loft(name,sections,m,n=32,exp=1.0,group=None,sub=1):
    """Transverse stations: (x, half-width, center height, half-height[, cross center y])."""
    verts=[];faces=[]
    def pow_signed(a): return math.copysign(abs(a)**exp,a)
    for sec in sections:
        x,w,z,h=sec[:4]
        yc=sec[4] if len(sec)>4 else 0
        for i in range(n):
            t=2*pi*i/n
            verts.append((x,yc+w*pow_signed(cos(t)),z+h*pow_signed(sin(t))))
    for j in range(len(sections)-1):
        for i in range(n):
            k=(i+1)%n
            faces.append((j*n+i,j*n+k,(j+1)*n+k,(j+1)*n+i))
    faces.extend([tuple(range(n-1,-1,-1)),tuple((len(sections)-1)*n+i for i in range(n))])
    ob=mesh(name,verts,faces,m,True,group)
    if sub:
        mod=ob.modifiers.new('Smooth sculpted transitions','SUBSURF')
        mod.levels=sub
        mod.render_levels=sub
    return ob

def radial_y(name,c,profile,m,group=None,n=80):
    """Lathed wheel/brake/rim surface; profile stores (side offset y, radius)."""
    x,y,z=c;verts=[];faces=[]
    for a,r in profile:
        for i in range(n):
            t=2*pi*i/n
            verts.append((x+r*cos(t),y+a,z+r*sin(t)))
    for k in range(len(profile)):
        l=(k+1)%len(profile)
        for i in range(n):
            j=(i+1)%n
            faces.append((k*n+i,k*n+j,l*n+j,l*n+i))
    return mesh(name,verts,faces,m,True,group)

def panel(name,points,thick,m,group=None,edge=.005):
    """Panel defined as a perimeter plus a shallow, solid extrusion along y."""
    vs=[Vector(p) for p in points];n=len(vs)
    ctr=sum(vs,Vector())/n
    normal=Vector((0,1 if ctr.y>=0 else -1,0))
    verts=[tuple(p) for p in vs]+[tuple(p-thick*normal) for p in vs]
    faces=[tuple(range(n)),tuple(range(n,2*n))]
    faces += [(i,(i+1)%n,(i+1)%n+n,i+n) for i in range(n)]
    ob=mesh(name,verts,faces,m,False,group)
    if edge: bevel(ob,edge,3)
    return ob

def radial_sector(name,c,y1,y2,r1,r2,a1,a2,m,group=None,steps=6):
    x,y,z=c;verts=[]
    for yy in (y1,y2):
        for r in (r1,r2):
            for i in range(steps+1):
                t=a1+(a2-a1)*i/steps
                verts.append((x+r*cos(t), y+yy,z+r*sin(t)))
    N=steps+1;faces=[]
    for i in range(steps):
        j=i+1
        faces.extend([(i,j,N+j,N+i),(2*N+i,3*N+i,3*N+j,2*N+j),
                      (i,2*N+i,2*N+j,j),(N+i,N+j,3*N+j,3*N+i)])
    faces.extend([(0,N,3*N,2*N),(steps,2*N+steps,3*N+steps,N+steps)])
    return mesh(name,verts,faces,m,False,group)

def bolt(name,loc,axis,r=.010,depth=.009,m=STEEL,group=None):
    p=Vector(loc);d=Vector(axis).normalized()
    return cyl(name,p,p+d*depth,r,m,6,group=group)

# --- Wheels, road-biased block tyres and cross-laced spokes. ---
def make_tire(c,outer,width,rim,group):
    h=width/2
    rr=outer-.010
    profile=[(-h*.53,rim-.005),(-h*.82,rim+.019),(-h*.98,rr-.067),(-h,rr-.041),
             (-h*.89,rr-.022),(-h*.68,rr-.007),(-h*.35,rr), (0,rr+.001),
             (h*.35,rr),(h*.68,rr-.007),(h*.89,rr-.022),(h,rr-.041),
             (h*.98,rr-.067),(h*.82,rim+.019),(h*.53,rim-.005),
             (0,rim-.01)]
    radial_y('Tyre | rounded carcass',c,profile,RUBBER,group,n=112)
    # Continuous sculpted rubber stripe at bead, intentionally subtle.
    for s in (-1,1):
        radial_y('Tyre | molded sidewall rib',c,[(s*h*.88,rr-.060),(s*h*.94,rr-.063),(s*h*.96,rr-.052),(s*h*.90,rr-.049)],TREAD,group)
    verts=[];faces=[]
    # Single mesh for tread blocks. Trapezoidal pads follow the crown curvature.
    count=36 if outer>.355 else 34
    rows=[(-.70,.31,-.23,-.016),(-.25,.39,.06,-.002),(.25,.39,.58,-.002),(.70,.31,.29,-.016)]
    for k in range(count):
        for row,(lat,wide,phase,drop) in enumerate(rows):
            theta=2*pi*(k+phase)/count
            center_y=h*lat
            span=h*wide
            if row in (0,3): span*=1.05
            a=pi/count*(.62 if row in (1,2) else .68)
            r0=rr+drop-.004
            r1=outer+drop
            # corners with small alternating sweep; top footprint smaller than base.
            start=len(verts)
            for rad,scale in [(r0,1),(r1,.88)]:
                for side,tg in [(-1,-1),(1,-1),(1,1),(-1,1)]:
                    yy=center_y+scale*side*span
                    t=theta+scale*(tg*a+side*(.014 if row<2 else -.014))
                    verts.append((c[0]+rad*cos(t),yy+c[1],c[2]+rad*sin(t)))
            faces += [tuple(start+i for i in f) for f in [(0,1,2,3),(4,7,6,5),(0,4,5,1),(1,5,6,2),(2,6,7,3),(3,7,4,0)]]
    tr=mesh('Tyre | separate directional tread blocks',verts,faces,TREAD,False,group)
    bevel(tr,.002,2)
    # Rims with bead flanges, inset bed and metal lips.
    w=h*.57
    radial_y('Wheel rim | sculpted channel',c,[(-w,rim-.034),(-w-.007,rim+.003),(-w-.002,rim+.008),
        (-w+.009,rim+.007),(-w+.012,rim-.013),(w-.012,rim-.013),(w-.009,rim+.007),(w+.002,rim+.008),
        (w+.007,rim+.003),(w,rim-.034)],DARKRIM,group)
    for s in (-1,1):
        radial_y('Wheel | brushed rim lip',c,[(s*(w+.000),rim-.010),(s*(w+.005),rim-.007),(s*(w+.005),rim+.004),(s*w,rim+.004)],ALUM,group)
    x,y,z=c
    cyl('Hub | main hub', (x,-.052,z),(x,.052,z),.052,DARKMET,32,edge=.003,group=group)
    for s in (-1,1):
        cyl('Hub | spoke flange',(x,s*.031,z),(x,s*.055,z),.078,ALUM,36,edge=.002,group=group)
        cyl('Hub | bearing end cap',(x,s*.053,z),(x,s*(w+.022),z),.026,STEEL,24,group=group)
        for k in range(18):
            t=2*pi*k/18 + (pi/18 if s>0 else 0)
            for offset in (1 if k%2==0 else -1,):
                t2=t+offset*.49
                hpos=(x+.071*cos(t),s*.041,z+.071*sin(t))
                end=(x+(rim-.018)*cos(t2),-s*w*.49,z+(rim-.018)*sin(t2))
                cyl('Laced stainless spoke',hpos,end,.0029,STEEL,8,group=group)
                end2=Vector(end).lerp(Vector(hpos),.06)
                cyl('Spoke nipple',end,end2,.0052,ALUM,10,group=group)
    # Schrader stem.
    t=.62
    p=(x+(rim-.022)*cos(t),.015,z+(rim-.022)*sin(t))
    q=(x+(rim-.052)*cos(t),.015,z+(rim-.052)*sin(t))
    cyl('Valve stem',p,q,.004,BLACK,10,group=group)
    cyl('Valve cap',q,Vector(q)+(Vector(q)-Vector(p)).normalized()*.009,.005,RUBBER,8,group=group)

def disc(c,s,offset,rad,group):
    x,y,z=c
    y0=s*offset
    radial_y('Brake | outer swept friction ring',c,[(y0-.003,rad-.030),(y0-.003,rad),(y0+.003,rad),(y0+.003,rad-.030)],STEEL,group,n=96)
    radial_y('Brake | inner carrier ring',c,[(y0-.005,.050),(y0-.005,rad-.053),(y0+.005,rad-.053),(y0+.005,.050)],DARKRIM,group,n=64)
    for k in range(12):
        t=2*pi*k/12
        radial_sector('Brake | rotor web',c,y0-.0033,y0+.0033,rad-.058,rad-.025,t-.095,t+.095,ALUM,group)
        p=(x+(rad-.047)*cos(t),y0+s*.004,z+(rad-.047)*sin(t))
        bolt('Floating rotor bobbin',p,(0,s,0),.006,.003,DARKMET,group)
    for k in range(5):
        t=k*2*pi/5
        bolt('Disc carrier fastener',(x+.063*cos(t),y0+s*.006,z+.063*sin(t)),(0,s,0),.007,.003,STEEL,group)

make_tire(F,R,.137,.242,FW)
make_tire(B,RR,.184,.216,RW)
disc(F,-1,.081,.153,FW)
disc(F,1,.081,.153,FW)
disc(B,1,.103,.119,RW)

# --- Main steel chassis / lower drivetrain ---
G=CHASSIS
for s in (-1,1):
    bent('Main frame | upper longitudinal rail',[(.418,s*.068,1.087),(.12,s*.165,.925),(-.20,s*.187,.775),(-.36,s*.172,.50)],.023,BLACK)
    bent('Main frame | cradle',[(.37,s*.072,1.055),(.40,s*.15,.72),(.32,s*.18,.40),(.15,s*.195,.30),(-.23,s*.185,.31),(-.36,s*.17,.49)],.022,BLACK)
    bent('Rear subframe | upper rail',[(-.30,s*.139,.81),(-.55,s*.13,.86),(-.93,s*.112,.94)],.019,BLACK)
    bent('Rear subframe | diagonal',[(-.35,s*.16,.51),(-.61,s*.14,.65),(-.91,s*.108,.92)],.018,BLACK)
    cyl('Subframe | cross gusset',(-.40,s*.14,.84),(-.72,s*.126,.72),.012,BLACK)
    box('Swing-arm pivot housing',(-.34,s*.172,.50),(.105,.066,.132),DARKMET,.019)
    bolt('Pivot spindle',(-.35,s*.212,.50),(0,s,0),.027,.009,ALUM)
cyl('Cross member',(-.35,-.18,.49),(-.35,.18,.49),.039,BLACK)
cyl('Steering head lower cup',STEM-AXIS*.18,STEM+AXIS*.01,.06,BLACK,36,edge=.005)

# Engine cases: distinct crankcase, transmission, sump and cylinder-head covers.
loft('Engine | sculpted crankcase',[(-.33,.07,.53,.105),(-.30,.16,.53,.16),(-.09,.205,.57,.181),(.10,.212,.57,.172),(.26,.17,.57,.133),(.30,.078,.57,.075)],DARKMET,n=24,exp=.80,sub=2)
box('Engine | lower sump',(-.01,0,.36),(.44,.30,.125),DARKMET,.035)
for s in (-1,1):
    # central circular case covers and housing bolts
    cyl('Engine | side service cover',(-.18,s*.154,.525),(-.18,s*.207,.525),.101,ALUM,40,edge=.006)
    cyl('Engine | machined center cap',(-.18,s*.207,.525),(-.18,s*.215,.525),.056,DARKMET,28,edge=.004)
    for k in range(8):
        t=2*pi*k/8
        bolt('Crankcase bolt',(-.18+.083*cos(t),s*.209,.525+.083*sin(t)),(0,s,0),.006,.004)
    # The opposed cylinder barrels run laterally, with a gentle upward cant.
    cx=.095+(.025 if s==1 else -.018)
    z=.665
    a=Vector((cx,s*.12,z-.015))
    b=Vector((cx,s*.295,z+.008))
    cyl('Boxer | cylinder barrel',a,b,.081,DARKMET,32,edge=.003)
    # Real, individually separated cooling fin geometry; shape not just color.
    for k in range(9):
        yy=s*(.158+k*.016)
        zz=z-.012+k*.0023
        ob=box('Boxer | cast cooling fin',(cx,yy,zz),(.194 if k<5 else .205,.0075,.170 if k<5 else .180),ALUM,.007)
    box('Boxer | cylinder head',(cx,s*.317,z+.012),(.245,.085,.202),DARKMET,.033)
    box('Boxer | valve cover perimeter',(cx-.010,s*.365,z+.016),(.238,.052,.194),ALUM,.028)
    box('Boxer | graphite valve cover insert',(cx-.018,s*.393,z+.015),(.178,.015,.133),PLASTIC,.015)
    for dx in (-.078,.078):
        for dz in (-.061,.061):
            bolt('Head cover retaining bolt',(cx+dx-.012,s*.398,z+.016+dz),(0,s,0),.008,.005)
    for zz in [-.025,0,.025]:
        bent('Head cover | embossed ribs',[(cx-.062,s*.405,z+.016+zz),(cx+.047,s*.405,z+.016+zz)],.0037,ALUM)
    bent('Oil line',[(cx-.08,s*.25,z-.014),(-.08,s*.18,.45),(-.17,s*.12,.42)],.009,BLACK)
    bent('Intake trumpet',[(cx-.10,s*.245,z+.045),(-.15,s*.17,.79),(-.25,s*.09,.84)],.039,PLASTIC,segments=20)
    # Curved stainless header begins at the front of each cylinder head.
    route=[(cx+.106,s*.315,z-.045),(.30,s*.292,.57),(.34,s*.242,.43),(.23,s*.213,.305),(-.22,s*.21,.302),(-.43,s*.21,.42)]
    bent('Exhaust | curved header',route,.025,TITAN,segments=20)
# Right silencer, connected collector, heat shield.
bent('Exhaust | cross-pipe and collector',[(-.43,-.21,.42),(-.42,-.07,.375),(-.42,.09,.38),(-.43,.21,.42),(-.59,.23,.575)],.028,TITAN,segments=20)
loft('Exhaust | titanium silencer',[(-.995,.039,.717,.043,.252),(-.96,.065,.709,.073,.252),(-.90,.073,.687,.082,.247),(-.57,.065,.585,.074,.236),(-.51,.045,.557,.053,.231)],TITAN,n=24,exp=.81,sub=1)
cyl('Exhaust | dark end cap',(-.998,.252,.716),(-.965,.252,.708),.044,DARKMET,32,edge=.004)
cyl('Exhaust | inset outlet',(-1.003,.252,.717),(-.993,.252,.714),.025,PLASTIC,24)
panel('Exhaust | brushed heat shield',[(-.94,.342,.755),(-.67,.338,.676),(-.55,.305,.61),(-.59,.312,.57),(-.86,.344,.640),(-.95,.349,.686)],.030,ALUM,edge=.009)
for k in range(4):
    x=-.89+k*.066
    z=.70-(x+.89)*.32
    box('Exhaust | shield slot',(x,.350,z),(.032,.009,.012),DARKMET,.004,rot=(0,.32,0))
# Bash guard with bevels, flared forward lip and reinforcing lines.
loft('Skid plate | formed aluminum',[(-.33,.10,.291,.025),(-.27,.20,.286,.034),(.13,.21,.272,.030),(.25,.19,.298,.061),(.35,.15,.359,.072),(.38,.095,.395,.035)],ALUM,n=20,exp=.55,sub=1)
for s in (-1,1):
    for i in range(3):
        box('Skid plate | ventilation slot',(.18-i*.055,s*.192,.306),(.032,.009,.011),PLASTIC,.003,rot=(0,-.22,0))
# Crash cage leaves head covers visible.
for s in (-1,1):
    bent('Crash bars | cylinder protection',[(.284,s*.17,.77),(.35,s*.30,.755),(.30,s*.43,.69),(.18,s*.446,.47),(-.14,s*.402,.402),(-.29,s*.24,.44)],.018,BLACK,segments=16)
    bent('Crash bars | tank upper protection',[(.42,s*.14,1.075),(.47,s*.27,.98),(.35,s*.36,.875),(.03,s*.37,.81),(-.15,s*.244,.81)],.016,BLACK,segments=14)
    bent('Crash bars | vertical connection',[(.31,s*.36,.879),(.32,s*.397,.733),(.30,s*.43,.69)],.015,BLACK)
# Oil/radiator coolers at the shoulders, behind side shrouds.
for s in (-1,1):
    box('Radiator | housing',(.311,s*.163,.810),(.115,.145,.218),DARKMET,.016,rot=(0,-.13,0))
    for k in range(10):
        box('Radiator | exposed cooling core',(.374,s*.165,.719+k*.018),(.012,.115,.008),ALUM,.0015,rot=(0,-.13,0))
    bent('Coolant hose',[(.29,s*.16,.72),(.22,s*.18,.55),(.12,s*.12,.50)],.013,PLASTIC)
# Foot pegs and controls.
for s in (-1,1):
    cyl('Rider peg | hinge',(-.34,s*.175,.46),(-.34,s*.237,.46),.018,STEEL,20)
    box('Rider footrest | enduro platform',(-.33,s*.269,.457),(.11,.092,.022),DARKMET,.006)
    for i in range(5):
        box('Footrest | traction ridge',(-.375+i*.021,s*.269,.472),(.007,.082,.006),ALUM,.0015)
    bent('Passenger peg mount',[(-.70,s*.14,.77),(-.62,s*.20,.645),(-.55,s*.19,.625)],.014,ALUM)
    box('Passenger peg',(-.58,s*.238,.626),(.07,.105,.025),PLASTIC,.008)
    bent('Foot control lever',[(-.33,s*.22,.46),(-.20,s*.25,.435),(-.126,s*.264,.45)],.009,STEEL)
    cyl('Control toe rubber',(-.126,s*.246,.45),(-.126,s*.293,.45),.013,RUBBER,16)

# --- Fuel tank, seat, upper body and panels. ---
loft('Fuel tank | continuous sculpted main shell',[
    (-.48,.046,.948,.032),(-.42,.114,.965,.066),(-.30,.19,.995,.103),
    (-.17,.253,1.036,.15),(.015,.307,1.058,.173),(.18,.313,1.075,.174),
    (.34,.279,1.069,.158),(.45,.218,1.06,.105),(.50,.09,1.045,.051)
],SAND,n=36,exp=.78,sub=2)
# Tank cap, positioned on top with a dark inner seal.
cyl('Tank | fuel cap gasket',(.065,0,1.224),(.065,0,1.240),.064,PLASTIC,40,edge=.002)
cyl('Tank | brushed fuel cap',(.065,0,1.240),(.065,0,1.246),.052,ALUM,40,edge=.001)
box('Fuel cap | lock tongue',(.065,0,1.250),(.043,.013,.006),BLACK,.003)
for k in range(5):
    t=2*pi*k/5
    bolt('Tank | filler flange screw',(.065+.056*cos(t),.056*sin(t),1.241),(0,0,1),.0035,.004)
# Knee pads and sculpted lower side shrouds.
for s in (-1,1):
    loft('Tank | textured knee inset',[
        (-.376,.014,.962,.03,s*.143),(-.29,.018,.981,.062,s*.206),
        (-.15,.016,1.006,.088,s*.252),(-.015,.014,1.008,.076,s*.289),
        (.065,.011,.996,.044,s*.299)
    ],PLASTIC,n=20,exp=.65,sub=2)
    loft('Tank | shoulder shroud',[
        (.06,.016,.944,.045,s*.25),(.17,.047,.938,.102,s*.258),(.30,.049,.950,.137,s*.235),
        (.42,.043,.993,.134,s*.205),(.53,.014,1.022,.071,s*.158)
    ],SAND_L,n=24,exp=.72,sub=2)
    panel('Bodywork | angular dark radiator exit',[(.36,s*(.279+(.022 if s==1 else 0)),1.044),(.21,s*(.309+(.022 if s==1 else 0)),1.009),(.14,s*(.303+(.022 if s==1 else 0)),.932),(.26,s*(.302+(.022 if s==1 else 0)),.87),(.383,s*(.257+(.022 if s==1 else 0)),.926)],.033 if s==1 else .014,PLASTIC,edge=.009)
    for k in range(4):
        x=.32-k*.034
        bent('Radiator shroud | louver',[(x,s*(.293+(.026 if s==1 else 0)),.952),(x-.035,s*(.303+(.026 if s==1 else 0)),.922)],.0045,DARKMET,segments=8)
    # Side cover beneath seat.
    loft('Side cover | rear electronics',[
        (-.83,.012,.826,.025,s*.124),(-.69,.035,.804,.062,s*.145),
        (-.51,.056,.782,.092,s*.143),(-.37,.045,.806,.079,s*.150),
        (-.26,.012,.850,.033,s*.174)
    ],SAND,n=24,exp=.62,sub=2)
# Rider bench, two-level seat with independent upholstered pieces.
loft('Saddle | rider upholstered seat',[
    (-.67,.074,.890,.031),(-.61,.148,.895,.047),(-.53,.168,.892,.047),
    (-.43,.158,.898,.048),(-.30,.118,.911,.047),(-.22,.084,.927,.030),(-.18,.037,.937,.016)
],SEAT,n=28,exp=.72,sub=2)
loft('Saddle | passenger upholstered seat',[
    (-.965,.055,.962,.024),(-.92,.133,.955,.047),(-.80,.159,.945,.052),
    (-.69,.153,.934,.051),(-.61,.115,.925,.028)
],SEAT,n=28,exp=.65,sub=2)
for s in (-1,1):
    bent('Saddle | rider seam',[(-.63,s*.126,.908),(-.53,s*.159,.909),(-.42,s*.149,.916),(-.29,s*.109,.932),(-.21,s*.063,.949)],.0024,SEAM,segments=8)
    bent('Saddle | passenger seam',[(-.93,s*.093,.969),(-.83,s*.147,.964),(-.73,s*.143,.948),(-.65,s*.11,.940)],.0024,SEAM,segments=8)
# Tail assembly and unobtrusive rear grab handles.
loft('Tail | tapered molded carrier',[
    (-1.085,.072,.862,.037),(-1.04,.132,.878,.062),(-.89,.144,.879,.052),(-.77,.144,.857,.048),(-.66,.102,.828,.033)
],PLASTIC,n=24,exp=.62,sub=2)
for s in (-1,1):
    bent('Passenger | integrated grab rail',[(-.96,s*.140,.915),(-.97,s*.179,.976),(-.80,s*.196,.981),(-.67,s*.172,.935)],.014,ALUM,segments=14)
box('Rear load platform',(-1.008,0,.951),(.157,.247,.025),DARKMET,.013)
for s in (-1,1):
    box('Rear platform | anti-slip insert',(-1.0,s*.072,.967),(.104,.052,.006),PLASTIC,.004)
box('Tail lamp | housing',(-1.071,0,.875),(.062,.21,.083),PLASTIC,.018,rot=(0,-.12,0))
box('Tail lamp | red lens',(-1.105,0,.88),(.017,.177,.045),RED,.012,rot=(0,-.12,0))
loft('Rear | license plate carrier',[
    (-1.105,.075,.79,.018),(-1.065,.104,.733,.025),(-1.01,.07,.69,.018)
],PLASTIC,n=16,exp=.64,sub=1)
box('Rear plate | blank',(-1.089,0,.724),(.013,.161,.090),ALUM,.004,rot=(0,.30,0))
for s in (-1,1):
    cyl('Rear indicator | stem',(-.995,s*.12,.858),(-1.01,s*.181,.858),.009,PLASTIC,14)
    box('Rear indicator',(-1.015,s*.196,.858),(.063,.050,.031),PLASTIC,.008)
    box('Rear indicator | amber lens',(-1.049,s*.196,.858),(.010,.036,.022),AMBER,.005)

# --- Front cockpit fairing, face, windscreen and dashboard (chassis-fixed). ---
loft('Front fairing | angular shoulder-to-nose shell',[
    (.23,.103,1.088,.080),(.31,.229,1.114,.122),(.43,.236,1.135,.144),
    (.55,.200,1.132,.115),(.64,.172,1.115,.090),(.708,.159,1.117,.076),(.741,.143,1.115,.067),(.752,.118,1.116,.054)
],SAND,n=32,exp=.65,sub=2)
# Lower nose projects, but deliberately not an exaggerated beak.
loft('Front fairing | graphite lower chin',[
    (.45,.112,1.012,.045),(.59,.145,1.003,.053),(.72,.143,1.017,.041),(.803,.096,1.026,.018),(.823,.054,1.029,.008)
],PLASTIC,n=24,exp=.70,sub=2)
# Integrated forward face, with swept optical housings rather than a bolt-on light box.
def front_panel(name,points,depth,m,r=.004):
    # The front surface follows the fairing as it wraps back at the outer edges.
    N=len(points)
    verts=list(points)+[(x-depth,y,z) for x,y,z in points]
    faces=[tuple(range(N)),tuple(range(2*N-1,N-1,-1))]
    faces += [(i,(i+1)%N,(i+1)%N+N,i+N) for i in range(N)]
    ob=mesh(name,verts,faces,m,False)
    if r: bevel(ob,r,3)
    return ob

for s in (-1,1):
    def mirror_face(pts):
        return [(x,s*y,z) for x,y,z in pts]
    front_panel('Headlamp | swept black optical housing',mirror_face([
        (.777,.008,1.176),(.765,.066,1.177),(.743,.145,1.158),
        (.742,.150,1.106),(.753,.113,1.084),(.777,.009,1.098)
    ]),.026,PLASTIC,.009)
    front_panel('Headlamp | angular reflector',mirror_face([
        (.780,.019,1.166),(.775,.067,1.167),(.750,.131,1.152),
        (.750,.135,1.113),(.760,.106,1.096),(.780,.022,1.107)
    ]),.011,DARKMET,.006)
    front_panel('Headlamp | swept main LED lens',mirror_face([
        (.783,.027,1.153),(.778,.065,1.156),(.757,.119,1.145),
        (.758,.122,1.121),(.766,.101,1.111),(.783,.029,1.118)
    ]),.009,LIGHT,.005)
    sweep('Headlamp | brow daytime LED',mirror_face([
        (.785,.026,1.161),(.779,.066,1.163),(.756,.126,1.150)
    ]),.0042,LIGHT,segments=12)
    sweep('Headlamp | lower satin trim',mirror_face([
        (.780,.027,1.105),(.766,.096,1.098),(.752,.132,1.109)
    ]),.0025,ALUM,segments=10)
    cyl('Front indicator | short stalk',(.52,s*.176,1.082),(.55,s*.239,1.08),.009,PLASTIC,12)
    box('Front indicator | housing',(.56,s*.26,1.08),(.075,.054,.030),PLASTIC,.010)
    box('Front indicator | lens',(.596,s*.26,1.08),(.010,.041,.018),AMBER,.006)
# Floating dashboard and windscreen mount.
box('Dashboard | molded instrument cowl',(.427,0,1.200),(.18,.235,.055),PLASTIC,.025,rot=(0,-.12,0))
box('Dashboard | TFT enclosure',(.388,0,1.245),(.132,.182,.030),BLACK,.014,rot=(0,.30,0))
box('Dashboard | TFT glass',(.386,0,1.259),(.112,.158,.009),SCREEN,.007,rot=(0,.30,0))
# Small geometric UI accents; visible in cockpit without pretending functioning instrumentation.
for i,wid in enumerate([.043,.056,.033,.048]):
    box('Dashboard | pale display tick',(.404-i*.012,-.038,1.264+(i*.0036)),(.004,wid,.003),LCD,.0008,rot=(0,.30,0))
for i in range(6):
    box('Dashboard | speed bar',(.356+i*.007,.036,1.273-i*.0021),(.004,.035,.002),LCD,.0004,rot=(0,.30,0))

# Screen curved across width. Each station: center x, half-width, z, bow depth.
screen_stations=[
    (.626,.145,1.174,.038),(.599,.179,1.222,.040),(.551,.182,1.290,.042),
    (.495,.172,1.382,.040),(.445,.153,1.469,.033),(.426,.125,1.507,.026)
]
verts=[];faces=[];N=17
for x,w,z,bow in screen_stations:
    for i in range(N):
        q=-1+2*i/(N-1)
        zz=z-.014*q*q
        verts.append((x-bow*q*q,w*q,zz))
for j in range(len(screen_stations)-1):
    for i in range(N-1):
        a=j*N+i
        faces.append((a,a+1,a+N+1,a+N))
screen=mesh('Windscreen | molded smoked polycarbonate',verts,faces,GLASS,True)
solid=screen.modifiers.new('Screen thickness 3 mm','SOLIDIFY')
solid.thickness=.003
bevel(screen,.0015,2)
# Edge trim and support arms.
for s in (-1,1):
    pts=[(x-bow,s*w,z-.014) for x,w,z,bow in screen_stations]
    sweep('Windscreen | slim edge gasket',pts,.0032,PLASTIC,segments=10)
    bent('Windscreen | support strut',[(.51,s*.105,1.13),(.55,s*.125,1.25),(.486,s*.135,1.36)],.009,BLACK)
    bolt('Windscreen | lower mount',(.565,s*.143,1.268),(1,0,.3),.007,.004)
sweep('Windscreen | top edging',[(screen_stations[-1][0]-screen_stations[-1][3]*(-1+2*i/20)**2,screen_stations[-1][1]*(-1+2*i/20),screen_stations[-1][2]-.014*(-1+2*i/20)**2) for i in range(21)],.0027,PLASTIC,segments=10)

# --- Steering yokes, inverted fork, mudguard, handlebars ---
G=STEER
# Steering stem and yoke positions use the same inclined axis as the steering pivot.
upper=STEM-AXIS*.010
lower=STEM-AXIS*.195
for p,label in [(upper,'Upper'),(lower,'Lower')]:
    yy=.15
    box(label+' triple clamp | forged yoke',tuple(p+Vector((.021,0,0))),(.105,yy*2+.047,.037),DARKMET,.017,rot=(0,-.45,0))
    cyl(label+' yoke | steering cap',p-AXIS*.027,p+AXIS*.030,.029,ALUM,28,edge=.003)
    for s in (-1,1):
        bolt('Yoke | clamp bolt',p+Vector((.069,s*.144,.008)),(1,0,0),.009,.008)
# Fork line points from each front axle to near upper triple.
for s in (-1,1):
    p0=F+Vector((0,s*.134,0))
    p1=Vector((.455,s*.134,1.139))
    d=(p1-p0).normalized()
    # Fixed outer tubes from yokes to dust seal.
    cyl('Fork | bronze upper outer tube',p0+d*.401,p1,.035,GOLD,32,edge=.004)
    cyl('Fork | brushed upper tube band',p1-d*.045,p1+d*.013,.039,ALUM,32,edge=.002)
    cyl('Fork | dust seal',p0+d*.381,p0+d*.411,.036,PLASTIC,28,edge=.002)
    # Lower parts suspended with axle.
    G=FORK
    cyl('Fork | sliding chrome stanchion',p0+d*.115,p0+d*.411,.024,STEEL,32,edge=.002)
    cyl('Fork | axle-side cast lower leg',p0-d*.033,p0+d*.173,.033,DARKMET,28,edge=.006)
    cyl('Fork | axle end',(F.x,s*.12,F.z),(F.x,s*.169,F.z),.028,ALUM,24,edge=.003)
    bolt('Front axle | hex head',(F.x,s*.170,F.z),(0,s,0),.017,.005)
    box('Fork | brake caliper mount',(F.x-.102,s*.12,F.z+.097),(.09,.048,.118),DARKMET,.015,rot=(0,-.38,0))
    box('Brake | front caliper body',(F.x-.113,s*.095,F.z+.090),(.081,.061,.092),DARKMET,.016,rot=(0,-.38,0))
    for j in range(2):
        bolt('Brake | caliper bolts',(F.x-.13+j*.038,s*.136,F.z+.115-j*.035),(0,s,0),.008,.005)
    G=STEER
    bent('Brake line from bars',[(.49,s*.097,1.223),(.59,s*.125,1.135),(.59,s*.175,.86),(.69,s*.165,.63),(.70,s*.12,.44)],.0048,PLASTIC)
# Front hugger fender: wide arc with curved lip profile around wheel.
def fender(name,c,r0,width,angles,m,group):
    verts=[];faces=[];na=37;ny=13
    for j in range(na):
        t=angles[0]+(angles[1]-angles[0])*j/(na-1)
        end_factor=.72+.28*sin(pi*j/(na-1))**.35
        for i in range(ny):
            q=-1+2*i/(ny-1)
            r=r0-.025*q*q
            verts.append((c.x+r*cos(t),q*width*end_factor,c.z+r*sin(t)))
    for j in range(na-1):
        for i in range(ny-1):
            a=j*ny+i
            faces.append((a,a+1,a+ny+1,a+ny))
    ob=mesh(name,verts,faces,m,True,group)
    mod=ob.modifiers.new('Formed shell thickness','SOLIDIFY');mod.thickness=.006
    bevel(ob,.002,2)
    return ob
fender('Front mudguard | formed arch',F,R+.037,.09,(.18*pi,.87*pi),PLASTIC,FORK)
for s in (-1,1):
    G=FORK
    bent('Front fender | mounting stay',[(F.x-.045,s*.13,F.z+.195),(F.x-.11,s*.091,F.z+.294),(F.x-.106,s*.077,F.z+.369)],.007,BLACK)
# Handlebar, grips, control bodies, levers, mirrors.
G=STEER
for s in (-1,1):
    cyl('Handlebar | riser rubber cup',tuple(upper+Vector((0,s*.062,.020))),tuple(upper+Vector((-.010,s*.062,.064))),.023,BLACK,24,edge=.003)
    cyl('Handlebar | riser clamp',tuple(upper+Vector((-.010,s*.062,.047))),tuple(upper+Vector((-.017,s*.062,.089))),.021,ALUM,24,edge=.004)
bent('Handlebar | tapered aluminum tube',[(.345,-.458,1.230),(.370,-.293,1.224),(.420,-.13,1.230),(.402,-.07,1.229),(.402,.07,1.229),(.420,.13,1.230),(.370,.293,1.224),(.345,.458,1.230)],.013,ALUM,segments=20)
for s in (-1,1):
    a=Vector((.370,s*.327,1.226));b=Vector((.345,s*.453,1.23))
    d=(b-a).normalized()
    cyl('Grip | molded rubber',a,b,.019,RUBBER,24,edge=.003)
    for k in range(9):
        p=a+d*(.012+k*.013)
        cyl('Grip | knurl ring',p,p+d*.002,.020,TREAD,20)
    cyl('Grip | brushed bar end',b,b+d*.022,.018,ALUM,24,edge=.003)
    box('Switchgear | housing',(.374,s*.308,1.226),(.050,.050,.047),PLASTIC,.009)
    box('Switchgear | thumb controls',(.35,s*.30,1.235),(.012,.025,.014),DARKMET,.004)
    if s==1: box('Switchgear | red run switch',(.351,s*.314,1.246),(.016,.019,.009),RED,.003)
    box('Control | hydraulic reservoir',(.401,s*.263,1.262),(.057,.044,.033),PLASTIC,.007)
    bent('Brake/clutch | shaped lever',[(.395,s*.315,1.223),(.444,s*.353,1.218),(.454,s*.415,1.215),(.432,s*.45,1.215)],.0055,ALUM,segments=12)
    sphere('Lever | ball end',(.432,s*.45,1.215),(.010,.010,.010),ALUM,seg=16,rings=8)
    bent('Handguard | aluminum backbone',[(.345,s*.471,1.23),(.466,s*.480,1.235),(.491,s*.409,1.247),(.457,s*.280,1.252),(.39,s*.26,1.24)],.009,ALUM,segments=12)
    loft('Handguard | wind deflector',[
        (.428,.038,1.241,.026,s*.341),(.469,.102,1.240,.044,s*.374),(.495,.057,1.241,.034,s*.382),(.508,.009,1.241,.015,s*.37)
    ],PLASTIC,n=20,exp=.70,sub=2)
    bent('Mirror | stem',[(.385,s*.271,1.26),(.371,s*.285,1.326),(.319,s*.399,1.402)],.007,BLACK,segments=12)
    # Mirrors angled outward slightly, with reflective insert facing the rider.
    box('Mirror | sculpted housing',(.308,s*.405,1.402),(.034,.151,.078),PLASTIC,.028,rot=(0,-.12,s*.17))
    box('Mirror | optical insert',(.289,s*.409,1.403),(.010,.132,.061),MIRROR,.019,rot=(0,-.12,s*.17))

# --- Swingarm, rear disc, drive system and shock. ---
G=SWING
for s in (-1,1):
    loft('Swingarm | cast triangular member',[
        (-.858,.019,.352,.037,s*.115),(-.795,.037,.367,.054,s*.119),(-.65,.039,.405,.055,s*.125),
        (-.48,.042,.46,.075,s*.14),(-.342,.038,.49,.065,s*.159)
    ],DARKMET,n=24,exp=.60,sub=2)
    cyl('Rear axle | machined cap',(B.x,s*.097,B.z),(B.x,s*.164,B.z),.027,ALUM,26,edge=.003)
    bolt('Rear axle | hex head',(B.x,s*.165,B.z),(0,s,0),.017,.005)
box('Swingarm | cross brace',(-.52,0,.455),(.095,.29,.069),DARKMET,.014,rot=(0,.25,0))
box('Rear brake | caliper',(-.89,.108,.389),(.065,.059,.079),DARKMET,.012,rot=(0,-.35,0))
# Chain and sprockets on left; functional-looking modern boxer powertrain, original design.
radial_y('Rear sprocket | toothed carrier',B,[(-.125,.035),(-.125,.100),(-.118,.114),(-.109,.114),(-.109,.036)],DARKMET,RW,n=64)
for k in range(36):
    t=k*2*pi/36
    radial_sector('Rear sprocket | tooth',B,-.119,-.109,.110,.119,t-.043,t+.043,STEEL,RW,steps=2)
driver=Vector((-.329,-.116,.49))
cyl('Drive | front sprocket cover',driver-Vector((0,.027,0)),driver+Vector((0,.012,0)),.064,BLACK,32,group=CHASSIS)
# Continuous thin chain with separate links visible on both runs.
chain_pts=[]
for j in range(27):
    t=pi/2+pi*j/26
    chain_pts.append((B.x+.118*cos(t),-.115,B.z+.118*sin(t)))
for j in range(19):
    t=-pi/2+pi*j/18
    chain_pts.append((driver.x+.059*cos(t),-.115,driver.z+.059*sin(t)))
sweep('Drive | continuous chain path',chain_pts,.009,CHAIN,SWING,segments=8,closed=True)
# evenly spaced external link plates for realistic chain silhouette
pts=[Vector(q) for q in chain_pts]+[Vector(chain_pts[0])]
acc=0
for a,b in zip(pts,pts[1:]):
    d=b-a; L=d.length
    if L<1e-5: continue
    while acc<L:
        p=a+d*acc/L
        bolt('Chain | visible link pin',(p.x,-.126,p.z),(0,-1,0),.004,.003,STEEL,SWING)
        acc+=.019
    acc-=L
bent('Drive | upper chain guard',[(-.90,-.122,.485),(-.76,-.132,.504),(-.57,-.130,.535),(-.41,-.126,.567)],.015,PLASTIC,SWING,segments=12)
# Shock is an independent visible part, attached to chassis for now.
G=CHASSIS
shock_a=Vector((-.615,0,.47))
shock_b=Vector((-.38,0,.828))
shock_d=(shock_b-shock_a).normalized()
cyl('Rear shock | body',shock_a+shock_d*.12,shock_b,.031,DARKMET,32,edge=.005)
cyl('Rear shock | polished shaft',shock_a,shock_a+shock_d*.22,.012,STEEL,24)
for p in (shock_a+shock_d*.055,shock_b-shock_d*.037):
    cyl('Rear shock | spring seat',p-shock_d*.009,p+shock_d*.009,.050,ALUM,32,edge=.002)
u=shock_d.cross(Vector((0,1,0))).normalized();v=shock_d.cross(u)
spring=[]
for i in range(241):
    t=i/240
    spring.append(shock_a+shock_d*(.059+t*.302)+(.043*(cos(t*2*pi*7)*u+sin(t*2*pi*7)*v)))
sweep('Rear shock | coil spring',spring,.0065,BLUE,segments=10)
G=SWING
fender('Rear inner hugger | molded arch',B,RR+.033,.104,(.18*pi,.72*pi),PLASTIC,SWING)
# Side stand stowed, pivots for later deployment.
G=STAND
bent('Side stand | folded leg',[(-.34,-.235,.32),(-.44,-.256,.33),(-.68,-.244,.37)],.012,BLACK)
box('Side stand | foot',(-.695,-.245,.37),(.064,.037,.018),DARKMET,.006)
sweep('Side stand | return spring',[(-.36,-.253,.345),(-.48,-.253,.35)],.004,STEEL)

# --- Export and metadata ---
# Source asset is intentionally kept fully editable, all individual named meshes.
G=CHASSIS
bpy.context.view_layer.update()
model_objects=[o for o in ASSET.objects if o.type=='MESH']
deps=bpy.context.evaluated_depsgraph_get()
minv=Vector((float('inf'),)*3); maxv=Vector((-float('inf'),)*3)
tri=0
for ob in model_objects:
    eo=ob.evaluated_get(deps)
    me=eo.to_mesh()
    me.calc_loop_triangles()
    tri+=len(me.loop_triangles)
    for v in eo.bound_box:
        q=eo.matrix_world @ Vector(v)
        for i in range(3):
            minv[i]=min(minv[i],q[i]);maxv[i]=max(maxv[i],q[i])
    eo.to_mesh_clear()
metadata={
    "asset":"AOWIS Expedition Motorcycle",
    "generator":"generate_motorcycle.py",
    "units":"meters",
    "blender_axes":"+X forward, +Z up, +Y rider's left; right-handed",
    "glb_axes":"+X forward, +Y up, -Z rider's left (standard glTF conversion)",
    "wheelbase_m":round(F.x-B.x,4),
    "nominal_front_tire_radius_m":R,
    "nominal_rear_tire_radius_m":RR,
    "bounds_blender_m":{"min":list(minv),"max":list(maxv),"dimensions":list(maxv-minv)},
    "mesh_objects":len(model_objects),
    "evaluated_triangles":tri,
    "assemblies":[{"name":o.name,"pivot_world_m":list(o.matrix_world.translation),"parent":o.parent.name if o.parent else None} for o in (CHASSIS,STEER,FORK,FW,SWING,RW,STAND)],
    "notes":"Visual model only. Fork and swingarm pivots are prepared for later rigging. Shock, flexible brake hoses and drive chain need dynamic adaptation for animation. No collision meshes or physics."
}
(OUT/"motorcycle_metadata.json").write_text(json.dumps(metadata,indent=2)+"\n")
print("METADATA:",json.dumps(metadata),flush=True)

# Studio scene: actual geometry, neutral presentation, no text or distracting scenery.
def studio_obj(o):
    return move_collection(o,STUDIO)
def studio_mat(name,rgb):
    return mat(name,rgb,.72)
floor=studio_mat('Studio | neutral dark warm grey',(.16,.175,.18))
bpy.ops.mesh.primitive_plane_add(size=200, location=(0,0,-.003))
plane=studio_obj(bpy.context.object);plane.name="Preview ground (not exported)";plane.data.materials.append(floor)
world=bpy.data.worlds.new("Neutral studio")
world.use_nodes=True
world.node_tree.nodes.get("Background").inputs[0].default_value=(.24,.25,.27,1)
world.node_tree.nodes.get("Background").inputs[1].default_value=.40
SCENE.world=world
def area(name,pos,energy,size,color,target=(0,0,.75),shape='DISK',size_y=None):
    data=bpy.data.lights.new(name,'AREA');data.energy=energy;data.shape=shape;data.size=size;data.color=color
    if size_y is not None: data.size_y=size_y
    ob=bpy.data.objects.new(name,data);STUDIO.objects.link(ob)
    ob.location=pos;ob.rotation_euler=(Vector(target)-ob.location).to_track_quat('-Z','Y').to_euler()
    return ob
area('Key | broad neutral daylight',(2.6,-4.0,5.0),620,4.0,(1.0,.90,.77))
area('Fill | soft neutral',(-2.5,-1.0,3.2),400,3.0,(.78,.87,1.0))
area('Rim | warm highlight',(-.4,3.4,3.8),800,3.3,(1.0,.95,.85))
area('Front | optical detail',(4.0,1.0,2.1),170,2.5,(.9,.95,1.0))
def camera(name,pos,target,lens=53,orth=None):
    d=bpy.data.cameras.new(name);ob=bpy.data.objects.new(name,d);STUDIO.objects.link(ob)
    ob.location=pos;ob.rotation_euler=(Vector(target)-ob.location).to_track_quat('-Z','Y').to_euler()
    d.lens=lens
    if orth: d.type='ORTHO';d.ortho_scale=orth
    return ob
hero=camera('CAM 01 | Front right three-quarter',(3.6,-4.4,2.35),(-.03,0,.78),orth=3.12)
side=camera('CAM 02 | True side profile',(0,-6,1.02),(-.04,0,.78),orth=2.90)
rear=camera('CAM 03 | Rear silencer and cockpit',(-3.9,4.1,2.5),(-.02,0,.80),orth=3.10)
SCENE.camera=hero
SCENE.render.engine='CYCLES'
SCENE.cycles.samples=args.samples
SCENE.cycles.use_denoising=False
SCENE.cycles.use_adaptive_sampling=True
SCENE.cycles.adaptive_threshold=.035
SCENE.cycles.max_bounces=6
SCENE.cycles.transparent_max_bounces=6
SCENE.render.resolution_x=1440
SCENE.render.resolution_y=1000
SCENE.render.resolution_percentage=100
SCENE.render.image_settings.file_format='PNG'
SCENE.render.film_transparent=False
SCENE.view_settings.view_transform='AgX'
SCENE.view_settings.look='AgX - Medium High Contrast'
SCENE.render.threads_mode='FIXED'
SCENE.render.threads=8
# Open asset in camera-aligned material mode; floor & lights kept in separate collection.
for screen_ui in bpy.data.screens:
    for ar in screen_ui.areas:
        if ar.type=='VIEW_3D':
            ar.spaces.active.region_3d.view_distance=3.8
            ar.spaces.active.region_3d.view_location=(0,0,.78)
            ar.spaces.active.region_3d.view_rotation=hero.rotation_euler.to_quaternion()
            ar.spaces.active.shading.type='MATERIAL'
bpy.ops.object.select_all(action='DESELECT')
bpy.context.view_layer.objects.active=CHASSIS
CHASSIS.select_set(True)
bpy.context.preferences.filepaths.save_version=0
bpy.ops.wm.save_as_mainfile(filepath=str(OUT/"aowis_expedition_motorcycle.blend"))
if not args.no_render:
    for view,cam,filename in [("front",hero,"motorcycle_front_threequarter.png"),("side",side,"motorcycle_side.png"),("rear",rear,"motorcycle_rear_threequarter.png")]:
        if args.view not in ("all",view): continue
        SCENE.camera=cam
        SCENE.render.filepath=str(OUT/filename)
        bpy.ops.render.render(write_still=True)

# Export optimized geometry with component transforms. Bake modifiers and join by
# assembly AND material, not by entire vehicle. The editable .blend stays unjoined.
bpy.ops.object.select_all(action='DESELECT')
groups={}
for ob in model_objects:
    groups.setdefault((ob.parent.name,ob.data.materials[0].name),[]).append(ob)
for (parent_name,material_name),objects in groups.items():
    # convert evaluated meshes (bevel, smooth loft subdivision, windscreen thickness).
    # world coordinates kept, parent transforms preserved by joining under same pivot.
    for o in objects: o.select_set(True)
    bpy.context.view_layer.objects.active=objects[0]
    bpy.ops.object.convert(target='MESH')
    selected=list(bpy.context.selected_objects)
    bpy.context.view_layer.objects.active=selected[0]
    if len(selected)>1: bpy.ops.object.join()
    target=bpy.context.view_layer.objects.active
    target.name=parent_name.split(' |')[0]+' | '+material_name
    # reset object origin at assembly pivot, mesh vertices remain in place.
    target.select_set(False)
for ob in ASSET.objects: ob.select_set(True)
bpy.context.view_layer.objects.active=CHASSIS
bpy.ops.export_scene.gltf(filepath=str(OUT/"aowis_expedition_motorcycle.glb"),export_format='GLB',use_selection=True,
                          export_apply=True,export_yup=True,export_materials='EXPORT',export_cameras=False,export_lights=False)
print("COMPLETE:",OUT,flush=True)
