import { useEffect, useState } from 'react';
import PhotoFoliage from './PhotoFoliage';
import TileAtlasPicker from './TileAtlasPicker';
import { Brush, Spline } from 'lucide-react';
import { invoke, onNativeEvent } from '../bridge';
import { WorldProcessDiagnostics } from '../components/WorldProcessDiagnostics';
import type { StudioSceneBrush, EvolveLayer, EvolveLiveState, AetherLayer } from '../types';

export type BrushKind = StudioSceneBrush['kind'];
const KIND_LABEL: Record<BrushKind, string> = {
  terrain: 'Sculpt', sparse: 'Open world', paint: 'Paint', scatter: 'Vegetation', objects: 'Objects', tiles: 'Tiles', region: 'Regions', field: 'Field', road: 'Draw road', river: 'Draw river', caverns: 'Caverns',
};
const OPS: Array<[StudioSceneBrush['op'], string]> = [['raise', 'Raise'], ['lower', 'Lower'], ['smooth', 'Smooth'], ['flatten', 'Flatten'], ['set','Set height'], ['noise', 'Noise'], ['erode', 'Erode'], ['stamp','Stamp']];
const message = (e: unknown) => e instanceof Error ? e.message : String(e);
const op = async (name: string, params: Record<string, unknown> = {}) => (await invoke('studio.op', { op: name, params })).result as Record<string, any>;

/** Choices as chips (filterable when there are many): clickable without a native pop-up menu. */
function Choice({ label, value, options, onChange }: { label: string; value: string; options: string[]; onChange: (v: string) => void }) {
  const [filter, setFilter] = useState('');
  const shown = options.filter(o => !filter || o.toLowerCase().includes(filter.toLowerCase())).slice(0, 60);
  return <div className="tbrush__choice"><span>{label}</span>
    {options.length > 12 && <input className="au-input tbrush__filter" placeholder="Filter" value={filter} onChange={e => setFilter(e.target.value)}/>}
    <div className="tbrush__chips" role="radiogroup" aria-label={label}>
      {shown.map(o => <button key={o} type="button" role="radio" aria-checked={value === o} className={value === o ? 'is-on' : ''} onClick={() => onChange(o)}>{o}</button>)}
      {!options.length && <em>none in this project</em>}
    </div></div>;
}
function Slider({ label, value, min, max, step, onCommit }: { label: string; value: number; min: number; max: number; step: number; onCommit: (v: number) => void }) {
  const [v, setV] = useState(value);
  useEffect(() => setV(value), [value]);
  return <label className="ptp__row"><span>{label}</span>
    <input type="range" min={min} max={max} step={step} value={v} onChange={e => setV(Number(e.target.value))}
      onPointerUp={() => v !== value && onCommit(v)} onKeyUp={() => v !== value && onCommit(v)}/><output>{v}</output></label>;
}

/** Vegetation & objects brush (terrain_scatter): several types mixed per dab, density, spacing, slope and height rules, random yaw and scale. */
function ScatterControls({ brush, types, set }: { brush: StudioSceneBrush; types: string[]; set: (patch: Partial<StudioSceneBrush>) => void }) {
  const [filter, setFilter] = useState('');
  const chosen = brush.scatterTypes ?? [];
  // terrain_scatter samples uniformly from up to 32 slots. Repeated slots give integer weights.
  const selected = [...new Set(chosen)];
  const toggle = (t: string) => set({ scatterTypes: chosen.includes(t) ? chosen.filter(x => x !== t) : [...chosen, t].slice(0, 32) });
  const shown = types.filter(t => !filter || t.toLowerCase().includes(filter.toLowerCase())).slice(0, 80);
  return <fieldset className="tbrush__stamp"><legend>Vegetation &amp; objects</legend>
    <div className="tbrush__choice"><span>Types ({selected.length})</span>
      {types.length > 12 && <input className="au-input tbrush__filter" placeholder="Filter (tree, bush, rock…)" value={filter} onChange={e => setFilter(e.target.value)}/>}
      <div className="tbrush__chips" role="group" aria-label="Scatter types">
        {shown.map(t => <button key={t} type="button" disabled={chosen.length === 32 && !chosen.includes(t)} aria-pressed={chosen.includes(t)} className={chosen.includes(t) ? 'is-on' : ''} onClick={() => toggle(t)}>{t}</button>)}
        {!types.length && <em>none in this project</em>}
      </div></div>
    {selected.length > 1 && !brush.scatterErase && <div className="au-stack au-stack--tight">
      <small>Mix weights · {chosen.length} / 32 slots</small>
      {selected.map(type => {
        const rest = chosen.filter(t => t !== type);
        return <Slider key={type} label={type} value={chosen.length - rest.length} min={1} max={32 - rest.length} step={1}
          onCommit={weight => set({ scatterTypes: selected.flatMap(t => t === type ? Array<string>(weight).fill(t) : chosen.filter(v => v === t)) })}/>;
      })}
    </div>}
    <div className="ptp__seg" role="radiogroup" aria-label="Scatter mode">
      <button type="button" role="radio" aria-checked={!brush.scatterErase} className={!brush.scatterErase ? 'is-on' : ''} onClick={() => set({ scatterErase: false })}>Add</button>
      <button type="button" role="radio" aria-checked={!!brush.scatterErase} className={brush.scatterErase ? 'is-on' : ''} onClick={() => set({ scatterErase: true })}>Erase</button>
    </div>
    <Slider label="Density / 100 m²" value={brush.density ?? 8} min={0.5} max={100} step={0.5} onCommit={v => set({ density: v })}/>
    <Slider label="Min spacing" value={brush.spacing ?? 1.5} min={0} max={20} step={0.25} onCommit={v => set({ spacing: v })}/>
    <Slider label="Max slope, °" value={brush.maxSlope ?? 35} min={0} max={90} step={1} onCommit={v => set({ maxSlope: v })}/>
    <Slider label="Min height" value={brush.minHeight ?? -10000} min={-200} max={200} step={0.5} onCommit={v => set({ minHeight: v })}/>
    <Slider label="Max height" value={brush.maxHeight ?? 10000} min={-200} max={200} step={0.5} onCommit={v => set({ maxHeight: v })}/>
    <Slider label="Scale min" value={brush.scaleMin ?? 0.85} min={0.1} max={4} step={0.05} onCommit={v => set({ scaleMin: v })}/>
    <Slider label="Scale max" value={brush.scaleMax ?? 1.15} min={0.1} max={4} step={0.05} onCommit={v => set({ scaleMax: v })}/>
    <label className="ptp__row"><span>Random rotation</span><input type="checkbox" checked={brush.randomYaw ?? true} onChange={e => set({ randomYaw: e.target.checked })}/></label>
    <small>Shift while painting switches Add and Erase. Erase with no type chosen removes every object under the brush.</small>
  </fieldset>;
}

/**
 * Scene brush for a World panel: arm it, then drag in the Scene. Dab tools (Sculpt, Paint, Objects, Tiles, Field) apply live;
 * Draw road / Draw river collect the path and build it on release. Each stroke is one History step. [ ] resize, Esc puts it down.
 */
function EcologyLiveMap({layer}:{layer:EvolveLayer}){
  const [state,setState]=useState<EvolveLiveState|null>(null);
  const [historyRegion,setHistoryRegion]=useState('all');
  const [history,setHistory]=useState<{tick:number;fertility:number;pollution:number;succession:number;plants:number}[]>([]);
  useEffect(()=>{
    if(!state?.active){setHistory([]);return;}
    const tick=state.tick;
    if(tick===undefined||!state.regions.length)return;
    const selected=historyRegion==='all'?state.regions:state.regions.filter(r=>r.id===historyRegion);
    if(!selected.length)return;
    const mean=(key:'fertility'|'pollution'|'succession')=>selected.reduce((sum,r)=>sum+r[key],0)/selected.length/1e7;
    const point={tick,fertility:mean('fertility'),pollution:mean('pollution'),succession:mean('succession'),plants:state.plantCount??0};
    setHistory(old=>{
      const last=old[old.length-1];
      if(last&&tick===last.tick)return old;
      return [...(last&&tick<last.tick?[]:old),point].slice(-240);
    });
  },[state,historyRegion]);
  const exportHistory=(format:'csv'|'json')=>{
    const body=format==='json'?JSON.stringify({region:historyRegion,samples:history},null,2):['tick,fertility,pollution,succession,plants',...history.map(p=>[p.tick,p.fertility,p.pollution,p.succession,p.plants].join(','))].join('\n');
    const url=URL.createObjectURL(new Blob([body],{type:format==='json'?'application/json':'text/csv'}));
    const a=document.createElement('a');a.href=url;a.download='evolve-history.'+format;a.click();setTimeout(()=>URL.revokeObjectURL(url),1000);
  };
  const [vegetation,setVegetation]=useState(true);
  const [climate,setClimate]=useState(false);
  const [nutrients,setNutrients]=useState(false);
  const [controlBusy,setControlBusy]=useState(false);
  const [controlError,setControlError]=useState('');
  const control=async(action:'pause'|'resume'|'step'|'checkpointSave'|'checkpointRestore'|'speed1'|'speed2'|'speed5'|'speed10'|'speed25'|'speed50'|'speed100')=>{if(controlBusy)return;setControlBusy(true);setControlError('');try{await invoke('studio.gameControl',{action});}catch(e){setControlError(message(e));}finally{setControlBusy(false);}};
  const [opacity,setOpacity]=useState(.65);
  const [error,setError]=useState('');
  useEffect(()=>{
    let alive=true,busy=false;
    const refresh=async()=>{
      if(busy||document.hidden)return;
      busy=true;
      try{const result=await invoke('studio.evolveState',{});if(alive){setState(result);setError('');}}
      catch(e){if(alive){setState(null);setError(message(e));}}
      finally{busy=false;}
    };
    void refresh();const timer=window.setInterval(refresh,500);
    return()=>{alive=false;window.clearInterval(timer);};
  },[]);
  if(error)return <span role="alert">{error}</span>;
  if(!state?.active)return <small>Live ecology: start Play mode</small>;
  if(state.topology==='planet')return <div><small>Planetary live snapshot · tick {state.tick}</small>
    {state.diagnosticBudget&&<small>Shared diagnostic budget: {state.diagnosticBudget.sampleLayers} layers · {Math.floor(state.diagnosticBudget.payloadLimitBytes/1024)} KiB · {state.diagnosticBudget.lineLimit} lines{state.diagnosticBudget.trimmedLayers.length?' · payload trimmed: '+state.diagnosticBudget.trimmedLayers.join(', '):''}{state.diagnosticBudget.omittedLayers.length?' · omitted: '+state.diagnosticBudget.omittedLayers.join(', '):''}. Counts refer to sampled candidates before transport trimming.</small>}
    {state.society&&<div><small>SOCIETY · people {state.society.people.length}/{state.society.personCount} · contacts {state.society.contacts.length}/{state.society.contactCount} · messages {state.society.messages.length}/{state.society.messageCount} · triggers {state.society.triggers.length}/{state.society.triggerCount}{state.society.available?'':' · unavailable'}{state.society.truncated?' · capped':''}</small>
      <small>Eligible contacts {state.society.eligibleContacts} · active triggers {state.society.activeTriggers} · fired {state.society.firedTriggers} · stale {state.society.staleOutputs} · unplaced {state.society.unplaced} · cross-body {state.society.crossBody} · omitted {state.society.omittedContacts} · rejected {state.society.rejected}</small>
      {state.society.people.slice(0,8).map(p=><div key={p.id}><small>{p.body??'unplaced'} · {p.id} · credibility {p.credibility} · threshold {p.acceptance} · {p.knowledgeAvailable?'topics '+p.topicCount+' / mask '+p.knowledge:'knowledge unavailable'}</small></div>)}
      {state.society.contacts.slice(0,8).map(c=><div key={c.id}><small>{c.source} → {c.target} · trust {c.trust} · score {c.score}/{c.threshold} · {c.eligibleNow?'eligible now':'blocked'} · source-only mask {c.sourceOnlyTopics??'—'}</small></div>)}
      {state.society.messages.slice(0,6).map(m=><div key={m.id}><small>Message {m.id} · source {m.source} · topics {m.topics} · {m.enabled&&m.sourceValid?'configured':'inactive'}</small></div>)}
      {state.society.triggers.slice(0,8).map(t=><div key={t.id}><small>Action {t.actionId} · person {t.person} · {t.mode} topics {t.topics} · {t.outputAvailable?(t.active?'active':t.fired?'fired':'inactive'):'unknown'} · transition {t.transition??'—'} · changed {t.changedTick??'—'}</small></div>)}
      <small>Green contacts meet the current trust threshold, not recorded deliveries. Blue people, amber configured messages, green active and purple fired triggers. Exact masks are decimal strings; no inferred topic meaning.</small></div>}
    {state.circuit&&<div><small>CIRCUIT · nodes {state.circuit.nodes.length}/{state.circuit.nodeCount} · wires {state.circuit.wires.length}/{state.circuit.wireCount} · gates {state.circuit.gates.length}/{state.circuit.gateCount} · switches {state.circuit.switches.length}/{state.circuit.switchCount} · devices {state.circuit.devices.length}/{state.circuit.deviceCount}{state.circuit.available?'':' · unavailable'}{state.circuit.truncated?' · capped':''}</small>
      <small>Sampled powered {state.circuit.powered} · high {state.circuit.high} · active devices {state.circuit.activeDevices} · stale {state.circuit.staleOutputs} · unplaced {state.circuit.unplaced} · cross-body {state.circuit.crossBody} · omitted wires {state.circuit.omittedWires} · rejected {state.circuit.rejected}</small>
      {state.circuit.nodes.slice(0,8).map(n=><div key={n.id}><small>{n.body??'unplaced'} · {n.id} · supply {n.supply} · demand {n.demand} · drive {n.drive?'high':'low'} · {n.outputAvailable?(n.powered?'powered':'unpowered')+' / '+(n.signal?'high':'low'):'output unavailable'}</small></div>)}
      {state.circuit.gates.slice(0,6).map(g=><div key={g.id}><small>{g.operation} · {g.inputA}{g.inputB?' / '+g.inputB:''} → {g.output} · {g.outputAvailable?(g.outputSignal?'high':'low'):'unknown'}</small></div>)}
      {state.circuit.switches.slice(0,6).map(s=><div key={s.id}><small>Switch {s.id} → {s.node} · {s.closed?'closed':'open'}{s.enabled?'':' · disabled'}</small></div>)}
      {state.circuit.devices.slice(0,8).map(d=><div key={d.id}><small>{d.kind} {d.id} · {d.outputAvailable?(d.valid?(d.active?'active':'inactive'):'invalid'):'unknown'} · transition {d.transition??'—'} · changed {d.changedTick??'—'}</small></div>)}
      <small>Yellow high signal · green powered/active · red unpowered · purple gate · grey unavailable. Green wire means both endpoints powered, not measured current; arrows show topology only.</small></div>}
    {state.crowd&&<div><small>CROWD · agents {state.crowd.agents.length}/{state.crowd.agentCount} · slots {state.crowd.slots.length}/{state.crowd.slotCount} · route points {state.crowd.routePoints}{state.crowd.available?'':' · unavailable'}{state.crowd.truncated?' · capped':''}</small>
      <small>Stale {state.crowd.stale} · unplaced {state.crowd.unplaced} · invalid reservations {state.crowd.invalidReservation} · incompatible route/slot positions {state.crowd.crossBody} · rejected {state.crowd.rejected}{state.crowd.gravityCapped?' · gravity budget exceeded':''}</small>
      {state.crowd.agents.slice(0,8).map(a=><div key={a.id}><small>{a.body??'unplaced'} · {a.id} · {a.moving?'moving':'idle/unknown'} · {a.allocated?'slot '+a.allocated+(a.reservationValid?'':' (invalid)'):'unreserved'} · {a.pathCursor??'—'}/{a.pathCount??'—'} route cursor{a.flow?' · flow field':''} · {a.orderCount??'—'} orders{a.support?' · support '+a.support.status+' · clearance '+a.support.clearance.toFixed(2)+' m':''}</small></div>)}
      {state.crowd.slots.slice(0,8).map(s=><div key={s.id}><small>{s.body??'unplaced'} · slot {s.id} · occupants {s.occupancy} · {s.enabled?'enabled':'disabled'}{s.support?' · support '+s.support.status:''}</small></div>)}
      <small>Green native path samples · amber reservation links · cyan free slots · red current unsupported/duplicate slot. PHYSIS support is a current query, not a recorded rejection reason.</small></div>}
    {state.echo&&<div><small>ECHO · zones {state.echo.zones.length}/{state.echo.zoneCount} · portals {state.echo.portals.length}/{state.echo.portalCount} · emitters {state.echo.emitters.length}/{state.echo.emitterCount} · receivers {state.echo.receivers.length}/{state.echo.receiverCount}{state.echo.available?'':' · unavailable'}{state.echo.truncated?' · capped':''}</small>
      <small>Audible {state.echo.audible} · stale/missing hearing {state.echo.staleHearing} · unplaced {state.echo.unplaced} · cross-body relations {state.echo.crossBody} · omitted portals {state.echo.omittedPortals} · rejected {state.echo.rejected}</small>
      {state.echo.emitters.slice(0,8).map(e=><div key={e.id}><small>{e.body??'unplaced'} · emitter {e.id} · zone {e.zone} · intensity {e.intensity} · {e.active?'active':'inactive'}</small></div>)}
      {state.echo.receivers.slice(0,8).map(r=><div key={r.id}><small>{r.body??'unplaced'} · receiver {r.id} · threshold {r.threshold} · {!r.hearingAvailable?'unavailable':!r.valid?'invalid zone':r.audible?'heard '+r.source+' at '+r.intensity:'silent'}</small></div>)}
      {state.echo.portals.slice(0,8).map(p=><div key={p.id}><small>{p.from} {p.bidirectional?'↔':'→'} {p.to} · loss {p.loss} · {p.active?'active':'inactive'}</small></div>)}
      <small>Gameplay intensity units, not dB. Dashed green relations identify the reported winning emitter, not a physical path or audio signal.</small></div>}
    {state.morph&&<div><small>MORPH · {state.morph.nodes.length}/{state.morph.nodeCount} nodes · {state.morph.springs.length}/{state.morph.springCount} springs{state.morph.available?'':' · unavailable'}{state.morph.truncated?' · capped':''}</small>
      <small>Unprojected {state.morph.unprojected} · frame mismatch {state.morph.frameMismatch} · cross-body {state.morph.crossBody} · omitted {state.morph.omittedSprings} · rejected {state.morph.rejected}{state.morph.gravityCapped?' · gravity budget exceeded':''}</small>
      {state.morph.nodes.slice(0,8).map(n=><div key={n.id}><small>{n.body??'no spatial binding'} · {n.id} · Δ [{n.displacement.join(', ')}] · velocity [{n.velocity.join(', ')}] · configured force [{n.configuredForce.join(', ')}]{n.currentGravityLoad?' · current PHYSIS load ['+n.currentGravityLoad.join(', ')+']':''}{n.pendingImpact?' · pending impact ['+n.pendingImpact.impulse.join(', ')+'] @ '+n.pendingImpact.tick:''}</small></div>)}
      {state.morph.springs.slice(0,8).map(s=><div key={s.id}><small>{s.first} ↔ {s.second} · residual [{s.residual.join(', ')}] · stiffness {s.stiffness}{s.projected?'':' · no common spatial frame'}</small></div>)}
      <small>Quantized node units. Amber rest-to-current displacement; purple springs. Only explicit frame bindings are drawn. Current gravity load is not a recorded historical impulse.</small></div>}
    {state.fracture&&<div><small>FRACTURE · {state.fracture.members.length}/{state.fracture.memberCount} members · {state.fracture.bonds.length}/{state.fracture.bondCount} bonds{state.fracture.available?'':' · unavailable'}{state.fracture.truncated?' · capped':''}</small>
      <small>Anchors {state.fracture.anchored} · broken {state.fracture.broken} · detached {state.fracture.detached} · pending support events {state.fracture.pending} · cross-body {state.fracture.crossBody} · omitted {state.fracture.omittedBonds} · rejected {state.fracture.rejected}</small>
      {state.fracture.members.slice(0,8).map(m=><div key={m.id}><small>{m.body} · {m.id} · {m.detached?'detached':m.broken?'broken':m.anchored?'anchor':'member'}{m.collapse?' · support '+m.collapse.delivery+' @ '+m.collapse.tick:''}{m.natureFracture?' · PHYSIS '+m.natureFracture.delivery:''}{m.stress?' · load '+m.stress.normalizedLoad.toFixed(2)+' · damage '+(m.stress.accumulatedDamage*100).toFixed(1)+'% · climate tick '+m.stress.climateTick:''}</small></div>)}
      {state.fracture.bonds.slice(0,8).map(b=><div key={b.id}><small>{b.first} ↔ {b.second} · damage {b.damage}/{b.strength} · {b.activeSupportEdge?'active':b.enabled?'inactive':'disabled'}</small></div>)}
      <small>Cyan anchor · green member · orange broken · red detached · yellow pending event. Bond damage is not a mechanical stress calculation.</small></div>}
    {state.aether&&<div><small>AETHER · {state.aether.policy} · {state.aether.cells.length}/{state.aether.cellCount} cells · {state.aether.ducts.length}/{state.aether.ductCount} ducts{state.aether.truncated?' · capped':''}{state.aether.available?'':' · unavailable'}</small>
      <small>Cross-body {state.aether.crossBody} · omitted ducts {state.aether.omittedDucts} · rejected {state.aether.rejected}{state.aether.gravityCapped?' · gravity budget exceeded':''}</small>
      {state.aether.cells.slice(0,8).map(c=><div key={c.id}><small>{c.body} · {c.id} · smoke {c.mass[0]} · toxin {c.mass[1]} · oxygen {c.mass[2]} · configured source [{c.sourceRate.join(', ')}]</small></div>)}
      {state.aether.ducts.slice(0,8).map(d=><div key={d.id}><small>{d.from} → {d.to} · {d.oneWay?'one-way':'two-way'} · cap {d.cap} · {d.potentialAvailable?'potential ['+d.potential?.join(', ')+'] · bias ['+d.bias?.join(', ')+']':'potential unavailable'}</small></div>)}
      <small>Mass units are game-quantized, not physical concentrations. Potential is isolated-duct tendency, not measured previous-tick flow. Values ordered smoke/toxin/oxygen.</small></div>}
    {state.gravity&&<div><small>PHYSIS effective gravity · {state.gravity.fieldCount} fields{state.gravity.usesDefaultSettings?" · default baseline":""}{state.gravity.available?"": " · unavailable"}</small>
      {state.gravity.bodies.map(b=><div key={b.body}><small>{b.body}: {b.minMagnitude.toFixed(2)}–{b.maxMagnitude.toFixed(2)} m/s² · inward {b.inward} · outward {b.outward} · tangent {b.tangent} · zero {b.zero}</small></div>)}
      <small>Cyan inward · orange outward · violet tangent · grey zero. Sampled surface points only.</small></div>}
    {state.evolve&&<div><small>EVOLVE: {state.evolve.regions.length} / {state.evolve.regionCount} regions · {layer}{state.evolve.truncated?' · capped':''} · clipped {state.evolve.clipped} · rejected {state.evolve.rejected}</small>
      {state.evolve.regions.slice(0,12).map(r=><div key={r.id}><small>{r.body} · {r.id}{r.chartClipped?' · chart clipped':''} · F {(r.fertility/1e7).toFixed(1)}% · P {(r.pollution/1e7).toFixed(1)}% · S {(r.succession/1e7).toFixed(1)}% · D {(r.durability/1e7).toFixed(1)}%</small></div>)}
      {state.evolve.regions.length>12&&<small>Showing first 12 sampled regions</small>}</div>}
    {state.imprint&&<small>IMPRINT: {state.imprint.cells.length} traces{state.imprint.truncated?' · capped':''}</small>}
    {state.granular&&<small>GRANULAR: {state.granular.cells.length} tops / {state.granular.fieldCount} fields · {state.granular.cellSizeCm} cm diagnostic scale{state.granular.truncated?' · capped':''} · rejected {state.granular.rejected}</small>}
    <div aria-label="Simulation time controls">{(['pause','resume','step'] as const).map(action=><button key={action} type="button" disabled={controlBusy} onClick={()=>void control(action)}>{action==='step'?'Single tick':action==='pause'?'Pause':'Resume'}</button>)}{controlError&&<span role="alert">{controlError}</span>}</div>
    <small>Read-only Scene gizmos. Planar ecology map unavailable on planets.</small></div>;
  const regions=state.regions.slice(0,8192);
  if(!regions.length)return <small>No active EVOLVE regions</small>;
  const x=Math.min(...regions.map(r=>r.minXcm)),z=Math.min(...regions.map(r=>r.minZcm));
  const w=Math.max(1,Math.max(...regions.map(r=>r.maxXcm))-x);
  const h=Math.max(1,Math.max(...regions.map(r=>r.maxZcm))-z);
  const u=(n:number)=>Math.round(255*Math.max(0,Math.min(1,n/1e9)));
  return <div><small>Live ecology · tick {state.tick}</small>
    <div aria-label="Simulation time controls">{(['pause','resume','step'] as const).map(action=><button key={action} type="button" disabled={controlBusy} onClick={()=>void control(action)}>{action==='step'?'Single tick':action==='pause'?'Pause':'Resume'}</button>)}<label>Speed <select disabled={controlBusy} defaultValue="" onChange={e=>void control(e.target.value as 'speed1'|'speed2'|'speed5'|'speed10'|'speed25'|'speed50'|'speed100')}><option value="" disabled>Set speed</option>{[1,2,5,10,25,50,100].map(n=><option key={n} value={'speed'+n}>{n}×</option>)}</select></label><button type="button" disabled={controlBusy} onClick={()=>void control('checkpointSave')}>Save checkpoint</button><button type="button" disabled={controlBusy} onClick={()=>void control('checkpointRestore')}>Restore checkpoint</button><small>Controls the entire local simulation. Checkpoints require Pause.</small>{controlError&&<span role="alert">{controlError}</span>}</div>
    <div><label><input type="checkbox" checked={vegetation} onChange={e=>setVegetation(e.target.checked)}/>Vegetation</label>
      <label><input type="checkbox" checked={climate} onChange={e=>setClimate(e.target.checked)}/>Climate</label>
      <label><input type="checkbox" checked={nutrients} onChange={e=>setNutrients(e.target.checked)}/>Deadwood / nutrients</label>
      <label>Opacity <input type="range" min="0.1" max="1" step="0.05" value={opacity} onChange={e=>setOpacity(Number(e.target.value))}/></label></div>
    <svg viewBox={`${x} ${z} ${w} ${h}`} width="100%" height="160" aria-label="Live ecological regions">
      {regions.map(r=>{
        let red=u(r.pollution),green=u(r.fertility),blue=90;
        if(layer==='fertility')red=40;
        if(layer==='pollution')green=40;
        if(layer==='succession'){red=40;green=u(r.succession);blue=220;}
        if(layer==='durability'){green=u(r.durability);red=255-green;}
        if(layer==='off'){red=138;green=190;blue=255;}
        return <rect key={r.id} x={r.minXcm} y={r.minZcm} width={r.maxXcm-r.minXcm} height={r.maxZcm-r.minZcm}
          fill={`rgb(${red},${green},${blue})`} fillOpacity={opacity} stroke="currentColor" vectorEffect="non-scaling-stroke"><title>{r.id}: fertility {r.fertility/1e7}%, pollution {r.pollution/1e7}%, succession {r.succession/1e7}%</title></rect>;
      })}
      {climate&&(state.weather??[]).map(c=><rect key={`${c.x}:${c.z}`} x={c.x} y={c.z} width={c.size} height={c.size}
        fill="royalblue" fillOpacity={Math.min(.8,Math.max(0,c.wetness))*opacity}><title>Rain {c.rain}; temperature {c.temperature} °C; wetness {c.wetness}</title></rect>)}
      {nutrients&&(state.soil??[]).map(c=><rect key={`${c.x}:${c.z}`} x={c.x} y={c.z} width={3200} height={3200} fill="#bfa34c" fillOpacity={opacity*.3}><title>Soil nutrients: {c.units}</title></rect>)}
      {nutrients&&(state.logs??[]).map((c,i)=><circle key={i} cx={c.x} cy={c.z} r={Math.max(w,h)/120} fill="#956b43" fillOpacity={Math.max(.1,c.ratio)*opacity}><title>Deadwood remaining {Math.round(c.ratio*100)}%</title></circle>)}
      {vegetation&&(state.plants??[]).map((p,i)=><circle key={p.id??i} cx={p.x} cy={p.z} r={Math.max(w,h)/180} fill={p.dead?'#a36c55':p.fallen?'orange':p.mature===false?'#8ee9ef':'lightgreen'} fillOpacity={opacity}><title>{p.dead?'Dead':p.fallen?'Fallen':p.mature===false?'Juvenile':'Mature'} · age {p.ageTicks??'unknown'} · shade {p.shadeStress??'—'} · flood {p.floodStress??'—'} · drought {p.droughtStress??'—'}</title></circle>)}
    </svg>
    <label>History region <select value={historyRegion} onChange={e=>{setHistory([]);setHistoryRegion(e.target.value);}}><option value="all">All regions</option>{regions.map(r=><option key={r.id} value={r.id}>{r.id}</option>)}</select></label>
    {history.length>1&&<div><small>Ecology history · last {history.length} samples</small>
      <svg viewBox="0 0 320 100" width="100%" height="100" aria-label="Ecology history">
        {([['fertility','#68c978'],['pollution','#ed7777'],['succession','#80aaff']] as const).map(([key,color])=>
          <polyline key={key} fill="none" stroke={color} strokeWidth="2" points={history.map(p=>{
            const x=320*(p.tick-history[0].tick)/Math.max(1,history[history.length-1].tick-history[0].tick);
            return `${x},${100-p[key]}`;
          }).join(' ')}/>)}
      </svg><small>Green: fertility · red: pollution · blue: succession</small>
      <small>Plants: {history[0].plants} → {history[history.length-1].plants}</small>
      <button type="button" onClick={()=>setHistory([])}>Clear history</button><button type="button" onClick={()=>exportHistory('csv')}>CSV</button><button type="button" onClick={()=>exportHistory('json')}>JSON</button>
    </div>}{nutrients&&<small>Absorbed: {state.absorbedUnits??"—"} · respired: {state.respiredUnits??"—"}</small>}{vegetation&&<small>Rooted plants: {state.plantCount??0} · displayed {state.plants?.length??0}</small>}</div>;
}
export function EcologyLayerPicker({showDiagnostics=true}:{showDiagnostics?:boolean}={}){
  const [layer,setLayer]=useState<EvolveLayer>('combined');
  const [live,setLive]=useState(false);
  const [granularCellCm,setGranularCellCm]=useState(0);
  const [liveGravity,setLiveGravity]=useState(false);
  const [aetherLayer,setAetherLayer]=useState<AetherLayer>('off');
  const [liveFracture,setLiveFracture]=useState(false);
  const [liveMorph,setLiveMorph]=useState(false);
  const [liveEcho,setLiveEcho]=useState(false);
  const [liveCrowd,setLiveCrowd]=useState(false);
  const [liveCircuit,setLiveCircuit]=useState(false);
  const [liveSociety,setLiveSociety]=useState(false);
  const [pending,setPending]=useState(true);
  const [error,setError]=useState('');
  useEffect(()=>{let active=true;void invoke('studio.evolveLayer',{}).then(r=>{if(active){setLayer(r.layer);setLive(r.live);setGranularCellCm(r.granularCellCm??0);setLiveGravity(r.liveGravity??false);setAetherLayer(r.aetherLayer??'off');setLiveFracture(r.liveFracture??false);setLiveMorph(r.liveMorph??false);setLiveEcho(r.liveEcho??false);setLiveCrowd(r.liveCrowd??false);setLiveCircuit(r.liveCircuit??false);setLiveSociety(r.liveSociety??false);}}).catch(e=>{if(active)setError(message(e));}).finally(()=>{if(active)setPending(false);});return()=>{active=false;};},[]);
  return <div><label className="ptp__row"><span>EVOLVE (authored)</span><select className="au-input" value={layer} disabled={pending} onChange={e=>{
    const next=e.target.value as EvolveLayer;
    setPending(true);
    void invoke('studio.evolveLayer',{layer:next}).then(r=>{setLayer(r.layer);setError('');}).catch(e=>setError(message(e))).finally(()=>setPending(false));
  }}>{(['combined','fertility','pollution','succession','durability','off'] as EvolveLayer[]).map(v=><option key={v} value={v}>{v}</option>)}</select>{error&&<span role="alert">{error}</span>}</label><label data-debug-live-toggle><input type="checkbox" checked={live} disabled={pending} onChange={e=>{setPending(true);void invoke('studio.evolveLayer',{live:e.target.checked}).then(r=>{setLive(r.live);setError('');}).catch(e=>setError(message(e))).finally(()=>setPending(false));}}/>Live 3D overlay</label><label data-debug-requires-live><input type="checkbox" checked={liveGravity} disabled={pending||!live} onChange={e=>{setPending(true);void invoke('studio.evolveLayer',{liveGravity:e.target.checked}).then(r=>{setLiveGravity(r.liveGravity??false);setError('');}).catch(e=>setError(message(e))).finally(()=>setPending(false));}}/>Effective PHYSIS gravity (planet)</label><label data-debug-requires-live><input type="checkbox" checked={liveFracture} disabled={pending||!live} onChange={e=>{setPending(true);void invoke('studio.evolveLayer',{liveFracture:e.target.checked}).then(r=>{setLiveFracture(r.liveFracture??false);setError('');}).catch(e=>setError(message(e))).finally(()=>setPending(false));}}/>FRACTURE structural state (planet)</label><label data-debug-requires-live><input type="checkbox" checked={liveMorph} disabled={pending||!live} onChange={e=>{setPending(true);void invoke('studio.evolveLayer',{liveMorph:e.target.checked}).then(r=>{setLiveMorph(r.liveMorph??false);setError('');}).catch(e=>setError(message(e))).finally(()=>setPending(false));}}/>MORPH node displacement (planet)</label><label data-debug-requires-live><input type="checkbox" checked={liveEcho} disabled={pending||!live} onChange={e=>{setPending(true);void invoke('studio.evolveLayer',{liveEcho:e.target.checked}).then(r=>{setLiveEcho(r.liveEcho??false);setError('');}).catch(e=>setError(message(e))).finally(()=>setPending(false));}}/>ECHO acoustic graph (planet)</label><label data-debug-requires-live><input type="checkbox" checked={liveCrowd} disabled={pending||!live} onChange={e=>{setPending(true);void invoke('studio.evolveLayer',{liveCrowd:e.target.checked}).then(r=>{setLiveCrowd(r.liveCrowd??false);setError('');}).catch(e=>setError(message(e))).finally(()=>setPending(false));}}/>CROWD reservations / routes (planet)</label><label data-debug-requires-live><input type="checkbox" checked={liveCircuit} disabled={pending||!live} onChange={e=>{setPending(true);void invoke('studio.evolveLayer',{liveCircuit:e.target.checked}).then(r=>{setLiveCircuit(r.liveCircuit??false);setError('');}).catch(e=>setError(message(e))).finally(()=>setPending(false));}}/>CIRCUIT power / logic (planet)</label><label data-debug-requires-live><input type="checkbox" checked={liveSociety} disabled={pending||!live} onChange={e=>{setPending(true);void invoke('studio.evolveLayer',{liveSociety:e.target.checked}).then(r=>{setLiveSociety(r.liveSociety??false);setError('');}).catch(e=>setError(message(e))).finally(()=>setPending(false));}}/>SOCIETY knowledge / trust (planet)</label><label data-debug-requires-live className="ptp__row"><span>AETHER gas mass / potential (planet)</span><select className="au-input" value={aetherLayer} disabled={pending||!live} onChange={e=>{setPending(true);void invoke('studio.evolveLayer',{aetherLayer:e.target.value as AetherLayer}).then(r=>{setAetherLayer(r.aetherLayer??'off');setError('');}).catch(e=>setError(message(e))).finally(()=>setPending(false));}}>{(['off','smoke','toxin','oxygen'] as const).map(v=><option key={v} value={v}>{v}</option>)}</select></label><label data-debug-requires-live className="ptp__row"><span>GRANULAR planet diagnostic cell/depth (cm)</span><select className="au-input" disabled={pending||!live} value={granularCellCm} onChange={e=>{
    setPending(true);void invoke('studio.evolveLayer',{granularCellCm:Number(e.target.value)}).then(r=>{setGranularCellCm(r.granularCellCm??0);setError('');}).catch(e=>setError(message(e))).finally(()=>setPending(false));
  }}>{Array.from(new Set([0,10,25,50,100,200,500,1000,2000,5000,10000,granularCellCm])).sort((a,b)=>a-b).map(n=><option key={n} value={n}>{n===0?'Off':n}</option>)}</select></label><small>Display scale only; ground-relative tops, no physical geometry changes.</small>{showDiagnostics&&<><EcologyLiveMap layer={layer}/><WorldProcessDiagnostics/></>}</div>;
}
export interface BrushField { id:string; perPlayer:boolean; layers:number; type:string; min?:number; max?:number; resolution:number; kernels:string[]; effects:string[] }
const EMPTY_FIELDS: BrushField[] = [];
export default function SceneBrushBar({ kinds, fields=EMPTY_FIELDS, tileCatalog, project }: { kinds: BrushKind[]; project:string; tileCatalog?: {mapTileset?:string;tilesets?:{path:string;terrains?:{id:string}[]}[]}; fields?: BrushField[] }) {
  const [brush, setBrush] = useState<StudioSceneBrush | null>(null);
  const [error, setError] = useState('');
  const [editing, setEditing] = useState(false);
  const [options, setOptions] = useState<{ types: string[]; roads: string[] }>({ types: [], roads: [] });
  const set = (patch: Partial<StudioSceneBrush>) =>
    void invoke('studio.sceneBrush', patch).then(b => { setBrush(b); setError(''); }).catch(e => setError(message(e)));
  useEffect(() => {
    void invoke('studio.sceneBrush', kinds.includes('terrain') ? {} : { kind: kinds[0] }).then(b =>
      kinds.includes(b.kind) ? setBrush(b) : invoke('studio.sceneBrush', { kind: kinds[0], armed: false }).then(setBrush)).catch(() => {});
    const off = onNativeEvent((event, payload) => { if (event === 'brush.changed' && payload) setBrush(payload as StudioSceneBrush);
      if (event === 'document.changed' && kinds.includes('sparse')) void invoke('studio.sceneBrush',{}).then(setBrush).catch(()=>{}); });
    // Leaving the panel puts the brush down: Scene clicks select again.
    return () => { off(); void invoke('studio.sceneBrush', { armed: false }).catch(() => {}); void invoke('studio.splineEdit', { kind: '' }).catch(() => {}); };
  }, [kinds.join()]); // eslint-disable-line react-hooks/exhaustive-deps
  const kind = brush && kinds.includes(brush.kind) ? brush.kind : kinds[0];
  useEffect(() => {
    // Choices for the active tool, from the same ops the panels use.
    if (kind === 'road') void op('road_types').then(r => setOptions(o => ({ ...o, roads: (r.types ?? []).map((t: any) => t.id ?? t.name).filter(Boolean) }))).catch(() => {});
    if (kind !== 'objects' && kind !== 'scatter') return;
    let live = true;
    const reload = () => void invoke('studio.rules', {}).then(r => {
      if (live) setOptions(o => ({ ...o, types: Object.keys(r.types ?? {}).sort() }));
    }).catch(() => {});
    reload();
    const off = onNativeEvent(event => { if (event === 'rules.changed') reload(); });
    return () => { live = false; off(); };
  }, [kind, project]);
  const tileset = tileCatalog?.tilesets?.find(t => t.path === tileCatalog.mapTileset);
  // A tool with nothing chosen yet takes the first choice, so a stroke never fails on an empty setting.
  useEffect(() => {
    if (!brush) return;
    if (kind === 'tiles' && tileset?.terrains?.length && !tileset.terrains.some(t => t.id === brush.tile)) set({ tile: tileset.terrains[0].id });
    if (kind === 'field' && fields.length) {
      const selected = fields.find(f => f.id === brush.field);
      if (!selected) set({ field: fields[0].id });
      else if (selected.perPlayer && selected.layers > 1 && brush.fieldPlayer >= selected.layers) set({ fieldPlayer: 1 });
    }
    if (kind === 'road' && !brush.roadType && options.roads[0]) set({ roadType: options.roads[0] });
    if (kind === 'objects' && !brush.type && options.types[0]) set({ type: options.types.find(t => /tree|rock|stone/i.test(t)) ?? options.types[0] });
  }, [kind, fields, tileset, options, brush?.fieldPlayer, brush?.tile, brush?.field, brush?.roadType, brush?.type]); // eslint-disable-line react-hooks/exhaustive-deps
  if (!brush) return null;
  const field = fields.find(f => f.id === brush.field);
  const stamping = kind==='terrain' && brush.op==='stamp';
  const detailOnly = (op:StudioSceneBrush['op']) => op==='erode' || op==='stamp';
  const usesDetail = !(brush.planet && kind==='paint') && (brush.terrainGrid==='detail' || (brush.terrainGrid==='auto' && (kind==='paint' || brush.detailScale>0 || detailOnly(brush.op))));
  const continuous = kind === 'terrain' || kind === 'sparse' || kind === 'paint' || kind === 'tiles' || kind === 'region' || kind === 'field' || kind === 'objects' || kind === 'scatter';
  return <div className={'tbrush' + (brush.armed ? ' is-armed' : '')}>
    {kinds.includes('terrain') && <h3 className="terrain-brush-heading">Terrain brush</h3>}
    {kind !== 'field' && kind !== 'river' && !kinds.includes('region') && !kinds.includes('terrain') && <EcologyLayerPicker/>}
    <div className="tbrush__row">
      <button type="button" className={'au-button au-button--sm' + (brush.armed ? ' au-button--primary' : '')} aria-pressed={brush.armed} disabled={!brush.armed && ((kind === 'tiles' && !tileset?.terrains?.length) || (kind === 'field' && (!field || (field.perPlayer && field.layers <= 1))))}
        onClick={() => { set({ armed: !brush.armed, kind }); if (!brush.armed) setEditing(false); }} title={kind==='terrain' && brush.op==='stamp'?'Click to stamp the Scene ([ ] size, Esc stops)':'Drag in the Scene (Alt+drag orbits, [ ] size, Esc stops)'}>
        <Brush size={13}/>{brush.armed ? 'Brush on' : 'Brush'}</button>
      {(kind === 'road' || kind === 'river') && <button type="button" className={'au-button au-button--sm' + (editing ? ' au-button--primary' : '')}
        aria-pressed={editing} title="Show the nodes in the Scene and drag them (each move is one History step)"
        onClick={() => void invoke('studio.splineEdit', { kind: editing ? '' : kind }).then(r => { setEditing(!!r.kind); if (r.kind) setBrush(b => b && { ...b, armed: false }); setError(''); })
          .catch(e => setError(message(e)))}><Spline size={13}/>{editing ? 'Editing nodes' : 'Edit nodes'}</button>}
      {kinds.length > 1 && <div className="ptp__seg" role="radiogroup" aria-label="Brush tool">
        {kinds.map(k => <button key={k} type="button" role="radio" aria-checked={kind === k} className={kind === k ? 'is-on' : ''}
          onClick={() => set({ kind: k })}>{KIND_LABEL[k]}</button>)}</div>}
    </div>
    {kind === 'sparse' && <fieldset className="tbrush__stamp"><legend>Open-world terrain</legend>
      <Choice label="Chunk operation" value={brush.sparseMode} options={['create','raise','lower']}
        onChange={v=>set({sparseMode:v as StudioSceneBrush['sparseMode']})}/>
      {brush.sparseChunks ? <small>{brush.sparseChunks} {brush.sparseChunks===1?'chunk':'chunks'} · {brush.chunkMetres} m each</small>
        : <Slider label="Chunk size (m)" value={brush.chunkMetres} min={16} max={1024} step={1} onCommit={v=>set({chunkMetres:v})}/>}
      {brush.sparseMode!=='create' && <Slider label="Depth (cm)" value={brush.depthCm} min={1} max={500} step={1} onCommit={v=>set({depthCm:v})}/>}
      <button type="button" className="au-button au-button--sm" onClick={async()=>{
        try {
          const camera=await invoke('studio.viewportInput',{kind:'camera'}) as {x?:number;z?:number};
          if(camera.x===undefined || camera.z===undefined)throw new Error('Open the Scene to place a chunk at the camera target');
          await op('terraweave_sparse_paint',{mode:'create',xCm:Math.round(camera.x*100),zCm:Math.round(camera.z*100),chunkMetres:brush.chunkMetres});
          set({});
        }catch(e){setError(message(e));}
      }}>Create chunk at camera target</button>
      <small>Paint beyond the map edge. Hold Shift to reverse raise and lower.</small>
    </fieldset>}
    {(kind==='terrain' || (kind==='paint' && !brush.planet)) && <label className="ptp__row"><span>Terrain grid</span>
      <select className="au-input" value={brush.terrainGrid} onChange={e=>{
        const terrainGrid=e.target.value as StudioSceneBrush['terrainGrid'];
        set({terrainGrid,...(terrainGrid==='base' && detailOnly(brush.op)?{op:'raise' as const}:{})});
      }}>
        <option value="auto">{brush.planet?'Automatic (body grid)':<>Automatic ({kind==='paint' || brush.detailScale>0 || detailOnly(brush.op)?'detail':'base'})</>}</option>
        <option value="base">Base cells</option><option value="detail">Detail samples</option>
      </select></label>}
    {(kind==='terrain' || kind==='paint') && !brush.planet && brush.terrainGrid==='base' && brush.detailScale>0 &&
      <small>{brush.armed?'Scene shows the base grid. Turn the brush off to see the detail surface.':'Turn the brush on to see and edit the base grid.'}</small>}
    {kind === 'terrain' && <div className="ptp__seg" role="radiogroup" aria-label="Sculpt operation">
      {OPS.filter(([id])=>(!brush.planet && brush.terrainGrid!=='base') || !detailOnly(id)).map(([id, label]) => <button key={id} type="button" role="radio" aria-checked={brush.op === id}
        className={brush.op === id ? 'is-on' : ''} onClick={() => set({ op: id })}>{label}</button>)}</div>}
    {kind === 'terrain' && brush.op==='set' && <fieldset className="tbrush__stamp"><legend>Target elevation</legend>
      <label className="ptp__row"><span>Height (m)</span><input className="au-input" type="number" step="any" min={-2048} max={2047.9375}
        key={brush.targetHeight} defaultValue={brush.targetHeight} onBlur={e=>{
          if(e.target.value!=='' && e.target.validity.valid)set({targetHeight:e.target.valueAsNumber});
          else e.target.value=String(brush.targetHeight);
        }} onKeyDown={e=>{if(e.key==='Enter')e.currentTarget.blur();}}/></label>
      <button type="button" className="au-button au-button--sm" aria-pressed={brush.pickHeight}
        onClick={()=>set({armed:true,pickHeight:!brush.pickHeight})}>{brush.pickHeight?'Cancel height pick':'Pick height from Scene'}</button>
    </fieldset>}
    {kind === 'terrain' && brush.op==='stamp' && <fieldset className="tbrush__stamp"><legend>Terrain stamp</legend>
      <label className="ptp__row"><span>Shape</span><select className="au-input" value={brush.stamp}
        onChange={e=>set({stamp:e.target.value as StudioSceneBrush['stamp']})}>
        {['crater','mesa','dunes','rocks'].map(s=><option key={s} value={s}>{s}</option>)}</select></label>
      <Slider label="Rotation (°)" min={0} max={360} step={1} value={brush.angle} onCommit={angle=>set({angle})}/>
      <label className="ptp__row"><span>Seed</span><input className="au-input" type="number" min={0} max={4294967295} step={1}
        key={brush.seed} defaultValue={brush.seed} onBlur={e=>{
          if(e.target.validity.valid && Number.isInteger(e.target.valueAsNumber))set({seed:e.target.valueAsNumber});
          else e.target.value=String(brush.seed);
        }}/></label>
    </fieldset>}
    {(kind==='terrain' || kind==='paint') && usesDetail && <Slider label="Hardness" min={0} max={0.95} step={0.05}
      value={brush.hardness} onCommit={hardness=>set({hardness})}/>}
    {brush.planet && (kind==='paint' || kind==='terrain') && <small>Paint the visible body in Scene. Radius is measured in surface cells.</small>}
    {kind==='paint' && !usesDetail && <small>Hold Shift while painting to restore the cell material.</small>}
    {kind === 'paint' && <label className="ptp__row"><span>Layer</span>
      <select className="au-input" value={brush.layer} onChange={e=>set({layer:Number(e.target.value)})}>
        {[0,1,2,3].map(i=><option key={i} value={i}>{brush.layerNames?.[i] ?? `Layer ${i}`}</option>)}
      </select></label>}
    {kind === 'region' && <label className="ptp__row"><span>Region</span>
      <select value={brush.regionLetter} onChange={e => set({ regionLetter: e.target.value })}>
        {Array.from('ABCDEFGHIJKLMNOPQRSTUVWXYZ', letter => <option key={letter}>{letter}</option>)}
        <option value=".">Erase region</option>
      </select></label>}
    {kind === 'tiles' && <>
      <Choice label="Terrain" value={brush.tile} options={tileset?.terrains?.map(t => t.id) ?? []} onChange={v => set({ tile: v })}/>
      {tileset && <TileAtlasPicker key={project + '/' + tileset.path} project={project} tileset={tileset.path}
        tile={brush.fixedTile} select={fixedTile => set({fixedTile})}/>}
    </>}
    {kind === 'field' && <>
      <Choice label="Field" value={brush.field} options={fields.map(f => f.id)} onChange={v => set({ field: v })}/>
      {field && <small>{field.type === 'fixed' ? 'Fractional' : 'Integer'} · {field.resolution} × {field.resolution} map cells per field cell
        {field.kernels.length > 0 && ' · Kernels: ' + field.kernels.join(', ')}
        {field.effects.length > 0 && ' · Effects: ' + field.effects.join(', ')}</small>}
      {field?.perPlayer && <label className="ptp__row"><span>Player layer</span>
        <select className="au-input" value={brush.fieldPlayer} onChange={e => set({ fieldPlayer: Number(e.target.value) })}>
          {Array.from({length: field.layers - 1}, (_, i) => <option key={i} value={i + 1}>Player {i + 1}</option>)}
        </select></label>}
      <small>Hold Shift while painting to erase.</small>
      <Choice label="Mode" value={brush.fieldMode} options={['set', 'add', 'max', 'erase']} onChange={v => set({ fieldMode: v as StudioSceneBrush['fieldMode'] })}/>
      {brush.fieldMode !== 'erase' && <Slider label="Value" value={Math.max(field?.min ?? -1000, Math.min(field?.max ?? 1000, brush.value))} min={field?.min ?? -1000} max={field?.max ?? 1000} step={field?.type === 'fixed' ? 0.01 : 1} onCommit={v => set({ value: v })}/>}</>}
    {kind === 'objects' && <>
      <Choice label="Type" value={brush.type} options={options.types} onChange={v => set({ type: v })}/>
      <Slider label="Owner" value={brush.owner} min={-1} max={8} step={1} onCommit={v => set({ owner: v })}/>
      <Slider label="Per dab" value={brush.count} min={1} max={10} step={1} onCommit={v => set({ count: v })}/>
      <Slider label="Spread" value={brush.spread} min={0} max={8} step={0.5} onCommit={v => set({ spread: v })}/></>}
    {kind === 'scatter' && <PhotoFoliage key={project} project={project} onAdded={id => {
      setOptions(o => ({ ...o, types: [id, ...o.types.filter(t => t !== id)] }));
      set({ scatterTypes: [id], scatterErase: false, armed: false });
    }}/>}
    {kind === 'scatter' && <ScatterControls brush={brush} types={options.types} set={set}/>}
    {kind === 'road' && <Choice label="Road type" value={brush.roadType} options={options.roads} onChange={v => set({ roadType: v })}/>}
    {kind === 'river' && <Slider label="Width, m" value={brush.width} min={2} max={80} step={1} onCommit={v => set({ width: v })}/>}
    {kind === 'region' && <Slider label="Radius (cells)" value={Math.floor(brush.radius)} min={0} max={24} step={1} onCommit={v => set({ radius: v || 0.5 })}/>}
    {kind === 'field' && <Slider label="Radius (cells)" value={Math.round(brush.radius)} min={0} max={24} step={1} onCommit={v => set({ radius: v || 0.25 })}/>}
    {continuous && kind !== 'region' && kind !== 'field' && !(kind==='sparse' && brush.sparseMode==='create') && <Slider label={kind === 'objects' ? 'Spacing' : 'Radius'} value={brush.radius} min={stamping?0.25:0.5} max={stamping?32:24} step={stamping?0.25:0.5} onCommit={v => set({ radius: v })}/>}
    {((kind === 'terrain' && brush.op!=='set') || (kind === 'paint' && usesDetail)) && <Slider label={stamping?'Stamp height':'Strength'} value={brush.strength} min={stamping?-6:0.05}
      max={kind === 'paint' || brush.op === 'smooth' || brush.op === 'flatten' || brush.op === 'erode' ? 1 : 6} step={0.05} onCommit={v => set({ strength: v })}/>}
    {editing && <p className="ptp__hint">Drag a {kind === 'road' ? 'road node' : 'river point'} in the Scene to move it</p>}
    {brush.pickHeight && <p className="ptp__hint">Click the terrain to sample its elevation · Esc cancels</p>}
    {brush.armed && !brush.pickHeight && <p className="ptp__hint">{kind==='terrain' && brush.op==='stamp' ? 'Click in the Scene to place one stamp' : continuous ? 'Drag in the Scene to paint' : 'Drag the path in the Scene; it is built on release'} · one History step per stroke · [ ] size · Esc stops</p>}
    {(kinds.includes('terrain') || kinds.includes('region') || kind === 'river') && <details><summary>World overlays</summary><EcologyLayerPicker/></details>}
    {error && <div className="tool__error" role="alert">{error}</div>}
  </div>;
}
