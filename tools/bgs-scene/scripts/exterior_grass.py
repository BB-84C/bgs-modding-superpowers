"""Deterministic near LAND grass preview using the daemon's authored LTEX/GRAS data."""
import configparser
import hashlib
import math
import random
import re
import struct
import time
from pathlib import Path

MAX_INSTANCES = 24_300
MAX_CELL_INSTANCES = 2700
MAX_SHAPES = 48
DEFAULT_SPACING = 20


def settings(game, data_dir):
    """Read only shipped defaults and High quality presets, not player configuration."""
    stock = Path(data_dir).parent
    game_ini='Fallout4_Default.ini' if game=='fallout4' else 'Skyrim_Default.ini'
    config=configparser.ConfigParser(interpolation=None,strict=False)
    for file in (stock/game_ini,stock/'High.ini'):
        if file.is_file():
            try:
                config.read(file,encoding='utf-8-sig')
            except (configparser.Error,UnicodeError):
                pass
    def f(name,fallback):
        try:
            value=config.getfloat('Grass',name,fallback=fallback)
            return value if math.isfinite(value) else fallback
        except ValueError:
            return fallback
    maximum=f('fGrassMaxStartFadeDistance',7000.)
    minimum=f('fGrassMinStartFadeDistance',400. if game=='fallout4' else 0.)
    start=max(256.,min(32000.,max(minimum,min(maximum,f('fGrassStartFadeDistance',4000. if game=='fallout4' else 7000.)))))
    band=max(128.,min(8192.,f('fGrassFadeRange',start/4)))
    return dict(spacing=max(12,min(128,round(f('iMinGrassSize',DEFAULT_SPACING)))),fade_start=start,fade_end=start+band,
                defaults=game_ini,preset='High.ini')


def archive_names(game, assets):
    """Classic object dependency archives; FO4 ships grass BGSMs separately."""
    names = [*assets['meshes'], *assets['textures']]
    if game == 'fallout4' and 'Fallout4 - Materials.ba2' not in names:
        names.append('Fallout4 - Materials.ba2')
    return names


def _tri(a,b,c,d,x,y):
    if x+y<=1:
        return a+(b-a)*x+(c-a)*y,b-a,c-a
    return d+(c-d)*(1-x)+(b-d)*(1-y),d-c,d-b


def _sample(grid,stride,x,y):
    col,row=min(stride-2,int(x)),min(stride-2,int(y))
    return _tri(grid[row*stride+col],grid[row*stride+col+1],grid[(row+1)*stride+col],
                grid[(row+1)*stride+col+1],x-col,y-row)


def _weighted_layers(layers, dense, x, y):
    alpha = [(layer, max(0.,min(1.,_sample(dense[layer['layerIndex']],17,x,y)[0])))
             for layer in layers if layer.get('kind')!='base' and layer.get('layerIndex') in dense][:8]
    total=sum(w for _,w in alpha)
    if total>1:
        return [(l,w/total) for l,w in alpha]
    base=next((l for l in layers if l.get('kind')=='base'),None)
    return alpha+([(base,1-total)] if base is not None else [])


def _near_cells(cells):
    if not cells:
        return []
    xs,ys=zip(*(c['grid'] for c in cells))
    cx,cy=(min(xs)+max(xs))//2,(min(ys)+max(ys))//2
    return sorted((c for c in cells if abs(c['grid'][0]-cx)<=1 and abs(c['grid'][1]-cy)<=1),
                  key=lambda c:(sum((x-y)**2 for x,y in zip(c['grid'],(cx,cy))),c['grid']))


def _bounded(value, maximum, fallback=0.):
    return max(0.,min(maximum,float(value))) if isinstance(value,(int,float)) and math.isfinite(value) else fallback


def _water_ok(spec, water, height):
    if water is None:
        return True
    delta=height-water
    # Preview never plants terrestrial grass underwater. Distance rule applies
    # to an authored near water plane, not a synthetic distant water height.
    if delta<0:
        return False
    units=_bounded(spec.get('unitsFromWater'),65535)
    kind=spec.get('unitsFromWaterType')
    if not units:
        return True
    if kind in (0,4): return delta>=units
    if kind in (1,5,6): return delta<=units
    if kind in (2,3,7): return False
    return True


def scatter(doc, water, *, cap=MAX_INSTANCES, spacing=DEFAULT_SPACING):
    """Return native XYZ, yaw radians, two scales, tint and native normal per clump."""
    import bgs_scene_worker as W
    data=doc.get('grass') or {}
    ltex=data.get('ltex') or {}; types=data.get('gras') or {}
    if not ltex or not types or cap<=0:
        return {}
    cells=_near_cells([c for c in doc.get('cells',[]) if c.get('grid') and c.get('height')])
    heights=W.land_heights({'cells':cells}); result={}; placed=0
    world=doc.get('worldspace') or {}
    seed_base=f"{world.get('file','')}:{world.get('formId','')}".casefold()
    budget=min(MAX_INSTANCES,cap)
    cell_budget=MAX_CELL_INSTANCES
    for cell in cells:
        cell_placed=0
        gx,gy=cell['grid']; rows=heights.get((gx,gy))
        if not rows or len(rows)!=33 or any(len(row)!=33 for row in rows):
            continue
        h=[v for row in rows for v in row]
        dense={}
        for row in cell.get('alpha',[]):
            row_weights=[0.]*289
            entries = row.get('entries',[])
            if not entries and row.get('entryBytes') == 8 and isinstance(row.get('hex'),str):
                wire = row['hex']
                if len(wire) <= 289*16 and len(wire)%16 == 0:
                    try:
                        entries=[dict(position=p,opacity=w) for p,w in struct.iter_unpack('<H2xf',bytes.fromhex(wire))]
                    except ValueError:
                        pass
            for item in entries:
                pos=item.get('position',-1)
                if isinstance(pos,int) and 0<=pos<289:
                    row_weights[pos]=_bounded(item.get('opacity'),1)
            dense[row.get('layerIndex')]=row_weights
        quadrants={q:[l for l in cell.get('layers',[]) if l.get('quadrant')==q] for q in range(4)}
        rng=random.Random(int.from_bytes(hashlib.sha256(f'{seed_base}:{gx}:{gy}'.encode()).digest()[:8],'big'))
        candidates=[(x+spacing/2,y+spacing/2) for y in range(0,4096-spacing+1,spacing) for x in range(0,4096-spacing+1,spacing)]
        rng.shuffle(candidates)
        for x,y in candidates:
            q=(x>=2048)+2*(y>=2048)
            weights=_weighted_layers(quadrants[q],dense,(x%2048)/128,(y%2048)/128)
            r=rng.random(); winning=None
            for layer,weight in weights:
                if r<weight:
                    winning=layer
                    break
                r-=weight
            if winning is None:
                continue
            texture=winning.get('texture') or {}
            kind=(ltex.get(texture.get('canonicalFormId')) or {}).get('grassFormIds') or []
            choices=[(str(key),types.get(key)) for key in kind if types.get(key) and types[key].get('modelLogical')]
            if not choices:
                continue
            key,spec=choices[rng.randrange(len(choices))]
            if rng.random()>=_bounded(spec.get('density'),100.)/100:
                continue
            jitter=_bounded(spec.get('positionRange'),spacing/2-1)
            x+=rng.uniform(-jitter,jitter); y+=rng.uniform(-jitter,jitter)
            z,dx,dy=_sample(h,33,x/128,y/128)
            slope=math.degrees(math.atan(math.hypot(dx,dy)/128))
            if not _bounded(spec.get('minSlope'),90)<=slope<=_bounded(spec.get('maxSlope'),90,90):
                continue
            if not _water_ok(spec,water.get((gx,gy)),z):
                continue
            amplitude=_bounded(spec.get('heightRange'),0.75)
            size=1+rng.uniform(-amplitude,amplitude)
            tint=1-rng.random()*_bounded(spec.get('colorRange'),0.65)
            normal=(-dx/128,-dy/128,1.) if spec.get('fitToSlope') else (0.,0.,1.)
            point=(gx*4096.+x,gy*4096.+y,z,rng.random()*2*math.pi,
                   size if spec.get('uniformScaling') else 1.,size,tint,*normal)
            if key not in result and len(result)>=MAX_SHAPES:
                continue
            result.setdefault(key,[]).append([round(v,5) for v in point])
            placed+=1
            cell_placed+=1
            if placed>=budget:
                return result
            if cell_placed>=cell_budget:
                break
    return result


def build(args,out,land,water,freeze,export):
    """Export one stock NIF per admitted GRAS, never one native draw per clump."""
    import bgs_scene_worker as W
    started=time.perf_counter()
    data=land.get('grass') or {}; specs=data.get('gras') or {}
    heights={tuple(row['cell']):row['height_bu'] for row in (water or {}).get('planes',[])
             if row.get('scope')=='near' and len(row.get('cell',[]))==2}
    config=settings(args.game,args.data_dir)
    placed=scatter(land,heights,spacing=config["spacing"]); ready=[]; skipped=[]
    for key,points in sorted(placed.items()):
        model=specs[key]['modelLogical'].replace('\\','/').casefold()
        if not re.fullmatch(r'meshes/(?:[a-z0-9 ._()-]+/)+[a-z0-9 ._()-]+\.nif',model) or '..' in model.split('/'):
            skipped.append(dict(gras=key,reason='unsupported_model_path')); continue
        ready.append((key,model,points))
    package=None
    if ready:
        freeze([model for _,model,_ in ready])
        package=export([(key,model) for key,model,_ in ready])
        if package and package.get('export_error'):
            skipped.append(dict(reason='native_grass_export',detail=package['export_error']))
            package=None
    rows=[dict(gras=key,model=model,points=points) for key,model,points in ready]
    pin_path=Path(out)/'grass.json'
    W.write_new_json(pin_path,dict(schema='bgs-scene-near-grass/v1',settings=config,package=package,rows=rows,skipped=skipped,
        availability='authored' if land.get('grass') is not None else 'daemon_grass_metadata_unavailable',
        planned=sum(len(row['points']) for row in rows),build_ms=round((time.perf_counter()-started)*1000,2)))
    return W.pin(pin_path)
