#!/usr/bin/env python3
"""Validate the standalone buggy GLB, wheel pivots and geometry buffers (requires NumPy)."""
import json,struct,sys
from pathlib import Path
import numpy as np
raw=Path(sys.argv[1]).read_bytes();magic,version,size=struct.unpack_from('<4sII',raw)
assert (magic,version,size)==(b'glTF',2,len(raw))
n,t=struct.unpack_from('<I4s',raw,12);assert t==b'JSON';doc=json.loads(raw[20:20+n]);m,t=struct.unpack_from('<I4s',raw,20+n);assert t==b'BIN\0';blob=memoryview(raw)[28+n:28+n+m];assert len(blob)==m
nodes=doc['nodes'];assert len(doc['scenes'])==1 and not doc.get('cameras') and not doc.get('extensionsRequired')
for nr in doc.get('nodes',[]):assert 'KHR_lights_punctual' not in nr.get('extensions',{})
expected={'wheel_FL':[-.915,.435,1.30],'wheel_FR':[.915,.435,1.30],'wheel_RL':[-.97,.455,-1.30],'wheel_RR':[.97,.455,-1.30]}
ids={name:next(i for i,node in enumerate(nodes) if node.get('name')==name and 'mesh' not in node) for name in expected};root=next(i for i,node in enumerate(nodes) if 'mesh' not in node and node.get('name','').startswith('00 CHASSIS | origin'))
assert set(ids.values())<=set(nodes[root]['children'])

def mat(o):
 if 'matrix' in o:return np.array(o['matrix']).reshape(4,4).T
 x,y,z,w=o.get('rotation',[0,0,0,1]);M=np.eye(4);M[:3,:3]=np.array([[1-2*(y*y+z*z),2*(x*y-z*w),2*(x*z+y*w)],[2*(x*y+z*w),1-2*(x*x+z*z),2*(y*z-x*w)],[2*(x*z-y*w),2*(y*z+x*w),1-2*(x*x+y*y)]])@np.diag(o.get('scale',[1,1,1]));M[:3,3]=o.get('translation',[0,0,0]);return M

def data(i):
 a=doc['accessors'][i];v=doc['bufferViews'][a['bufferView']];assert v['buffer']==0;types={5126:'<f4',5125:'<u4',5123:'<u2',5121:'u1'};dtype=np.dtype(types[a['componentType']]);d={'SCALAR':1,'VEC2':2,'VEC3':3,'VEC4':4}[a['type']];start=v.get('byteOffset',0)+a.get('byteOffset',0);stride=v.get('byteStride',d*dtype.itemsize)
 assert start+(a['count']-1)*stride+d*dtype.itemsize<=v.get('byteOffset',0)+v['byteLength']<=len(blob)
 return np.ndarray((a['count'],d),dtype=dtype,buffer=blob,offset=start,strides=(stride,dtype.itemsize))
world={};corners={};tri=0;prims=0;vs=0;minv=np.full(3,np.inf);maxv=-minv.copy()

def visit(i,parent,which=None):
 global tri,prims,vs,minv,maxv
 n=nodes[i];M=parent@mat(n);assert i not in world;world[i]=M;name=n.get('name','');which=name if name in expected else which
 if 'mesh' in n:
  for p in doc['meshes'][n['mesh']]['primitives']:
   assert p.get('mode',4)==4;pos=data(p['attributes']['POSITION']);normal=data(p['attributes']['NORMAL']);assert len(pos)==len(normal) and np.isfinite(pos).all() and np.isfinite(normal).all();assert (np.linalg.norm(normal,axis=1)>.90).all();ind=data(p['indices']);assert len(ind)%3==0 and ind.max()<len(pos) and p['material']<len(doc['materials']);verts=pos@M[:3,:3].T+M[:3,3];minv=np.minimum(minv,verts.min(axis=0));maxv=np.maximum(maxv,verts.max(axis=0));tri+=len(ind)//3;prims+=1;vs+=len(pos)
   if which:corners.setdefault(which,[]).append(verts)
 for child in n.get('children',[]):visit(child,M,which)
for i in doc['scenes'][doc.get('scene',0)]['nodes']:visit(i,np.eye(4))
assert len(world)==len(nodes);assert np.allclose(world[root],np.eye(4),atol=.00001)
wheel_report={}
for key,i in ids.items():
 assert np.allclose(world[i][:3,3],expected[key],atol=.0001),(key,world[i]);assert np.allclose(world[i][:3,0],[1,0,0],atol=.0001),key
 verts=np.concatenate(corners[key]);center=np.array(expected[key]);radius=np.linalg.norm((verts-center)[:,1:],axis=1).max();width=np.ptp(verts[:,0]);assert abs(radius-center[1])<.025,(key,radius);assert abs(verts[:,1].min())<.025;assert .25<width<.36,(key,width)
 wheel_report[key]={'pivot_m':center.tolist(),'radius_m':round(float(radius),5),'width_m':round(float(width),5)}
assert -.025<minv[1]<.025;assert np.all((maxv-minv)>[2,1.8,3.8])
print(json.dumps({'triangles':tri,'vertices':vs,'mesh_nodes':len(doc['meshes']),'draw_primitives':prims,'materials':len(doc['materials']),'bounds_min_m':minv.tolist(),'bounds_max_m':maxv.tolist(),'dimensions_width_height_length_m':(maxv-minv).tolist(),'wheel_validation':wheel_report,'no_studio_objects':True},indent=2))
