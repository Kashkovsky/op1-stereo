#!/usr/bin/env python3
"""Accepted current-kennel preset retunes, also usable for separate audition packs.
Input: the current kennel preset ZIP. Output: candidate ZIP and explicit field diff.
Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with OP-1 firmware permission.
"""
from pathlib import Path
import argparse,copy,json,sys,zipfile
ROOT=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(ROOT/'tools'));sys.path.insert(0,str(ROOT/'tools/firmware'))
import op1r_presets as writer
import runtime
FILTER=((64,14528),(0,24576),(0,22528),(8192,32767))
# Full raw controls are explicit: no random broadening and no selector modulation.
# Accepted after native comparison; historical 2.x presets remain unchanged.
DRY={
 ('fmbell','metal pad'):([1792,22000,1500,14000],[7000,12000,24000,13000],0,'Slow index decay preserves FM sidebands through the pad attack; the old fast decay left a mostly sine body.'),
 ('wavetable','warm ensemble'):([18724,26000,23500,2500],[4800,10000,29000,11000],0,'Open square ensemble instead of the identical filtered Warm Pad source.'),
 ('wavetable','ice pad'):([30200,4000,26200,3500],[6400,11500,24000,12000],0,'Bright digital/vocal ice texture, distinct from the warm fundamentals.'),
 ('wavetable','snowfield'):([800,1200,23000,1500],[3200,10000,27000,15000],1,'Sparse upper-register sine bed rather than another low warm pad.'),
 ('wavetable','fat brass'):([14043,17000,22000,6000],[900,6500,21000,4500],0,'Expose saw harmonics with a shorter brass envelope.'),
 ('taffy','spin cycle'):([32767,20000,1000,1600],[64,4200,20000,3200],0,'Bright saw-pulse keys instead of the CZ Brass source/envelope.'),
 ('taffy','hollow pad'):([10923,27000,1200,11000],[6000,11500,26000,12000],0,'Keep a clearly hollow square spectrum after the transient.'),
 ('taffy','square org'):([10923,26000,0,0],[64,6000,30000,1500],0,'Sustained bright square organ, with minimal release and no distortion envelope.'),
 ('pew','jazz'):([9000,30000,5000,12000],[64,9000,32767,2500],0,'Light upper registration without the shared low drawbar.'),
 ('pew','rinse organ'):([16000,0,28000,0],[64,9000,32767,3000],0,'Low/high gap registration before Washer, instead of another full low organ.'),
 ('pew','midnight mass'):([27000,1500,24000,800],[1200,12000,28000,14000],0,'Low-plus-high registration with a missing middle, unlike Sunday.'),
 ('elg','drone flange'):([1280,700,23500,3000],[4200,10500,29000,11000],0,'Open, tightly tuned octave drone instead of Moose Call.'),
 ('elg','aurora'):([2304,7000,22500,16000],[5500,13000,30000,15000],0,'Open two-octave stack with moderate movement instead of Northern Light.'),
 ('supersaw','saw lead'):([2200,0,1500,1500],[64,6000,25000,2200],0,'Narrow unison saw lead; retain broad detuned voices elsewhere.'),
 ('supersaw','dark saws'):([400,32767,26000,0],[2300,11000,22000,10000],0,'Nearly locked hollow pulse plus strong sub, rather than another driven saw.'),
 ('supersaw','bit bass'):([0,32767,0,10000],[64,3500,9000,1800],-1,'Short locked pulse bass without the dominant sub, before deliberate digital processing.'),
}
# Page-2 knobs (knobs[5..6]), set after DRY. Pew: 5 pushes the low bars (2026-11-01 Pew level pick).
PAGE2={
 ('pew','jazz'):{5:12000},
}
# Normalized current-plugin controls. FX are chosen to create different gestures,
# rather than spreading one subtle chorus/reverb across every voice.
FX={
 ('wavetable','warm pad'):('father',(.28,0,.58,.34)),
 ('wavetable','ice pad'):('snowglobe',(.82,.52,.76,.47)),
 ('wavetable','snowfield'):('plate',(.72,.66,.16,.48)),
 ('wavetable','fat brass'):('plate',(.19,.42,.06,.24)),
 ('taffy','hollow pad'):('warble',(.24,.38,.68,.42)),
 ('taffy','square org'):None,
 ('taffy','sugar rush'):('crush',(.42,.56,.14,.38)),
 ('pew','midnight mass'):('father',(.62,0,.40,.42)),
 ('elg','aurora'):('snowglobe',(.85,.70,.68,.46)),
 ('elg','hum'):('warble',(.16,.40,.52,.46)),
 ('supersaw','saw pluck'):('plate',(.20,.50,.06,.24)),
 ('supersaw','trance pad'):('warble',(.30,.32,.74,.34)),
 ('supersaw','dark saws'):('father',(.34,0,.30,.36)),
 ('supersaw','bit bass'):('crush',(.36,.52,.09,.42)),
 ('fmbell','glass bell'):('plate',(.56,.65,.16,.40)),
 ('fmbell','music box'):('warble',(.22,.44,.60,.52)),
 ('fmbell','marimba'):None,
 ('fmbell','metal pad'):('snowglobe',(.78,.50,.66,.44)),
 ('sid','saw lead'):('plate',(.26,.50,.05,.28)),
 ('sid','pulse keys'):('warble',(.28,.42,.70,.42)),
 ('sid','sync bite'):('crush',(.42,.54,.10,.38)),
 ('mbira','steel duet'):('plate',(.36,.56,.07,.30)),
 ('mbira','bottle caps'):('crush',(.48,.62,.10,.34)),
 ('mbira','glass dusk'):('warble',(.15,.42,.42,.44)),
 ('oxbow','soft keys'):('warble',(.22,.36,.60,.38)),
 ('oxbow','bp quack'):('crush',(.56,.68,.08,.30)),
}
LFO={
 ('wavetable','warm ensemble'):('value',[1600,3200,2000,6000]),
 ('wavetable','ice pad'):('value',[1200,2200,2000,10000]),
 ('wavetable','snowfield'):None,
 ('taffy','hollow pad'):('value',[1300,2600,2000,6000]),
 ('taffy','spin cycle'):None,
 ('taffy','square org'):None,
 ('elg','drone flange'):None,
 ('elg','aurora'):('value',[1600,2400,2000,10000]),
 ('elg','forest floor'):('value',[1500,2800,2000,10000]),
 ('fmbell','temple'):('value',[1500,2400,2000,6000]),
 ('sid','pulse keys'):('value',[2400,3000,2000,6000]),
 ('sid','soft triangle'):('value',[1300,2600,2000,10000]),
 ('mbira','glass dusk'):('value',[1300,1800,2000,10000]),
 ('oxbow','pwm string'):('value',[1800,2400,2000,2000]),
 ('oxbow','sweep pad'):('value',[1200,4000,2000,2000]),
 ('oxbow','hollow pad'):('value',[1600,2300,2000,2000]),
}

# Preset review (owner, 2026-11-01): wider envelopes, LFOs, and the effects
# no preset used yet. adsr: {index: value}; fx: (kennel effect, normalized 0..1 controls) or (stock effect, raw words);
# lfo: (type, 4 raw words); trim: word 7 (Q13 level, 8192 = 1x) where a change moved the native level (review survey). Value LFOs move continuous knobs only (never a selector), knob pass (word 2 = 2000).
STOCK_FX={'spring','delay','nitro','phone','cwo','grid','punch'}
REVIEW={
 ('juni','juni pad'):{'adsr':{0:8000,3:14000},'fx':('juni chorus',(.10,.50,.40,.50))},
 ('juni','ensemble'):{'fx':('juni chorus',(.90,.45,.35,.60)),'lfo':('value',[1100,600,2000,10000])},
 ('juni','dream pad'):{'fx':('sister',(.45,.15,0,.35))},
 ('juni','glass pad'):{'fx':('nostromo',(.50,.70,.15,.30)),'lfo':('value',[1000,500,2000,2000])},
 ('juni','poly brass'):{'adsr':{0:1200},'fx':('juni chorus',(.50,.40,.30,.45))},
 ('juni','pluck keys'):{'adsr':{1:7000,2:0,3:8000},'fx':('tape',(.30,.35,.35,.15))},
 ('juni','stab'):{'adsr':{1:4000,2:0},'fx':('spring',[16448,15000,2000,10239])},
 ('juni','reso sweep'):{'fx':('juni chorus',(.10,.50,.40,.40)),'lfo':('value',[1300,700,2000,10000])},
 ('juni','organ'):{'fx':('juni chorus',(.90,.30,.30,.35))},
 ('juni','big lead'):{'fx':('tape',(.25,.40,.45,.20))},
 ('vapora','ice chapel'):{'adsr':{3:16000}},
 ('vapora','stone hall'):{'adsr':{3:16000}},
 ('vapora','pink surf'):{'adsr':{3:8000}},
 ('vapora','asteroid swarm'):{'adsr':{3:8000}},
 ('vapora','breath choir'):{'fx':('juni chorus',(.10,.50,.40,.40))},
 ('vapora','porcelain orbit'):{'lfo':('value',[1000,500,2000,10000])},
 ('vapora','tidal arc'):{'lfo':('value',[900,600,2000,10000])},
 ('bloodmoon','cathedral'):{'fx':('sister',(.60,.15,0,.35))},
 ('bloodmoon','moon tremor'):{'lfo':('tremolo',[6000,5000,2000,2000])},
 ('bloodmoon','crypt drone'):{'lfo':('random',[2500,8000,2500,8000])},
 ('hollowsaint','midnight vigil'):{'fx':('sister',(.50,.85,0,.30))},
 ('hollowsaint','howling dog'):{'lfo':('tremolo',[3000,5000,2000,2000])},
 ('outatime','88 mph'):{'fx':('tape',(.30,.40,.40,.45))},
 ('outatime','outatime'):{'lfo':('random',[2500,8000,2500,8000])},
 ('elg','antler'):{'adsr':{0:64,2:20000}},
 ('elg','rumen'):{'adsr':{0:300}},
 ('mbira','muted wood'):{'fx':('steve',(.55,.20,0,.50))},
 ('mbira','kalimba'):{'fx':('palme',(.50,.25,.25,.25))},
 ('fmbell','chimes'):{'fx':('in a room',(.50,1.0,.30,.35))},
 ('iter','fume hood'):{'fx':('hail',(.30,.50,.66,.80))},
 ('granular','wind'):{'trim':19540,'fx':('clouds',(.50,.50,.40,.60))},
 ('pew','theatre'):{'fx':('nostromo',(.70,.60,.15,.30))},
}

def propose(old):
 m=copy.deepcopy(old);key=(m['type'],m['name'])
 if key in DRY:
  k,a,o,_=DRY[key];m['knobs'][:4]=k;m['adsr'][:4]=a;m['octave']=o
 for i,v in PAGE2.get(key,{}).items():m['knobs'][i]=v
 if key in FX:
  fx=FX[key];m['fx_active']=fx is not None
  if fx:
   name,q=fx;m['fx_type']=name;m['fx_params']=[round(lo+v*(hi-lo))for v,(lo,hi)in zip(q,FILTER)]+[0x5300,0,0,0]
 if key in REVIEW:
  r=REVIEW[key]
  for i,v in r.get('adsr',{}).items():m['adsr'][i]=v
  if 'trim' in r:m['knobs'][7]=r['trim']
  if 'fx' in r:
   name,q=r['fx'];m['fx_active']=True;m['fx_type']=name
   m['fx_params']=list(q)+[0,0,0,0] if name in STOCK_FX else [round(lo+v*(hi-lo))for v,(lo,hi)in zip(q,FILTER)]+[0x5300,0,0,0]
  if 'lfo' in r:m['lfo_active']=True;m['lfo_type']=r['lfo'][0];m['lfo_params']=r['lfo'][1]+[0,0,0,0]
 if key in LFO:
  lfo=LFO[key];m['lfo_active']=lfo is not None
  if lfo:m['lfo_type']=lfo[0];m['lfo_params']=lfo[1]+[0,0,0,0]
 for what,values,ranges in [('adsr',m['adsr'][:4],writer.RANGE_ADSR),('lfo',m['lfo_params'][:4],writer.RANGE_LFO[m['lfo_type']])]:
  writer.check(m['name'],what,values,ranges)
 if m['fx_active']:
  writer.check(m['name'],'fx',m['fx_params'][:4],writer.RANGE_FX.get(m['fx_type'],FILTER))
 return m

def chunks(data):
 pos=12;out=[]
 while pos<len(data):
  size=int.from_bytes(data[pos+4:pos+8],'big');end=pos+8+size+(size&1);out.append(data[pos:end]);pos=end
 return out

def apply(data):
 """Apply accepted settings; preserve untouched files. A preset with audio (Bloodmoon's) keeps every chunk but the
 settings (APPL), which comes from the writer's own encoding of the new settings."""
 old=runtime.preset_meta(data);new=propose(old)
 if new==old:return data
 fresh=writer.aifc(new,[])
 if b'SSND\x00\x00\x00\x08' in data:return fresh
 appl=next(c for c in chunks(fresh) if c[:4]==b'APPL')
 body=b''.join(appl if c[:4]==b'APPL' else c for c in chunks(data))
 return data[:4]+(len(body)+4).to_bytes(4,'big')+data[8:12]+body


def main():
 ap=argparse.ArgumentParser(description=__doc__);ap.add_argument('source',type=Path);ap.add_argument('output',type=Path);a=ap.parse_args();patches=[];changes=[]
 with zipfile.ZipFile(a.source)as z:
  for n in z.namelist():
   if not n.endswith('.aif'):continue
   data=z.read(n);old=runtime.preset_meta(data);m=propose(old)
   if m!=old:
    # Current settings-only pack has no preview/sample data. Refuse to drop audio.
    if b'SSND\x00\x00\x00\x08'not in data:raise RuntimeError('nonempty source audio: '+n)
    data=writer.aifc(m,[]);changes.append({'engine':m['type'],'name':m['name'],'reason':DRY.get((m['type'],m['name']),(None,None,None,'Make processing a distinct, audible role; retain dry references.'))[3],'fields':{k:{'before':old[k],'after':m[k]}for k in old if old[k]!=m[k]}})
   patches.append((m['type'],m['name'],data))
 # Reuse the production deterministic ZIP writer without changing bundle filtering.
 a.output.write_bytes(runtime.preset_zip(patches,{'preset_cap':300}));a.output.with_suffix('.changes.json').write_text(json.dumps(changes,indent=2)+'\n');print(len(patches),'presets,',len(changes),'retunes written to',a.output)
if __name__=='__main__':main()
