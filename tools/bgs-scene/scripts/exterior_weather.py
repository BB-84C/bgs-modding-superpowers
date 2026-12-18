"""Read winning classic WRLD/CLMT/WTHR fields for deterministic daylight previews."""
import math
import re
from pathlib import Path

from exterior_water import _field, _get, _ref_id, _winner
from xedit_form_ids import file_slots, owner_slot

SCHEMA='bgs-scene-exterior-weather/v1'
RGB=re.compile(r'RGB\(\s*(\d+)\s*,\s*(\d+)\s*,\s*(\d+)\s*\)')


def choose(candidates):
    eligible=[(key,weight) for key,weight,has_global in candidates if not has_global and weight>0]
    return max(eligible,key=lambda row: row[1])[0] if eligible else None


def rgb(text):
    """Day sample of an authored Sunrise/Day/Sunset/Night row, else the only color."""
    out=[list(map(int,m.groups())) for m in RGB.finditer(str(text))]
    out=[c for c in out if max(c)<=255]
    if not out:return None
    return out[1] if len(out)>=4 else out[0]


def texture_key(value):
    value=re.sub(r'[\\/]+','/',str(value or '').strip()).casefold()
    value=value.removeprefix('textures/')
    if not re.fullmatch(r'[a-z0-9_ .-]+(/[a-z0-9_ .-]+)*\.dds',value) or any(p in ('.','..') for p in value.split('/')):
        return None
    return 'textures/'+value


def text(row):
    """Plain elements carry `value`; struct elements carry the same text as `summary`."""
    row=row or {}
    return row['value'] if 'value' in row else row.get('summary')


def number(value, default=None):
    try:
        v=float(value)
        return v if math.isfinite(v) else default
    except (TypeError,ValueError):
        return default


def collect(pipe,game,file,form_id):
    def fields(loc,path=None):
        args={**loc,'limit':80}
        if path is not None:args['path']=path
        reply=_get(pipe,'elements.children',args,optional=True)
        if reply.get('truncated'):raise ValueError('incomplete climate or weather element list')
        return [r.get('object',{}) for r in reply.get('children',[])]
    def val(rows,name):return text(_field(rows,name))
    world=_winner(pipe,dict(file=file,formId=form_id))
    wrld=fields(world)
    climate_id=_ref_id(val(wrld,'CNAM'),'CLMT')
    if climate_id is None:
        return {'availability':'unavailable','reason':'WRLD has no explicit CNAM; parent/region simulation not read'}
    slots=file_slots(_get(pipe,'files.list',{}).get('files',[]))
    def linked(form,signature):
        plugin=slots.get(owner_slot(form,slots,game))
        if not plugin:return None
        reply=_get(pipe,'records.winning_override',dict(file=plugin,formId=form),optional=True)
        obj=reply.get('object',{})
        return reply if obj.get('signature')==signature and not obj.get('isDeleted') else None
    climate=linked(climate_id,'CLMT')
    if climate is None:return {'availability':'unavailable','reason':'CLMT unresolved'}
    cloc=climate['locator']
    candidates=[]
    for entry in fields(cloc,'WLST'):
        row=fields(cloc,entry['path'])
        key=_ref_id(val(row,'Weather'),'WTHR')
        if key:
            g=val(row,'Global')
            candidates.append((key,number(val(row,'Chance'),0),bool(g and not str(g).endswith('[00000000]'))))
    selected=choose(candidates)
    weather=linked(selected,'WTHR') if selected else None
    if not weather:return {'availability':'unavailable','reason':'no resolved positive unconditional WTHR','climate':cloc,'candidates':candidates}
    loc=weather['locator']; root=fields(loc)
    color={}
    for r in fields(loc,'NAM0'):
        day=rgb(text(r))
        if day is not None:
            color[r['name']]=day
    distance={r['name']:number(text(r)) for r in fields(loc,'FNAM')}
    if not all(key in color for key in ('Sky-Upper','Sky-Lower','Horizon')):
        return {'availability':'unavailable','reason':'WTHR sky colors incomplete','weather':loc}
    timing={}
    for r in fields(cloc,'TNAM'):
        if r.get('name') in ('Sunrise','Sunset'):
            timing[r['name']]={x.get('name'):x.get('value',x.get('editValue')) for x in fields(cloc,r['path'])}
    rates={}
    for sig in ('QNAM','RNAM'):
        rates[sig]={r['name']:number(text(r),0.) for r in fields(loc,'Cloud Speeds\\'+sig)}
    # JNAM and PNAM store Sunrise/Day/Sunset/Night as well; Day is index 1.
    opacity={}
    for r in fields(loc,'JNAM'):
        values=[number(v) for v in str(text(r) or '').split()]
        if len(values)>=4 and values[1] is not None:opacity[r['name']]=max(0.,min(1.,values[1]))
    cloud_colors={}
    for r in fields(loc,'PNAM'):
        day=rgb(text(r))
        if day is not None:cloud_colors[r['name']]=day if any(day) else [255,255,255]
    disabled={int(n) for n in re.findall(r'\d+',str(val(root,'NAM1') or ''))}
    clouds=[]; seen=set()
    for r in fields(loc,'Cloud Textures'):
        tag=str(r.get('name','')).split(' - ')[-1]
        label=re.fullmatch(r'Layer #(\d+)',tag)
        texture=texture_key(text(r))
        if not label or not texture or texture in seen or int(label[1]) in disabled or opacity.get(tag,1.)<=0:continue
        seen.add(texture)
        clouds.append(dict(layer=int(label[1]),logical=texture,alpha=min(1.,opacity.get(tag,1.)),
            color=cloud_colors.get(tag,[255,255,255]),velocity=[rates[s].get(tag,0.) for s in ('QNAM','RNAM')]))
    sun=texture_key(val(fields(cloc),'FNAM'))
    return dict(availability='authored',game=game,world=world,climate=cloc,weather=loc,editor_id=weather['object'].get('editorId'),
                selection='highest positive unconditional CLMT.WLST weight, first tie; daytime preview',
                candidates=candidates, timing=timing,color=color,fog=distance,clouds=clouds,sun_texture=sun)


def build(out,root,weather,freeze):
    import bgs_scene_worker as W
    weather=dict(weather)
    if weather.get('availability')=='authored':
        freezes=[row['logical'] for row in weather['clouds'][:4]]
        if weather['sun_texture']:freezes.append(weather['sun_texture'])
        freeze(freezes)
        def image(logical):
            asset=root/logical
            if not asset.is_file() or asset.stat().st_size>16*1024**2:return None
            source=asset.read_bytes()
            png=W._png_from_uncompressed_dds(source)
            if png is not None:
                asset=Path(out)/f'weather-{len(prepared)}.png';asset.write_bytes(png)
            prepared[logical]=W.pin(asset)
            return prepared[logical]
        prepared={}
        weather['clouds']=[dict(row,texture=image(row['logical'])) for row in weather['clouds'][:4]]
        weather['sun'] = image(weather['sun_texture']) if weather['sun_texture'] else None
    file=Path(out)/'weather.json'
    W.write_new_json(file,dict(schema=SCHEMA,**weather))
    return W.pin(file)
