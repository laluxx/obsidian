# Builds one GLB per part set of the car pack. args: src outdir; env SET
import bpy,sys,json,struct,os
import numpy as np
from mathutils import Matrix,Vector
src,out=sys.argv[sys.argv.index('--')+1:]
def img(n,nc,size):
    i=bpy.data.images.load(f"{src}/{n}.png",check_existing=False)
    if nc: i.colorspace_settings.name='Non-Color'
    if i.size[0]>size: i.scale(size,size); i.pack()
    return i
def red(n,size,shape=None):
    i=img(n,True,size)
    if shape and tuple(i.size)!=shape: i.scale(*shape)
    q=np.empty(i.size[0]*i.size[1]*4,dtype=np.float32); i.pixels.foreach_get(q); return q[0::4],tuple(i.size)
def material(t,size):
    m=bpy.data.materials.new(t); m.use_nodes=True; nt=m.node_tree; b=nt.nodes['Principled BSDF']; L=nt.links.new
    def tex(im): x=nt.nodes.new('ShaderNodeTexImage'); x.image=im; return x.outputs[0]
    L(tex(img(t+'_albedo',False,size)),b.inputs['Base Color'])
    g,shape=red(t+'_roughness',size); px=np.ones(len(g)*4,dtype=np.float32); px[1::4]=g; px[2::4]=red(t+'_metallic',size,shape)[0]
    ao=os.path.exists(f"{src}/{t}_AO.png")
    if ao: px[0::4]=red(t+'_AO',size,shape)[0]
    o=bpy.data.images.new(t+'_orm',*shape,alpha=False); o.colorspace_settings.name='Non-Color'; o.pixels.foreach_set(px); o.file_format='PNG'; o.pack()
    s=nt.nodes.new('ShaderNodeSeparateColor'); L(tex(o),s.inputs[0]); L(s.outputs['Green'],b.inputs['Roughness']); L(s.outputs['Blue'],b.inputs['Metallic'])
    n=nt.nodes.new('ShaderNodeNormalMap'); L(tex(img(t+'_normal',True,size)),n.inputs['Color']); L(n.outputs[0],b.inputs['Normal'])
    return m
SETS={'cutter-low':[(7,'Car_4','Car'),(8,'Car_equip_6','Armour'),(11,'Car_Lifter','Lift')],
      'cutter-high':[(10,'Car_4','Car'),(9,'Car_equip_6','Armour'),(12,'Car_Lifter_2','Lift')],
      'garage-props':[(0,'Car_equip_4','Wheels'),(1,'Deco','Paint'),(2,'Deco_2','Can'),(3,'Deco_3','Sprays'),(4,'Deco_3','Gas'),(5,'Deco_3','Bottle')]}
want=os.environ['SET']; cars=want!='garage-props'; size=2048 if cars else 1024
bpy.ops.wm.read_factory_settings(use_empty=True)
mats={}; objs=[]
for i,t,name in SETS[want]:
    bpy.ops.wm.obj_import(filepath=f"{src}/model_{i}.obj",forward_axis='NEGATIVE_Z',up_axis='Y'); o=bpy.context.selected_objects[0]
    o.name=name; o.data.name=name
    if t not in mats: mats[t]=material(t,size)
    o.data.materials.clear(); o.data.materials.append(mats[t]); o.matrix_world=Matrix.Translation((1.05,-0.8,2.05))@Matrix.Scale(0.0195,4)@o.matrix_world; objs.append(o)
if cars: # further paint jobs, carried by specks that are removed again below
    for t in ['Car_equip_4','Car_equip_5']:
        me=bpy.data.meshes.new('alt_'+t); me.from_pydata([(0,0,0),(1e-2,0,0),(0,1e-2,0)],[],[(0,1,2)]); me.uv_layers.new(); o=bpy.data.objects.new('alt_'+t,me)
        bpy.context.collection.objects.link(o); me.materials.append(material(t,1024))
f=f"{out}/{want}.glb"
bpy.ops.export_scene.gltf(filepath=f,export_format='GLB',export_image_format='AUTO',export_tangents=False,export_yup=True)
if cars:
    b=open(f,'rb').read(); n=struct.unpack('<I',b[12:16])[0]; j=json.loads(b[20:20+n]); rest=b[20+n:]
    mi={m['name']:k for k,m in enumerate(j['materials'])}
    j['scenes'][0]['nodes']=[k for k in j['scenes'][0]['nodes'] if not j['nodes'][k]['name'].startswith('alt_')]
    j['extensionsUsed']=sorted(set(j.get('extensionsUsed',[])+['KHR_materials_variants']))
    j.setdefault('extensions',{})['KHR_materials_variants']={'variants':[{'name':'Scrap'},{'name':'Yellow'},{'name':'Blue'}]}
    for m in j['meshes']:
        if m['name']=='Armour': m['primitives'][0].setdefault('extensions',{})['KHR_materials_variants']={'mappings':[{'material':mi[x],'variants':[k]} for k,x in enumerate(['Car_equip_6','Car_equip_4','Car_equip_5'])]}
    t=json.dumps(j,separators=(',',':')).encode(); t+=b' '*(-len(t)%4)
    open(f,'wb').write(struct.pack('<III',0x46546C67,2,20+len(t)+len(rest))+struct.pack('<II',len(t),0x4E4F534A)+t+rest)
bpy.context.view_layer.update()
for o in objs:
    c=[o.matrix_world@Vector(v) for v in o.bound_box]; print('BOX',want,o.name,[round(min(v[a] for v in c),2) for a in range(3)],[round(max(v[a] for v in c),2) for a in range(3)])
