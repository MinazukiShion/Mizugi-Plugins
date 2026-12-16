#!/usr/bin/env python3
"""Structural validator for FBX 7.4 binary files emitted by ExportFBXNative."""
import argparse
import collections
import math
import struct
import sys
import zlib

MAGIC = b"Kaydara FBX Binary  \x00\x1a\x00"
NULL_RECORD = b"\x00" * 13

class FBXError(Exception):
    pass

class Reader:
    def __init__(self, data):
        self.data = data

    def prop(self, pos, limit):
        d = self.data
        if pos >= limit:
            raise FBXError("property starts outside property list")
        typ = chr(d[pos]); pos += 1
        if typ == 'Y':
            val = struct.unpack_from('<h', d, pos)[0]; pos += 2
        elif typ == 'C':
            val = d[pos] != 0; pos += 1
        elif typ == 'I':
            val = struct.unpack_from('<i', d, pos)[0]; pos += 4
        elif typ == 'F':
            val = struct.unpack_from('<f', d, pos)[0]; pos += 4
        elif typ == 'D':
            val = struct.unpack_from('<d', d, pos)[0]; pos += 8
        elif typ == 'L':
            val = struct.unpack_from('<q', d, pos)[0]; pos += 8
        elif typ in ('S', 'R'):
            n = struct.unpack_from('<I', d, pos)[0]; pos += 4
            val = d[pos:pos+n]; pos += n
            if len(val) != n:
                raise FBXError("truncated string/raw property")
            if typ == 'S':
                val = val.decode('utf-8', 'replace')
        elif typ in ('f', 'd', 'i', 'l', 'b', 'c'):
            count, encoding, compressed_len = struct.unpack_from('<III', d, pos); pos += 12
            item_size = {'f':4, 'd':8, 'i':4, 'l':8, 'b':1, 'c':1}[typ]
            raw = d[pos:pos+compressed_len]; pos += compressed_len
            if len(raw) != compressed_len:
                raise FBXError("truncated array property")
            if encoding == 0:
                payload = raw
            elif encoding == 1:
                payload = zlib.decompress(raw)
            else:
                raise FBXError("unknown array encoding %d" % encoding)
            if len(payload) != count * item_size:
                raise FBXError("array byte count mismatch")
            fmt = {'f':'f','d':'d','i':'i','l':'q','b':'B','c':'B'}[typ]
            val = list(struct.unpack('<' + fmt * count, payload)) if count else []
        else:
            raise FBXError("unknown property type %r at 0x%x" % (typ, pos-1))
        if pos > limit:
            raise FBXError("property overran property list")
        return (typ, val), pos

    def node(self, pos, parent_limit):
        d = self.data
        if pos + 13 > parent_limit:
            raise FBXError("short node header at 0x%x" % pos)
        end, prop_count, prop_len, name_len = struct.unpack_from('<IIIB', d, pos)
        if (end, prop_count, prop_len, name_len) == (0,0,0,0):
            return None, pos + 13
        if end <= pos or end > parent_limit:
            raise FBXError("invalid end offset at 0x%x: %d (parent limit %d)" % (pos, end, parent_limit))
        name_start = pos + 13
        prop_start = name_start + name_len
        if prop_start > end:
            raise FBXError("name overruns node")
        name = d[name_start:prop_start].decode('utf-8', 'replace')
        q = prop_start
        props = []
        for _ in range(prop_count):
            p, q = self.prop(q, end)
            props.append(p)
        actual_prop_len = q - prop_start
        if actual_prop_len != prop_len:
            raise FBXError("%s property-list length mismatch: header=%d actual=%d" % (name, prop_len, actual_prop_len))
        children = []
        if q < end:
            while q + 13 <= end:
                if d[q:q+13] == NULL_RECORD:
                    q += 13
                    break
                child, q2 = self.node(q, end)
                if child is None:
                    q = q2
                    break
                children.append(child)
                q = q2
            if q != end:
                raise FBXError("%s child list does not end at endOffset (%d != %d)" % (name, q, end))
        elif q != end:
            raise FBXError("%s property list ends beyond node" % name)
        return {'name':name, 'props':props, 'children':children, 'start':pos, 'end':end}, end


def children(node, name):
    return [x for x in node['children'] if x['name'] == name]

def first(node, name):
    xs = children(node, name)
    return xs[0] if xs else None

def pval(node, idx=0, default=None):
    try: return node['props'][idx][1]
    except (IndexError, TypeError): return default

def p70dict(node):
    """Read a node's Properties70 into {name: value} (first value for scalars)."""
    out = {}
    p70 = first(node, 'Properties70') if node else None
    if p70 is None:
        return out
    for p in children(p70, 'P'):
        nm = pval(p, 0)
        if isinstance(nm, bytes):
            nm = nm.decode('utf-8', 'replace')
        if nm is None:
            continue
        vals = []
        for x in p['props'][4:]:
            v = x[1]
            if isinstance(v, bytes):
                v = v.decode('utf-8', 'replace')
            vals.append(v)
        out[str(nm)] = vals[0] if len(vals) == 1 else vals
    return out

def vv_at(vi, i):
    x = vi[i]
    return (~x) if x < 0 else x

def collect(node, name, out=None):
    if out is None: out=[]
    if node['name'] == name: out.append(node)
    for c in node['children']: collect(c, name, out)
    return out

def validate(path):
    data = open(path, 'rb').read()
    errors, warnings = [], []
    if len(data) < 27 + 13 + 160:
        raise FBXError("file too small")
    if data[:23] != MAGIC:
        raise FBXError("invalid FBX binary signature")
    version = struct.unpack_from('<I', data, 23)[0]
    if version != 7400:
        warnings.append("FBX version is %d, expected 7400" % version)
    footer_start = len(data) - 160
    if footer_start < 27:
        raise FBXError("invalid footer position")
    r = Reader(data)
    roots=[]; pos=27
    while pos + 13 <= footer_start:
        if data[pos:pos+13] == NULL_RECORD:
            pos += 13
            break
        n, pos = r.node(pos, footer_start)
        if n is None: break
        roots.append(n)
    if pos > footer_start:
        raise FBXError("root list overlaps footer")
    if any(data[pos:footer_start]):
        warnings.append("non-zero bytes between root terminator and footer")
    if (footer_start + 20) % 16:
        warnings.append("footer version word is not 16-byte aligned")

    root_by_name = {x['name']:x for x in roots}
    for required in ('FBXHeaderExtension','GlobalSettings','Documents','Definitions','Objects','Connections','Takes'):
        if required not in root_by_name:
            errors.append("missing top-level node %s" % required)
    creator = first(root_by_name.get('FBXHeaderExtension', {'children':[]}), 'Creator')
    if creator: print("Creator:", pval(creator))

    objects = root_by_name.get('Objects')
    ids = {}
    type_counts = collections.Counter()
    if objects:
        for obj in objects['children']:
            typ = obj['name']
            type_counts[typ] += 1
            oid = pval(obj, 0)
            if not isinstance(oid, int):
                errors.append("%s has no integer object ID" % typ)
            elif oid in ids:
                errors.append("duplicate object ID %s" % oid)
            else:
                ids[oid] = obj

    definitions = root_by_name.get('Definitions')
    if definitions:
        declared_total = pval(first(definitions,'Count'))
        actual_total = 1 + sum(type_counts.values())
        if declared_total != actual_total:
            errors.append("Definitions Count mismatch: declared %s actual %s" % (declared_total, actual_total))
        for ot in children(definitions,'ObjectType'):
            typ = pval(ot,0)
            count = pval(first(ot,'Count'))
            if typ == 'GlobalSettings': actual = 1
            else: actual = type_counts.get(typ,0)
            if count != actual:
                errors.append("Definitions %s Count mismatch: declared %s actual %s" % (typ,count,actual))
            for template in children(ot,'PropertyTemplate'):
                props70 = first(template,'Properties70')
                if props70 is None:
                    errors.append("%s template has no Properties70" % typ)

    doc = first(root_by_name.get('Documents', {'children':[]}), 'Document')
    root_node = first(doc,'RootNode') if doc else None
    if root_node and pval(root_node) != 0:
        errors.append("Documents/Document/RootNode is not 0")
    if not root_node:
        errors.append("Documents/Document/RootNode missing")

    # Object connections must reference existing objects or the scene root (0).
    conns = []
    conn_node = root_by_name.get('Connections')
    if conn_node:
        for c in children(conn_node,'C'):
            if len(c['props']) < 3:
                errors.append("malformed Connections/C node")
                continue
            kind, src, dst = [x[1] for x in c['props'][:3]]
            conns.append((kind,src,dst,c))
            if src not in ids:
                errors.append("connection source ID %s does not exist" % src)
            if dst != 0 and dst not in ids:
                errors.append("connection destination ID %s does not exist" % dst)

    model_ids = {oid for oid,o in ids.items() if o['name']=='Model'}
    geometry_ids = {oid for oid,o in ids.items() if o['name']=='Geometry'}
    material_ids = {oid for oid,o in ids.items() if o['name']=='Material'}
    attr_ids = {oid for oid,o in ids.items() if o['name']=='NodeAttribute'}
    model_geom = collections.defaultdict(list)
    model_mats = collections.defaultdict(list)
    model_attrs = collections.defaultdict(list)
    for kind,src,dst,c in conns:
        if kind != 'OO': continue
        if src in geometry_ids and dst in model_ids: model_geom[dst].append(src)
        if src in material_ids and dst in model_ids: model_mats[dst].append(src)
        if src in attr_ids and dst in model_ids: model_attrs[dst].append(src)
    # Rotation semantics: Blender ignores RotationOrder unless RotationActive is
    # true, so every exported Model must advertise both (F-01).
    for mid in sorted(model_ids):
        pr = p70dict(ids[mid])
        ro = pr.get('RotationOrder')
        ra = pr.get('RotationActive')
        if ro is not None and ro != 3:
            errors.append("Model %s RotationOrder is %r (expected 3/YXZ)" % (mid, ro))
        if ro is not None and ra not in (True, 1):
            errors.append("Model %s lacks RotationActive=true (Blender ignores RotationOrder)" % mid)
    # Coplanar softening (0.5 deg): mask/ByEdge differences on edges whose
    # incident faces are coplanar are not explicit override conflicts.
    COS_COPLANAR = 0.9999619230641713
    coplanar_diff_total = 0
    uv_layer_names = set()
    for mid in model_ids:
        m=model_mats[mid]
        for geom in model_geom[mid]:
            g=ids[geom]
            pvi=first(g,'PolygonVertexIndex'); verts=first(g,'Vertices'); normals=first(first(g,'LayerElementNormal') or {'children':[]},'Normals')
            if not pvi or not verts:
                errors.append("Geometry %s missing Vertices or PolygonVertexIndex" % geom); continue
            vi=pval(pvi,0,[]); vc=pval(verts,0,[])
            if len(vc)%3: errors.append("Geometry %s vertex array length is not divisible by 3" % geom)
            vertex_count=len(vc)//3
            polygon_count=0; corner_count=len(vi)
            for x in vi:
                idx=(~x) if x<0 else x
                if idx<0 or idx>=vertex_count: errors.append("Geometry %s has out-of-range vertex index %s" % (geom,idx));break
                if x<0: polygon_count+=1
            if vi and vi[-1]>=0: errors.append("Geometry %s final polygon is not closed" % geom)
            if normals:
                normal_values=pval(normals,0,[])
                normal_ref=pval(first(first(g,'LayerElementNormal') or {'children':[]},'ReferenceInformationType'))
                normal_indices=first(first(g,'LayerElementNormal') or {'children':[]},'NormalsIndex')
                if len(normal_values)%3:
                    errors.append("Geometry %s normal array length is not divisible by 3" % geom)
                elif normal_ref=='Direct' and len(normal_values)!=corner_count*3:
                    errors.append("Geometry %s direct normal count does not match polygon corners" % geom)
                elif normal_ref=='IndexToDirect':
                    ni=pval(normal_indices,0,[]) if normal_indices else []
                    if len(ni)!=corner_count or any(i<0 or i>=len(normal_values)//3 for i in ni):
                        errors.append("Geometry %s normal index array invalid" % geom)
            for uvnode in children(g,'LayerElementUV'):
                uv=first(uvnode,'UV'); uvi=first(uvnode,'UVIndex')
                uva=pval(uv,0,[]) if uv else []; ia=pval(uvi,0,[]) if uvi else []
                uv_ref=pval(first(uvnode,'ReferenceInformationType'))
                if len(uva)%2:
                    errors.append("Geometry %s UV array length is not divisible by 2" % geom)
                elif uv_ref=='Direct' and len(uva)!=corner_count*2:
                    errors.append("Geometry %s direct UV count does not match polygon corners" % geom)
                elif uv_ref=='IndexToDirect' and (len(ia)!=corner_count or any(i<0 or i>=len(uva)//2 for i in ia)):
                    errors.append("Geometry %s UV index array invalid" % geom)
            matnode=first(g,'LayerElementMaterial')
            if matnode:
                ma=first(matnode,'Materials'); marr=pval(ma,0,[]) if ma else []
                mapping=pval(first(matnode,'MappingInformationType'))
                expected={'ByPolygon':polygon_count,'ByPolygonVertex':corner_count,'AllSame':1}.get(mapping)
                if expected is not None and len(marr)!=expected:
                    errors.append("Geometry %s material mapping count mismatch (%s: %d != %d)" % (geom,mapping,len(marr),expected))
                if any(i<0 or i>=len(m) for i in marr):
                    errors.append("Geometry %s material index exceeds connected model material slots" % geom)
            edges=first(g,'Edges')
            if edges and any(i<0 or i>=corner_count for i in pval(edges,0,[])):
                errors.append("Geometry %s Edges index out of range" % geom)
            for smnode in children(g,'LayerElementSmoothing'):
                sm=pval(first(smnode,'Smoothing'),0,[])
                smap=pval(first(smnode,'MappingInformationType'))
                sref=pval(first(smnode,'ReferenceInformationType'))
                if isinstance(smap,bytes): smap=smap.decode('utf-8','replace')
                if isinstance(sref,bytes): sref=sref.decode('utf-8','replace')
                if sref!='Direct' or smap not in ('ByEdge','ByPolygon'):
                    errors.append("Geometry %s smoothing must be ByEdge or ByPolygon/Direct (got %s/%s)" % (geom,smap,sref))
                elif smap=='ByPolygon':
                    if len(sm)!=polygon_count:
                        errors.append("Geometry %s smoothing count %d does not match polygon count %d" % (geom,len(sm),polygon_count))
                else:
                    if edges is None or len(sm)!=len(pval(edges,0,[])):
                        errors.append("Geometry %s smoothing count %d does not match Edges count" % (geom,len(sm)))
                    elif any(v not in (0,1) for v in sm):
                        errors.append("Geometry %s smoothing values must be 0 or 1" % geom)
            for uvnode in children(g,'LayerElementUV'):
                nm=pval(first(uvnode,'Name'))
                if isinstance(nm,bytes): nm=nm.decode('utf-8','replace')
                if nm: uv_layer_names.add(nm)

            # Layer -> LayerElement TypedIndex references must resolve.
            type_elems = collections.defaultdict(list)
            for c in g['children']:
                if c['name'].startswith('LayerElement'):
                    type_elems[c['name']].append(c)
            layers = children(g,'Layer')
            referenced = set()
            for li, L in enumerate(layers):
                for le in children(L,'LayerElement'):
                    typ = pval(first(le,'Type')); tidx = pval(first(le,'TypedIndex'))
                    if isinstance(typ,bytes): typ = typ.decode('utf-8','replace')
                    if typ is None or not isinstance(tidx,int):
                        errors.append("Geometry %s Layer %d malformed LayerElement reference (type=%r index=%r)" % (geom,li,typ,tidx)); continue
                    if tidx < 0 or tidx >= len(type_elems.get(typ,[])):
                        errors.append("Geometry %s Layer %d references %s TypedIndex %s but %d exist" % (geom,li,typ,tidx,len(type_elems.get(typ,[]))))
                    else:
                        referenced.add((typ,tidx))
            for typ, elems in type_elems.items():
                for k in range(len(elems)):
                    if (typ,k) not in referenced:
                        errors.append("Geometry %s %s[%d] is never referenced by a Layer" % (geom,typ,k))

            # Topology summary (warnings: valid FBX can be non-manifold, but our
            # exporter should at least make it visible) and explicit-edge/mask
            # consistency (F-03: Universal writes both; MaxSG writes only masks).
            starts=[]; s=0
            for i,x in enumerate(vi):
                if x<0: starts.append((s,i+1)); s=i+1
            inc=collections.defaultdict(list); repeated_faces=0
            for fi,(a0,b0) in enumerate(starts):
                vs=[vv_at(vi,k) for k in range(a0,b0)]
                if len(set(vs))<len(vs): repeated_faces+=1
                n=len(vs)
                for k in range(n):
                    a,b=vs[k],vs[(k+1)%n]
                    inc[(min(a,b),max(a,b))].append(fi)
            # geometric face normals for coplanarity checks
            face_normals=[]
            for fi,(a0,b0) in enumerate(starts):
                vs=[vv_at(vi,k) for k in range(a0,b0)]
                if len(vs)>=3:
                    ia,ib,ic=vs[0],vs[1],vs[2]
                    px,py,pz=vc[3*ia],vc[3*ia+1],vc[3*ia+2]
                    qx,qy,qz=vc[3*ib],vc[3*ib+1],vc[3*ib+2]
                    rx,ry,rz=vc[3*ic],vc[3*ic+1],vc[3*ic+2]
                    ux,uy,uz=qx-px,qy-py,qz-pz
                    vx1,vy1,vz1=rx-px,ry-py,rz-pz
                    nx=uy*vz1-uz*vy1; ny=uz*vx1-ux*vz1; nz=ux*vy1-uy*vx1
                    l=math.sqrt(nx*nx+ny*ny+nz*nz)
                    face_normals.append((nx/l,ny/l,nz/l) if l>1e-12 else None)
                else:
                    face_normals.append(None)
            def edge_coplanar(fl):
                if len(fl) < 2:
                    return True
                for i in range(len(fl)):
                    ni=face_normals[fl[i]] if fl[i] < len(face_normals) else None
                    if ni is None: return False
                    for j in range(i+1,len(fl)):
                        nj=face_normals[fl[j]] if fl[j] < len(face_normals) else None
                        if nj is None: return False
                        if ni[0]*nj[0]+ni[1]*nj[1]+ni[2]*nj[2] < COS_COPLANAR:
                            return False
                return True
            boundary=sum(1 for fl in inc.values() if len(fl)<2)
            nonman=sum(1 for fl in inc.values() if len(fl)>2)
            if repeated_faces:
                warnings.append("Geometry %s has %d face(s) with repeated vertices (degenerate)" % (geom,repeated_faces))
            if nonman:
                warnings.append("Geometry %s topology: %d non-manifold edges" % (geom,nonman))
            sm_byedge=None; sm_masks=None
            for smnode in children(g,'LayerElementSmoothing'):
                smap=pval(first(smnode,'MappingInformationType'))
                if isinstance(smap,bytes): smap=smap.decode('utf-8','replace')
                arr=pval(first(smnode,'Smoothing'),0,[])
                if smap=='ByEdge': sm_byedge=arr
                elif smap=='ByPolygon': sm_masks=arr
            if sm_byedge is not None and sm_masks is not None and edges is not None:
                ev=pval(edges,0,[])
                pair2val={}
                for ei,cidx in enumerate(ev):
                    if cidx<0 or cidx>=len(vi): continue
                    if vi[cidx]<0:
                        f0=cidx
                        while f0>0 and vi[f0-1]>=0: f0-=1
                        a,b=vv_at(vi,cidx),vv_at(vi,f0)
                    else:
                        a,b=vv_at(vi,cidx),vv_at(vi,cidx+1)
                    pair2val[(min(a,b),max(a,b))]=sm_byedge[ei] if ei<len(sm_byedge) else 0
                mism=0; checked=0; explicit_mism=0; coplanar_mism=0
                for key,fl in inc.items():
                    val=pair2val.get(key)
                    if val is None: continue
                    checked+=1
                    if len(fl)<2:
                        exp=1
                    else:
                        exp=1
                        for i in range(len(fl)):
                            for j in range(i+1,len(fl)):
                                if (sm_masks[fl[i]] & sm_masks[fl[j]])==0: exp=0; break
                            if not exp: break
                    if exp!=val:
                        mism+=1
                        if edge_coplanar(fl): coplanar_mism+=1
                        else: explicit_mism+=1
                coplanar_diff_total+=coplanar_mism
                if all(m==0 for m in sm_masks):
                    if sm_byedge is not None and explicit_mism:
                        warnings.append("Geometry %s has all-zero ByPolygon masks (%d faces) while ByEdge conflicts on %d non-coplanar edges (MaxSG writes group 0)" % (geom,len(sm_masks),explicit_mism))
                if explicit_mism:
                    warnings.append("Geometry %s: ByEdge differs from mask-derived on %d/%d edges (explicit edge override; %d coplanar differences ignored)" % (geom,explicit_mism,checked,coplanar_mism))

            layer=first(g,'Layer')
            if not layer or pval(layer,0) != 0:
                errors.append("Geometry %s Layer index missing or not zero" % geom)
        # Mesh models need geometry; Null models need a NodeAttribute.
        model=ids[mid]
        mtype=pval(model,2)
        if mtype=='Mesh' and not model_geom[mid]:
            errors.append("Mesh Model %s has no Geometry connection" % mid)
        if mtype=='Null' and not model_attrs[mid]:
            warnings.append("Null Model %s has no NodeAttribute connection" % mid)

    # Texture / Video node checks.
    texture_ids = {oid for oid,o in ids.items() if o['name']=='Texture'}
    video_ids = {oid for oid,o in ids.items() if o['name']=='Video'}
    video_media = set()
    for vid in video_ids:
        v = ids[vid]
        if first(v,'Filename') is None:
            errors.append("Video %s missing Filename" % vid)
        vname = pval(v,1,b'')
        if isinstance(vname,bytes): vname = vname.decode('utf-8','replace')
        video_media.add("Video::"+str(vname).split('\x00')[0])
    tex_to_mat = {}
    tex_has_video = set()
    for kind,src,dst,c in conns:
        if kind=='OP' and src in texture_ids and dst in material_ids:
            prop = c['props'][3][1] if len(c['props'])>3 else None
            if isinstance(prop,bytes): prop = prop.decode('utf-8','replace')
            if prop not in ('DiffuseColor','TransparentColor','Bump'):
                errors.append("Texture %s connected to Material with unexpected property %r" % (src,prop))
            tex_to_mat[src]=dst
        if kind=='OO' and src in video_ids and dst in texture_ids:
            tex_has_video.add(dst)
    for tid in texture_ids:
        if tid not in tex_to_mat:
            errors.append("Texture %s has no OP connection to a Material" % tid)
        if tid not in tex_has_video:
            errors.append("Texture %s has no Video connection" % tid)
        media = first(ids[tid],'Media')
        if media is not None:
            mv = pval(media,0,b'')
            if isinstance(mv,bytes): mv = mv.decode('utf-8','replace')
            if mv and mv not in video_media:
                warnings.append("Texture %s Media %r does not match any Video node name" % (tid,mv))

    # Texture UVSet binding must name a UV layer that actually exists (F-04).
    tex_uvsets=set()
    for tid in texture_ids:
        uvs=p70dict(ids[tid]).get('UVSet')
        if isinstance(uvs,str) and uvs: tex_uvsets.add(uvs)
    for uvs in sorted(tex_uvsets):
        if not uv_layer_names:
            warnings.append("Texture UVSet %r but scene has no UV layers" % uvs)
        elif uvs not in uv_layer_names:
            errors.append("Texture UVSet %r does not match any UV layer name (%s)" % (uvs, sorted(uv_layer_names)[:6]))

    if coplanar_diff_total:
        print("Coplanar ByEdge/mask differences (softened, not a conflict):",coplanar_diff_total)
    print("FBX version:",version)
    print("File size:",len(data))
    print("Object counts:",dict(type_counts))
    print("Connections:",len(conns))
    if errors:
        print("\nERRORS (%d):" % len(errors))
        for x in errors: print(" -",x)
    if warnings:
        print("\nWARNINGS (%d):" % len(warnings))
        for x in warnings: print(" -",x)
    print("\nRESULT:","PASS" if not errors else "FAIL")
    return 0 if not errors else 2

if __name__ == '__main__':
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('fbx',help='FBX Binary file to validate')
    args=ap.parse_args()
    try: sys.exit(validate(args.fbx))
    except (FBXError,struct.error,zlib.error) as e:
        print("FATAL:",e,file=sys.stderr);sys.exit(3)
