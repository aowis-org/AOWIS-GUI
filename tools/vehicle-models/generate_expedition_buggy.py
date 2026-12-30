#!/usr/bin/env python3
"""Original unarmed AOWIS desert expedition buggy. Blender 4.3+, no external assets.
Blender -Y forward, +Z up, +X vehicle right; glTF +Z forward, +Y up, +X right.
Run: blender -b -t 8 -P generate_expedition_buggy.py -- --output-dir output
"""
import argparse,sys,math,json
from pathlib import Path
import bpy,bmesh
from mathutils import Vector,Matrix,Euler
from math import sin,cos,pi
p=argparse.ArgumentParser(); p.add_argument('--output-dir',default='output');p.add_argument('--no-render',action='store_true');p.add_argument('--samples',type=int,default=32);p.add_argument('--view',choices=['all','front','rear','side'],default='all'); args=p.parse_args(sys.argv[sys.argv.index('--')+1:] if '--' in sys.argv else [])
OUT=Path(args.output_dir).resolve();OUT.mkdir(parents=True,exist_ok=True)
bpy.ops.object.select_all(action='SELECT');bpy.ops.object.delete(use_global=False)
for m in list(bpy.data.materials): bpy.data.materials.remove(m)
scene=bpy.context.scene;scene.unit_settings.system='METRIC';scene.unit_settings.length_unit='METERS'
asset=bpy.data.collections.new('01 | AOWIS DESERT EXPEDITION BUGGY');scene.collection.children.link(asset)
studio=bpy.data.collections.new('02 | PREVIEW STUDIO (not exported)');scene.collection.children.link(studio)

def material(name,color,rough=.45,metal=0,emit=0):
 m=bpy.data.materials.new(name);m.diffuse_color=(*color,1);m.use_nodes=True;b=m.node_tree.nodes.get('Principled BSDF');b.inputs['Base Color'].default_value=(*color,1);b.inputs['Roughness'].default_value=rough;b.inputs['Metallic'].default_value=metal
 if emit:b.inputs['Emission Color'].default_value=(*color,1);b.inputs['Emission Strength'].default_value=emit
 return m
SAND=material('01 | Desert khaki - ceramic paint',(.55,.425,.265),.37,.25)
KHAKI=material('02 | Warm sand - trim',(.43,.34,.23),.47,.15)
FRAME=material('03 | Dark olive graphite - powder coat',(.085,.096,.073),.44,.58)
BLACK=material('04 | Dark graphite polymer',(.028,.035,.034),.56,.04)
RUBBER=material('05 | Tire carcass',(.021,.024,.022),.72)
TREAD=material('06 | Tread rubber',(.032,.036,.031),.8)
RIM=material('07 | Gunmetal wheels',(.14,.155,.145),.31,.76)
ALUM=material('08 | Brushed aluminum',(.48,.51,.49),.31,.81)
STEEL=material('09 | Machined steel',(.57,.60,.59),.22,.92)
ENGINE=material('10 | Cast alloy',(.19,.21,.21),.46,.75)
COIL=material('11 | Bronze suspension coils',(.45,.235,.085),.3,.62)
FABRIC=material('12 | Charcoal seat textile',(.048,.059,.058),.8)
PAD=material('13 | Seat inserts',(.112,.129,.117),.77)
BELT=material('14 | Muted olive harness webbing',(.25,.26,.16),.83)
RED=material('15 | Tail lamp lens',(.57,.023,.014),.27,.12,.28)
AMBER=material('16 | Amber marker lens',(.85,.28,.035),.27,.1,.24)
LIGHT=material('17 | LED optic',(.78,.89,.93),.23,.25,.5)
DISPLAY=material('18 | Instrument display',(.04,.115,.13),.27,.15,.25)
WHITE=material('19 | Instrument markings',(.65,.76,.72),.45,.05,.4)
CAN=material('20 | Olive storage case',(.20,.24,.14),.54,.1)
EXHAUST=material('21 | Heat-stained exhaust',(.32,.28,.21),.37,.85)

def root(name,loc=(0,0,0),parent=None):
 o=bpy.data.objects.new(name,None);asset.objects.link(o);o.empty_display_type='ARROWS';o.empty_display_size=.12
 if parent:o.parent=parent
 o.matrix_world=Matrix.Translation(Vector(loc));bpy.context.view_layer.update();return o
CH=root('00 CHASSIS | origin at ground center');G=CH
def part(name=None,fixed=(0,0,0),follow=None):
 # What follows moves with a wheel: not at the fixed point, fully at the
 # following point, in proportion between (see "Buggies" in Render's
 # docs/host-integration.md). Without a name back to the chassis.
 global G
 if name is None:G=CH;return
 G=bpy.data.objects.get(name)
 if G is None:
  G=root(name,fixed,CH)
  if follow is not None:root(name+'_follow',follow,G)
def upright_part(name,foot,eye,share):part(name,eye,Vector(eye)+Vector((0,0,(foot[2]-eye[2])/share)))

def mesh(name,verts,faces,mat,group=None,smooth=False):
 me=bpy.data.meshes.new(name);me.from_pydata(verts,[],faces);me.update()
 bm=bmesh.new();bm.from_mesh(me);bmesh.ops.recalc_face_normals(bm,faces=list(bm.faces));bm.to_mesh(me);bm.free()
 ob=bpy.data.objects.new(name,me);asset.objects.link(ob);me.materials.append(mat)
 ob.parent=group or G;ob.matrix_parent_inverse=(group or G).matrix_world.inverted()
 if smooth:
  for f in me.polygons:f.use_smooth=True
 return ob

def edge(o,r=.008,segments=2):
 if not r:return o
 b=o.modifiers.new('Rounded manufactured edges','BEVEL');b.width=r;b.segments=segments;b.limit_method='ANGLE';b.angle_limit=.45
 n=o.modifiers.new('Weighted normals','WEIGHTED_NORMAL');n.keep_sharp=True
 return o

def box(name,loc,dims,mat,r=.005,rot=None,group=None):
 x,y,z=[a*.5 for a in dims];v=[(-x,-y,-z),(x,-y,-z),(x,y,-z),(-x,y,-z),(-x,-y,z),(x,-y,z),(x,y,z),(-x,y,z)]
 M=Matrix.Identity(3) if rot is None else rot if isinstance(rot,Matrix) else Euler(rot).to_matrix()
 v=[Vector(loc)+M@Vector(a) for a in v];return edge(mesh(name,v,[(0,3,2,1),(4,5,6,7),(0,1,5,4),(1,2,6,5),(2,3,7,6),(3,0,4,7)],mat,group),r)

def tube(name,a,b,r,mat,n=16,r2=None,group=None):
 a,b=Vector(a),Vector(b);d=(b-a).normalized();u=d.cross(Vector((0,0,1) if abs(d.z)<.92 else (0,1,0))).normalized();v=d.cross(u);verts=[p+rr*(cos(2*pi*i/n)*u+sin(2*pi*i/n)*v) for p,rr in [(a,r),(b,r if r2 is None else r2)] for i in range(n)];faces=[(i,(i+1)%n,(i+1)%n+n,i+n) for i in range(n)]+[tuple(range(n-1,-1,-1)),tuple(range(n,2*n))];o=mesh(name,verts,faces,mat,group)
 for f in o.data.polygons:
  if len(f.vertices)==4:f.use_smooth=True
 return o

def sweep(name,points,r,mat,group=None,n=12,closed=False):
 pts=[Vector(p) for p in points];verts=[];faces=[];u=None
 for i,p in enumerate(pts):
  prev=pts[i-1] if i>0 else pts[-1] if closed else p; nxt=pts[(i+1)%len(pts)] if i+1<len(pts) or closed else p;d=(nxt-prev).normalized()
  if u is None:u=d.cross(Vector((0,0,1) if abs(d.z)<.9 else (0,1,0))).normalized()
  else:u=(u-d*u.dot(d)).normalized()
  v=d.cross(u);verts.extend(p+r*(cos(2*pi*j/n)*u+sin(2*pi*j/n)*v) for j in range(n))
 for i in range(len(pts) if closed else len(pts)-1):
  k=(i+1)%len(pts)
  for j in range(n):faces.append((i*n+j,i*n+(j+1)%n,k*n+(j+1)%n,k*n+j))
 if not closed:faces.extend([tuple(range(n-1,-1,-1)),tuple((len(pts)-1)*n+j for j in range(n))])
 return mesh(name,verts,faces,mat,group,True)

def rounded_path(points,frac=.16):
 a=[Vector(q) for q in points]; out=[a[0]]
 for i in range(1,len(a)-1):
  b,c,d=a[i-1],a[i],a[i+1];v=c+(b-c)*frac;w=c+(d-c)*frac
  out.extend((1-t)**2*v+2*t*(1-t)*c+t*t*w for t in [j/5 for j in range(6)])
 out.append(a[-1]);return out

def bent(name,points,r,mat=FRAME,group=None):return sweep(name,rounded_path(points),r,mat,group,n=14)
def panel(name,verts,mat,thick=.018,r=.006,group=None):
 ob=mesh(name,verts,[tuple(range(len(verts)))],mat,group);s=ob.modifiers.new('Formed sheet thickness','SOLIDIFY');s.thickness=thick; s.offset=0;return edge(ob,r)
def bolt(name,p,axis,r=.012,group=None):
 p=Vector(p);d=Vector(axis).normalized();tube(name+' washer',p,p+d*.004,r*1.35,STEEL,16,group=group);tube(name+' hex',p+d*.004,p+d*.011,r,STEEL,6,group=group)
def ring(name,c,profile,mat,group=None,basis=None,n=64):
 c=Vector(c);M=basis or Matrix.Identity(3);verts=[c+M@Vector((x,r*cos(2*pi*j/n),r*sin(2*pi*j/n))) for x,r in profile for j in range(n)];faces=[]
 for i in range(len(profile)):
  k=(i+1)%len(profile)
  for j in range(n):faces.append((i*n+j,i*n+(j+1)%n,k*n+(j+1)%n,k*n+j))
 return mesh(name,verts,faces,mat,group,True)

# The silhouette: narrow nose and cockpit, large exposed wheels, high rear hoop, tapered tail.
# Full length lower perimeter and bent upper rails with triangulation.
for s in (-1,1):
 bent('Lower chassis perimeter rail',[(s*.30,-1.85,.40),(s*.47,-1.35,.37),(s*.66,-.70,.40),(s*.66,.67,.40),(s*.52,1.48,.46),(s*.42,1.83,.56)],.045)
 bent('Raised front shock tower / upper nose rail',[(s*.26,-1.85,.69),(s*.42,-1.42,.89),(s*.50,-.91,1.02),(s*.65,-.48,1.10),(s*.66,-.29,1.11)],.038)
 bent('Cockpit low side access rail',[(s*.65,-.51,1.10),(s*.71,-.30,.68),(s*.71,.51,.68),(s*.65,.82,1.15)],.038)
 bent('Front A-pillar with raked windscreen opening',[(s*.64,-.64,.42),(s*.64,-.59,1.08),(s*.59,-.14,1.80),(s*.59,.14,1.86)],.042)
 bent('Tall main rear roll hoop',[(s*.64,.76,.43),(s*.68,.76,1.44),(s*.63,.70,1.88),(s*.51,.69,1.94)],.045)
 bent('Longitudinal roof rail',[(s*.59,-.14,1.80),(s*.59,.12,1.87),(s*.62,.69,1.94),(s*.54,.98,1.69),(s*.46,1.65,.91)],.040)
 bent('Rear upper engine cradle',[(s*.64,.76,1.17),(s*.55,1.20,1.06),(s*.46,1.68,.88),(s*.42,1.83,.56)],.037)
 tube('Triangulated forward frame stay',(s*.46,-1.40,.38),(s*.49,-.91,1.02),.029,FRAME)
 tube('Front nose diagonal stay',(s*.30,-1.84,.40),(s*.46,-1.37,.89),.030,FRAME)
 tube('Rear cage lower diagonal',(s*.66,.75,.43),(s*.50,1.51,.94),.036,FRAME)
 tube('Rear cage upper diagonal',(s*.62,.74,1.71),(s*.55,1.13,1.04),.028,FRAME)
 tube('Rocker frame reinforcement',(s*.65,-.40,.42),(s*.70,.51,.68),.028,FRAME)
 tube('Side entry hand grip',(s*.63,.70,1.28),(s*.66,.70,1.49),.025,BLACK)
for y,z,w in [(-1.85,.40,.30),(-1.42,.38,.47),(-.64,.40,.65),(.64,.40,.65),(1.54,.47,.51),(1.83,.56,.42),(-1.42,.89,.42),(-.55,1.08,.64),(.76,1.16,.65),(.69,1.94,.52),(-.14,1.80,.59),(1.68,.88,.46)]:tube('Chassis transverse crossmember',(-w,y,z),(w,y,z),.037,FRAME)
tube('Roll hoop diagonal rear brace',(-.57,.75,1.85),(.59,.76,1.16),.027,FRAME)
tube('Roof diagonal stiffener',(-.58,-.12,1.81),(.57,.69,1.91),.026,FRAME)
# Brushed underbody and footwell panels.
box('Flat belly skid', (0,-.17,.375),(1.25,2.13,.050),ALUM,.018)
panel('Angled front skid plate',[(-.53,-1.12,.39),(.53,-1.12,.39),(.30,-1.83,.48),(-.30,-1.83,.48)],ALUM,.027,.008)
box('Cockpit | textured floor',(0,-.08,.426),(1.19,1.43,.047),BLACK,.012)
for s in (-1,1):
 panel('Sand low rocker cladding',[(s*.675,-.63,.47),(s*.705,-.46,.69),(s*.705,.55,.69),(s*.655,.70,.46)],SAND,.022,.010)
 box('Reinforced entry tread',(s*.73,.03,.48),(.15,.83,.052),FRAME,.018)
 for k in range(11):box('Foot step | anti-slip rib',(s*.73,-.34+k*.071,.511),(.125,.022,.012),BLACK,.002)
 for y in [-.47,.08,.54]:bolt('Rocker fastener',(s*.715,y,.60),(s,0,0),.009)
# Low angular sand nose: faceted, layered body panels, forward-open mechanical zones.
panel('Hood crown',[(-.27,-1.77,.80),(.27,-1.77,.80),(.43,-1.30,.99),(.57,-.61,1.13),(-.57,-.61,1.13),(-.43,-1.30,.99)],SAND,.025,.014)
# Main bonnet has two sections to maintain sloped plane; outer edges taper.
for s in (-1,1):
 panel('Faceted bonnet side',[(s*.27,-1.77,.80),(s*.43,-1.30,.99),(s*.57,-.61,1.13),(s*.59,-.61,.91),(s*.37,-1.29,.72),(s*.27,-1.77,.65)],KHAKI,.021,.009)
 panel('Forward side kick panel',[(s*.59,-.61,.91),(s*.57,-.61,1.13),(s*.64,-.34,1.08),(s*.65,-.43,.72),(s*.52,-.65,.64)],SAND,.022,.01)
 for y,z in [(-1.63,.84),(-1.17,1.01),(-.78,1.09)]:bolt('Bonnet quick-release pin',(s*(.33 if y<-1.5 else .44 if y<-1 else .49),y,z),(0,0,1),.012)
# Hood intake inset and small mechanical detail, no insignia.
box('Raised intake bezel',(0,-.93,1.089),(.36,.34,.05),BLACK,.018,rot=(.18,0,0))
for j in range(6):box('Intake louver',(0,-1.07+j*.043,1.113+j*.009),(.32,.019,.019),RIM,.004,rot=(.18,0,0))
panel('Nose fascia',[(-.27,-1.78,.65),(.27,-1.78,.65),(.27,-1.78,.80),(-.27,-1.78,.80)],FRAME,.027,.01)
box('Nose cooling aperture',(0,-1.797,.704),(.50,.028,.105),BLACK,.012)
for i in range(11):box('Grille vertical fin',(-.213+i*.043,-1.817,.704),(.015,.014,.084),RIM,.003)
# Wide desert bumper / bull bar with light nacelles.
bent('Front tubular bumper',[(-.58,-1.69,.55),(-.46,-1.94,.50),(0,-1.99,.50),(.46,-1.94,.50),(.58,-1.69,.55)],.044)
bent('Front bumper upper loop',[(-.37,-1.91,.54),(-.34,-1.92,.81),(.34,-1.92,.81),(.37,-1.91,.54)],.029)
for s in (-1,1):
 tube('Front tow recovery loop lower brace',(s*.43,-1.88,.51),(s*.37,-1.57,.39),.035,FRAME)
 box('Headlamp graphite nacelle',(s*.325,-1.79,.815),(.215,.15,.139),BLACK,.025,rot=(0,0,-s*.10))
 box('Headlamp metallic bezel',(s*.325,-1.875,.815),(.185,.020,.112),ALUM,.014,rot=(0,0,-s*.10))
 for i in range(2):box('Headlight paired LED optic',(s*.325+(i-.5)*.084,-1.891,.815),(.073,.010,.082),LIGHT,.008,rot=(0,0,-s*.10))
 box('Amber front side marker',(s*.455,-1.68,.83),(.061,.053,.041),AMBER,.008)
# Full independent front wishbones, rear links, springs and serviceable uprights.
wheel_specs=[]
def wheel(name,c,r,w,group,basis=None,detail=True):
 c=Vector(c);M=basis or Matrix.Identity(3)
 def q(x,y,z):return c+M@Vector((x,y,z))
 rim=r*.57; half=w*.5
 def radial(x,radius,t):return q(x,radius*cos(t),radius*sin(t))
 profile=[(-half*.72,rim),(-half*.93,r*.72),(-half,r*.83),(-half*.93,r*.91),(-half*.63,r*.966),(0,r*.973),(half*.63,r*.966),(half*.93,r*.91),(half,r*.83),(half*.93,r*.72),(half*.72,rim),(half*.43,rim*.97),(-half*.43,rim*.97)]
 ring(name+' tire carcass',c,profile,RUBBER,group,M,n=72)
 for s in (-1,1):
  ring(name+' subtle sidewall bead ring',c,[(s*half*.91,r*.745),(s*half*.955,r*.76),(s*half*.965,r*.78),(s*half*.92,r*.785)],TREAD,group,M,n=64)
 # Geometric chevron all-terrain blocks; each row staggered.
 for j in range(36 if detail else 30):
  N=36 if detail else 30;theta=2*pi*j/N
  for row in (-1.5,-.5,.5,1.5):
   t=theta+(.038 if int(abs(row)*2)==1 else -.028)+(0.010 if row>0 else -.010)
   radial_dir=Vector((0,cos(t),sin(t)));tangent=Vector((0,-sin(t),cos(t)));lateral=Vector((1,0,0));angle=(.25 if row>0 else -.25)
   xx=lateral*cos(angle)+tangent*sin(angle);yy=-lateral*sin(angle)+tangent*cos(angle)
   A=M@Matrix((xx,yy,radial_dir)).transposed()
   loc=q(row*w*.218,(r-.017 if abs(row)<1 else r-.024)*cos(t),(r-.017 if abs(row)<1 else r-.024)*sin(t))
   box(name+' staggered tread lug',loc,(w*.20,r*.131,.037 if detail else .032),TREAD,.003,A,group)
 # Actual beadlock shape and separate spokes, lug nuts and brake rotor.
 ring(name+' alloy barrel',c,[(-half*.82,rim*.94),(-half*.82,rim*1.01),(-half*.65,rim*1.035),(-half*.48,rim*.95),(half*.48,rim*.95),(half*.65,rim*1.035),(half*.82,rim*1.01),(half*.82,rim*.94)],RIM,group,M)
 for s in (-1,1):
  x=s*half*.84
  ring(name+' beadlock ring',c,[(x,rim*.91),(x+s*.018,rim*.91),(x+s*.018,rim*1.025),(x,rim*1.025)],ALUM,group,M)
  for j in range(18):
   t=2*pi*j/18;pt=radial(x+s*.018,rim*.974,t);bolt(name+' beadlock bolt',pt,M@Vector((s,0,0)),.0058,group)
  # Spokes are tapered machined trapezoids in the local wheel plane.
  for j in range(6):
   t=2*pi*j/6;verts=[radial(x,rad,t+off) for rad,off in [(rim*.24,-.26),(rim*.90,-.10),(rim*.90,.18),(rim*.24,.34)]]
   panel(name+' six-spoke alloy',verts,RIM,.026,.004,group)
  tube(name+' hub',q(s*half*.55,0,0),q(s*half*.93,0,0),rim*.27,RIM,24,group=group)
  tube(name+' hub center cap',q(s*half*.93,0,0),q(s*half*1.0,0,0),rim*.13,ALUM,24,group=group)
  for j in range(5):bolt(name+' wheel lug',radial(s*half*.94,rim*.19,2*pi*j/5),M@Vector((s,0,0)),.009,group)
 ring(name+' brake rotor',c,[(-.026,rim*.38),(-.026,rim*.82),(.026,rim*.82),(.026,rim*.38)],STEEL,group,M)

def shock(name,a,b):
 a,b=Vector(a),Vector(b);d=(b-a).normalized();l=(b-a).length;u=d.cross(Vector((0,1,0))).normalized();v=d.cross(u)
 tube(name+' cylinder',a+d*l*.33,b,.047,ENGINE,20);tube(name+' chrome shaft',a,a+d*l*.50,.021,STEEL,20)
 for t in (.12,.85):tube(name+' spring perch',a+d*(l*t-.008),a+d*(l*t+.008),.076,ALUM,24)
 points=[a+d*l*(.13+.70*i/160)+.066*(cos(i/160*2*pi*7)*u+sin(i/160*2*pi*7)*v) for i in range(161)]
 sweep(name+' 7-turn bronze coil',points,.008,COIL,n=8)
 part();tube(name+' remote reservoir',b+Vector((0,.085,-.14)),b+Vector((0,.085,.035)),.035,ALUM,18)
for front,y,r,w,track in [(True,-1.30,.435,.275,1.83),(False,1.30,.455,.320,1.94)]:
 for s,side in [(-1,'L'),(1,'R')]:
  c=Vector((s*track/2,y,r));tag=('F' if front else 'R')+side
  g=root('wheel_'+tag,c,CH);wheel_specs.append({'node':'wheel_'+tag,'pivot_gltf_m':[float(c.x),float(c.z),float(-c.y)],'radius_nominal_m':r,'width_m':w,'steering':front,'driven':not front})
  wheel(tag,c,r,w,g)
  kn=Vector((s*(track/2-w*.5-.028),y,r));lo=kn+Vector((0,0,-.12));hi=kn+Vector((0,0,.135))
  sp='suspension_'+tag;part(sp+'_hub',c)
  tube(tag+' upright',lo,hi,.052,ENGINE,20)
  tube(tag+' fixed hub spindle',kn,c,.061,ENGINE,20)
  box(tag+' brake caliper',(kn.x,y+.12,r+.03),(.084,.108,.13),ENGINE,.017)
  if front:
   part(sp+'_arms',(s*.395,y,r),kn)
   for z,outer in [(.39,lo),(.74,hi)]:
    x=s*(.39 if z<.5 else .40)
    a=(x,y-.25,z);b=(x,y+.25,z)
    tube(tag+' wishbone forward arm',a,outer,.026,FRAME);tube(tag+' wishbone rear arm',b,outer,.026,FRAME);tube(tag+' wishbone crossbrace',a,b,.022,FRAME)
    for pp in [a,b]:tube(tag+' arm rubber bushing',(pp[0],pp[1]-.035,pp[2]),(pp[0],pp[1]+.035,pp[2]),.040,BLACK,16)
   part(sp+'_tie_rod',(s*.35,y,r),kn)
   tube(tag+' steering tie rod',(s*.35,y+.17,.58),(kn.x,y+.105,r+.045),.015,STEEL)
   foot,eye=lo+Vector((-s*.055,.04,.04)),(s*.45,y+.055,.98)
   upright_part(sp+'_coilover',foot,eye,(abs(foot.x)-.395)/(abs(kn.x)-.395))
   shock(tag+' front damper',foot,eye)
  else:
   part(sp+'_arm',(s*.58,.56,r),(s*.58,y,r));tube(tag+' trailing arm',(s*.58,.56,.49),lo,.042,FRAME)
   part(sp+'_link',(s*.42,.65,r),(s*.42,y,r));tube(tag+' trailing link',(s*.42,.65,.60),hi,.034,FRAME)
   part(sp+'_lateral_link',(s*.40,y,r),kn);tube(tag+' lateral link',(s*.40,y+.12,.50),lo,.025,STEEL)
   part(sp+'_shaft',(s*.18,y,r),kn);tube(tag+' rear half shaft',(s*.18,y,.55),kn,.031,STEEL)
   for k in range(4):
    a=Vector((s*.19,y,.55)).lerp(kn,.08+k*.035);b=Vector((s*.19,y,.55)).lerp(kn,.10+k*.035);tube(tag+' CV boot rib',a,b,.045,BLACK,18)
   foot,eye=lo+Vector((-s*.055,-.035,.035)),(s*.52,y-.24,1.13)
   upright_part(sp+'_coilover',foot,eye,(foot.y-.56)/(y-.56))
   shock(tag+' rear coilover',foot,eye)
# Rear/forward narrow open fenders, leaving sidewalls and suspension visible.
def mudguard(name,c,r,w,s):
 cx,cy,cz=c;sp='suspension_R'+('L' if s<0 else 'R');part(sp+'_hub',c);vs=[];faces=[];n=24
 for j in range(n+1):
  t=(.23+.57*j/n)*pi
  for u in (-1,-.60,.60,1):
   rr=r+.075-.018*abs(u);vs.append((cx+u*w*.56,cy+rr*cos(t),cz+rr*sin(t)))
 for j in range(n):
  for k in range(3):a=j*4+k;faces.append((a,a+1,a+5,a+4))
 o=mesh(name,vs,faces,BLACK,None,True);mod=o.modifiers.new('Molded guard thickness','SOLIDIFY');mod.thickness=.010;edge(o,.003)
 part(sp+'_guard',(s*.46,cy,cz),(cx-s*w*.34,cy,cz))
 for yy in (-.20,.20):tube(name+' mount',(s*.46,cy+yy,cz+.51),(cx-s*w*.34,cy+yy,cz+.43),.014,FRAME)
 part()
# Floating rear fenders only; front wheels deliberately completely exposed.
for s in (-1,1):mudguard('Rear floating splash guard',(s*.97,1.30,.455),.455,.32,s)
# Ergonomic two-seat cabin. Each seat has a formed back, separate padded bolsters, harness slots.
for s in (-1,1):
 x=s*.34
 for xx in (x-.19,x+.19):box('Seat rail',(xx,.15,.47),(.050,.64,.053),ALUM,.004)
 box('Bucket seat lower shell',(x,.11,.585),(.49,.53,.20),BLACK,.067)
 box('Seat cushion main pad',(x,.08,.683),(.36,.44,.105),FABRIC,.044,rot=(.10,0,0))
 box('Seat cushion inset',(x,.045,.737),(.255,.30,.017),PAD,.014,rot=(.10,0,0))
 for ss in (-1,1):
  box('Seat thigh bolster',(x+ss*.18,.08,.72),(.10,.43,.115),FABRIC,.043,rot=(.10,0,-ss*.06))
 # Seat back rakes rearwards (positive Y at top).
 a=Vector((x,.36,.83));b=Vector((x,.53,1.42));d=(b-a).normalized();rot=Euler((-.28,0,0)).to_matrix()
 box('Seat back | composite structural shell',(x,.445,1.105),(.47,.135,.72),BLACK,.069,rot)
 box('Seat back | upholstered central pad',(x,.371,1.09),(.335,.085,.57),FABRIC,.045,rot)
 box('Seat back | lumbar insert',(x,.322,.99),(.236,.027,.265),PAD,.012,rot)
 box('Seat back | padded headrest',(x,.427,1.39),(.31,.09,.19),FABRIC,.045,rot)
 for ss in (-1,1):
  box('Seat torso lateral bolster',(x+ss*.18,.352,1.10),(.10,.15,.50),FABRIC,.04,rot)
  box('Harness opening trim',(x+ss*.10,.43,1.325),(.079,.029,.045),ALUM,.009,rot)
  # Seat belts lay neatly against empty seat, hardware at base.
  panel('Shoulder harness webbing',[(x+ss*.10-.026,.415,1.31),(x+ss*.10+.026,.415,1.31),(x+ss*.06+.026,.258,.85),(x+ss*.06-.026,.258,.85)],BELT,.008,.003)
  box('Seat belt buckle',(x+ss*.07,.246,.86),(.057,.033,.075),BLACK,.009,rot=(.19,0,-ss*.20))
 # Harness anchor rail behind seat.
 tube('Seat back support',(x-.21,.65,.76),(x+.21,.65,.76),.024,FRAME)
# Dashboard faces the cabin, small analogue dials and central utility controls.
box('Dashboard | satin instrument housing',(0,-.515,1.105),(1.17,.23,.22),BLACK,.045,rot=(-.10,0,0))
box('Dashboard | upper sand trim',(0,-.565,1.213),(1.13,.14,.048),SAND,.016)
for i,r in enumerate([.067,.056,.046]):
 x=-.40+i*.132;z=1.142
 tube('Gauge | black case',(x,-.392,z),(x,-.365,z),r,BLACK,32)
 tube('Gauge | brushed bezel',(x,-.365,z),(x,-.351,z),r*.94,ALUM,32)
 tube('Gauge | dark face',(x,-.351,z),(x,-.348,z),r*.83,DISPLAY,32)
 for j in range(9):
  a=(-.20+j*.30)*pi;pt=(x+r*.62*cos(a),-.346,z+r*.62*sin(a));box('Gauge dial tick',pt,(.006,.003,.014),WHITE,.001,rot=(0,-a+pi/2,0))
 tube('Gauge needle',(x,-.344,z),(x+r*.54*cos(1.05),-.344,z+r*.54*sin(1.05)),.003,RED,8)
box('Center nav display casing',(.115,-.392,1.147),(.234,.030,.131),FRAME,.012)
box('Center nav display screen',(.115,-.372,1.147),(.207,.008,.106),DISPLAY,.008)
for i in range(5):box('Display visual status bar',(.036+i*.035,-.366,1.112+i*.012),(.021,.004,.014),WHITE,.002)
for i in range(5):
 x=-.03+i*.071;box('Dashboard rocker switch',(x,-.37,1.015),(.041,.032,.055),BLACK,.006);box('Switch indicator',(x,-.351,1.027),(.022,.005,.009),AMBER,.002)
box('Passenger glovebox panel',(.405,-.365,1.122),(.29,.019,.14),KHAKI,.01)
box('Glovebox latch',(.405,-.35,1.11),(.065,.021,.022),BLACK,.005)
bent('Passenger dashboard grab handle',[(.23,-.33,1.01),(.23,-.28,1.05),(.56,-.28,1.05),(.56,-.33,1.01)],.022,FRAME)
# Steering column and dished three-spoke steering wheel on left.
sc=Vector((-.34,-.235,1.105));axis=Vector((0,.91,.41)).normalized();v=axis.cross(Vector((1,0,0))).normalized();u=Vector((1,0,0));tube('Steering column',(-.34,-.53,.97),sc,.030,ENGINE,20)
sweep('Steering wheel | textured rim',[sc+.162*(cos(2*pi*j/64)*u+sin(2*pi*j/64)*v) for j in range(64)],.020,BLACK,n=12,closed=True)
tube('Steering wheel | center hub',sc-axis*.016,sc+axis*.022,.056,RIM,24)
for j in range(3):
 t=pi/2+2*pi*j/3;tube('Steering wheel spoke',sc-axis*.007,sc+.145*(cos(t)*u+sin(t)*v),.018,ALUM,12)
for xx in [-.45,-.28]:
 tube('Pedal lever',(xx,-.45,.52),(xx,-.36,.63),.013,STEEL)
 box('Pedal foot pad',(xx,-.34,.63),(.079,.028,.12),BLACK,.006,rot=(.27,0,0))
 for k in range(4):box('Pedal pad tread',(xx,-.319,.59+k*.021),(.065,.012,.008),ALUM,.001)
box('Center console | transmission tunnel',(0,.05,.57),(.14,.66,.23),FRAME,.024)
tube('Gear selector shaft',(0,-.10,.690),(0,-.055,.865),.014,STEEL,14)
box('Gear selector knob',(0,-.055,.87),(.070,.075,.05),BLACK,.020)
bent('Parking brake handle',[(0,.15,.67),(0,.22,.75),(0,.36,.75)],.019,BLACK)
# Mirrors clipped to raked forward pillars.
for s in (-1,1):
 bent('Mirror stalk',[(s*.61,-.41,1.36),(s*.72,-.44,1.45),(s*.83,-.47,1.46)],.014,FRAME)
 box('External mirror housing',(s*.83,-.47,1.46),(.22,.072,.135),BLACK,.024,rot=(0,0,s*.14))
 box('External mirror reflective inset',(s*.83,-.428,1.46),(.187,.012,.105),STEEL,.015,rot=(0,0,s*.14))
# Engine bay and utility storage: exposed transaxle, cooling fins, exhaust and raised rack.
box('Rear mounted engine | crankcase',(0,1.14,.69),(.59,.62,.40),ENGINE,.042)
box('Rear differential | gearbox',(0,1.50,.59),(.34,.36,.28),ENGINE,.04)
for s in (-1,1):
 box('Opposed engine bank',(s*.29,1.17,.79),(.28,.39,.27),ENGINE,.025,rot=(0,s*.12,0))
 for k in range(8):box('Cylinder cooling fin',(s*.33,1.17,.677+k*.032),(.32,.43,.014),ALUM,.004)
 tube('Engine axle flange',(s*.12,1.30,.55),(s*.23,1.30,.55),.086,RIM,22)
 bent('Exhaust manifold',[(s*.35,1.07,.69),(s*.49,1.13,.58),(s*.47,1.54,.58),(s*.40,1.67,.66)],.029,EXHAUST)
 tube('Exhaust silencer',(s*.43,1.29,.70),(s*.43,1.76,.70),.067,EXHAUST,24)
 tube('Exhaust exit pipe',(s*.43,1.76,.70),(s*.43,1.87,.70),.036,STEEL,24)
 tube('Exhaust dark outlet',(s*.43,1.87,.70),(s*.43,1.874,.70),.027,BLACK,24)
 # Side engine protection and accessory sand panel.
 panel('Rear quarter cooling panel',[(s*.62,.78,.96),(s*.55,1.15,1.03),(s*.50,1.36,.90),(s*.55,1.22,.81),(s*.62,.83,.80)],SAND,.022,.008)
 for j in range(5):box('Rear cooling panel vent',(s*(.612-j*.012),.87+j*.062,.895),(.015,.031,.083),BLACK,.004,rot=(.20,0,-s*.13))
# Rear radiator exposed through inclined frame.
box('Rear heat exchanger housing',(0,1.75,.91),(.79,.12,.33),FRAME,.021)
box('Radiator core',(0,1.819,.91),(.70,.025,.26),BLACK,.005)
for i in range(23):box('Vertical radiator fin',(-.33+i*.030,1.837,.91),(.008,.010,.24),ENGINE,.001)
for s in (-1,1):
 box('Tail lamp housing',(s*.37,1.80,1.095),(.21,.11,.13),FRAME,.017)
 box('Tail light red lens',(s*.37,1.862,1.106),(.16,.015,.071),RED,.007)
 box('Rear turn indicator',(s*.37,1.865,1.057),(.16,.015,.021),AMBER,.004)
bent('Rear bumper and recovery frame',[(-.52,1.65,.53),(-.49,1.93,.51),(.49,1.93,.51),(.52,1.65,.53)],.041)
# Raised rack gives the old desert-racer stepped silhouette, but serves expedition cargo.
for s in (-1,1):
 tube('Expedition rack longitudinal rail',(s*.53,.76,1.22),(s*.45,1.64,1.11),.027,FRAME)
 bent('Rack raised side retaining rail',[(s*.53,.75,1.22),(s*.55,.80,1.36),(s*.47,1.61,1.25),(s*.45,1.64,1.11)],.024,FRAME)
for i in range(8):
 t=i/7;y=.80+t*.80;w=.53-.08*t;z=1.22-.10*t
 box('Rack slatted load bed',(0,y,z),(2*w,.070,.027),ALUM,.006)
# Flat spare wheel sloped towards the rear, with axle pointing upwards.
spare_c=(0,1.19,1.37);axis=Vector((0,.34,.94)).normalized();BASIS=Vector((1,0,0)).rotation_difference(axis).to_matrix()
spare=root('spare_wheel | fixed utility cargo',spare_c,CH)
wheel('SPARE',spare_c,.402,.235,spare,BASIS,False)
# Spare is physically supported by the slats; central retaining cap crosses the hub.
tube('Spare spare-wheel fastener',Vector(spare_c)+axis*.12,Vector(spare_c)+axis*.18,.045,ALUM,20,group=spare)
for s in (-1,1):
 # Small rugged side utility boxes below rack edge, distinct from fuel cells.
 box('External cargo case',(s*.465,.95,1.105),(.20,.29,.26),CAN,.026)
 box('Cargo lid',(s*.465,.95,1.233),(.213,.305,.038),FRAME,.009)
 for yy in (.86,1.04):box('Cargo case retaining strap',(s*.465,yy,1.107),(.213,.035,.28),BELT,.005)
# Roof rack light bar, top profile remains open and angular. No weapon mounts.
for s in (-1,1):tube('Auxiliary lamp mounting tab',(s*.40,-.14,1.81),(s*.40,-.15,1.88),.015,FRAME)
box('Roof auxiliary lightbar housing',(0,-.16,1.89),(.94,.105,.104),BLACK,.014)
for i in range(8):
 x=-.407+i*.116;box('Lightbar individual LED module',(x,-.218,1.892),(.100,.015,.073),RIM,.006);box('Lightbar optical element',(x,-.229,1.892),(.087,.007,.060),LIGHT,.004)
# Antenna and front low recovery eyes, functional visual accents only.
tube('Rear radio whip mounting stud',(.52,.75,1.83),(.52,.75,1.91),.018,BLACK,16)
tube('Flexible radio whip',(.52,.75,1.91),(.52,.81,2.14),.005,BLACK,10,r2=.003)
# Studio uses neutral ground, real shadows and broad light like the motorcycle renders.
def studio_move(o):
 for col in list(o.users_collection):col.objects.unlink(o)
 studio.objects.link(o);return o
floor=material('Studio | pale concrete',(.23,.25,.25),.75)
bpy.ops.mesh.primitive_plane_add(size=2000,location=(0,0,-.012));plane=studio_move(bpy.context.object);plane.name='Preview floor (not exported)';plane.data.materials.append(floor)
world=bpy.data.worlds.new('Studio neutral');world.use_nodes=True;world.node_tree.nodes.get('Background').inputs[0].default_value=(.30,.32,.35,1);world.node_tree.nodes.get('Background').inputs[1].default_value=.5;scene.world=world

def area(name,pos,energy,size,color):
 d=bpy.data.lights.new(name,'AREA');d.energy=energy;d.shape='DISK';d.size=size;d.color=color;o=bpy.data.objects.new(name,d);studio.objects.link(o);o.location=pos;o.rotation_euler=(Vector((0,0,.8))-o.location).to_track_quat('-Z','Y').to_euler()
area('Key | warm broad daylight',(3,-5,6),1800,5,(1,.91,.8));area('Fill | neutral sky',(-5,-1,4),1250,4,(.80,.89,1));area('Rim | back highlight',(1,5,5),2000,4,(1,.96,.85));area('Nose detail',(0,-5,2.5),300,3,(.92,.97,1))
def cam(name,pos,target,scale):
 d=bpy.data.cameras.new(name);d.type='ORTHO';d.ortho_scale=scale;o=bpy.data.objects.new(name,d);studio.objects.link(o);o.location=pos;o.rotation_euler=(Vector(target)-o.location).to_track_quat('-Z','Y').to_euler();return o
hero=cam('CAM 01 | Front three-quarter',(5.6,-7.2,3.8),(0,0,.93),5.18)
rear=cam('CAM 02 | Rear three-quarter',(-5.9,6.7,3.9),(0,0,.95),5.18)
side=cam('CAM 03 | Side profile',(12,0,2.1),(0,0,1.02),4.8)
scene.camera=hero;scene.render.engine='CYCLES';scene.cycles.samples=args.samples;scene.cycles.use_denoising=False;scene.cycles.use_adaptive_sampling=True;scene.cycles.adaptive_threshold=.055;scene.cycles.max_bounces=5
scene.render.resolution_x=1440;scene.render.resolution_y=1000;scene.render.resolution_percentage=100;scene.render.image_settings.file_format='PNG';scene.view_settings.view_transform='AgX';scene.view_settings.look='AgX - Medium High Contrast';scene.render.threads_mode='FIXED';scene.render.threads=8
for screen in bpy.data.screens:
 for ar in screen.areas:
  if ar.type=='VIEW_3D':
   ar.spaces.active.region_3d.view_distance=6.4;ar.spaces.active.region_3d.view_location=(0,0,.98);ar.spaces.active.region_3d.view_rotation=hero.rotation_euler.to_quaternion();ar.spaces.active.shading.type='MATERIAL'
bpy.ops.object.select_all(action='DESELECT');CH.select_set(True);bpy.context.view_layer.objects.active=CH;bpy.context.preferences.filepaths.save_version=0
bpy.ops.wm.save_as_mainfile(filepath=str(OUT/'aowis_desert_expedition_buggy.blend'))
# Export only model geometry. Preserve each independent wheel's axle-centred pivot.
objects=[o for o in asset.objects if o.type=='MESH'];groups={}
for o in objects:groups.setdefault((o.parent.name,o.data.materials[0].name),[]).append(o)
bpy.ops.object.select_all(action='DESELECT');print('MERGING',len(objects),'parts into',len(groups),'assembly-material meshes',flush=True)
for (parent,mat),obs in groups.items():
 for o in obs:o.select_set(True)
 bpy.context.view_layer.objects.active=obs[0];bpy.ops.object.convert(target='MESH');selected=list(bpy.context.selected_objects);bpy.context.view_layer.objects.active=selected[0]
 if len(selected)>1:bpy.ops.object.join()
 target=bpy.context.view_layer.objects.active;target.name=parent+' | '+mat;target.select_set(False)
for o in asset.objects:o.select_set(True)
bpy.context.view_layer.objects.active=CH
bpy.ops.export_scene.gltf(filepath=str(OUT/'aowis_desert_expedition_buggy.glb'),export_format='GLB',use_selection=True,export_apply=True,export_yup=True,export_materials='EXPORT',export_cameras=False,export_lights=False)
metadata={'asset':'AOWIS Desert Expedition Buggy','units':'metres','gltf_axes':'+Y up, +Z forward, +X right','origin':'ground plane at mid-wheelbase','wheelbase_m':2.60,'front_track_m':1.83,'rear_track_m':1.94,'wheel_nodes':wheel_specs,'driver_seat_center_gltf_m':[-.34,.74,-.08],'driver_eye_nominal_gltf_m':[-.34,1.39,-.29],'notes':'Visual asset only; wheel local X axes are aligned to vehicle right. Suspension parts are nodes named suspension_<wheel>_<part> that follow their wheel. Nominal tire radius excludes small mesh tolerances.'}
(OUT/'buggy_metadata.json').write_text(json.dumps(metadata,indent=2)+'\n')
if not args.no_render:
 for n,c in [('front',hero),('rear',rear),('side',side)]:
  if args.view not in ('all',n):continue
  scene.camera=c;scene.render.filepath=str(OUT/('buggy_'+n+'.png'));bpy.ops.render.render(write_still=True)
print('COMPLETE',OUT,flush=True)
