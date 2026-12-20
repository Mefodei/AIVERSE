import { useEffect, useState } from 'react';
import { invoke } from '../bridge';
import type {StudioGraphDocumentScope} from '../types';
import StaticGeometryDiagnostics from './StaticGeometryDiagnostics';
import {StudioSelect} from '../ui';
import './StaticGeometryPanel.css';
interface Instance { id:string; model:string; mode:'auto'|'strata'|'lod' }
interface Scene { vertexBudgetMB?:number; canStreamVertices?:boolean; file:string; source:"project"|"map"; instances:Instance[] }

export default function StaticGeometryPanel({projectPath,document}:{projectPath:string;document?:StudioGraphDocumentScope|null}) {
  const [scene,setScene]=useState<Scene|null>(null);
  const [error,setError]=useState('');
  const [busy,setBusy]=useState(true);
  const [revision,setRevision]=useState(0);
  const epoch=document?.epoch;
  const mapRevision=document?.revision;
  useEffect(()=>{
    if(!projectPath)return;
    let live=true;
    setBusy(true);
    setError('');
    invoke('studio.op',{op:'geometry_instances_list',expectedProject:projectPath,expectedDocumentEpoch:epoch,params:{scope:'document'}})
      .then(({result})=>{if(live)setScene(result as Scene);})
      .catch(e=>{if(live){setScene(null);setError(String(e));}})
      .finally(()=>{if(live)setBusy(false);});
    return ()=>{live=false;};
  },[projectPath,epoch,mapRevision,revision]);

  async function changeSettings(settings:{id:string;mode:string}|{vertexBudgetMB:number}){
    setBusy(true);
    setError('');
    try{
      await invoke('studio.op',{op:'geometry_strata_set',expectedProject:projectPath,expectedDocumentEpoch:epoch,
        params:{...settings,scope:'document',expectedFile:scene?.file}});
      setRevision(r=>r+1);
    }catch(e){setError(String(e));setBusy(false);}
  }
  if(!projectPath)return <p>Open a project to edit static geometry.</p>;
  return <section className="static-geometry">
    <header><span><strong>{scene?.file||'Static geometry'}</strong>{scene?.file&&<small>{scene.source==='map'?'Map geometry':'Project geometry'}</small>}</span>
      <button type="button" disabled={busy} onClick={()=>setRevision(r=>r+1)}>Reload</button></header>
    {error&&<p role="alert">{error}</p>}
    {busy&&!scene&&<p role="status">Loading static geometry…</p>}
    {scene&&!scene.instances.length&&<p>{scene.file?'No static objects in this scene.':'No static geometry file configured for this map.'}</p>}
    {scene?.canStreamVertices&&<label><span><b>STRATA vertex pages</b><small>Per model · Metal and Vulkan</small></span>
      <StudioSelect aria-label="STRATA vertex budget per model" disabled={busy} value={scene.vertexBudgetMB??0}
        onChange={event=>void changeSettings({vertexBudgetMB:Number(event.target.value)})}>
        <option value="0">Off</option>
        {[...new Set([4,8,16,32,64,128,256,512,1024,...(scene.vertexBudgetMB?[scene.vertexBudgetMB]:[])])]
          .sort((a,b)=>a-b).map(mb=><option key={mb} value={mb}>{mb} MiB</option>)}
      </StudioSelect></label>}
    {scene?.instances.map(row=><label key={row.id}><span><b>{row.id}</b><small>{row.model}</small></span>
      <StudioSelect aria-label={'Rendering mode for '+row.id} disabled={busy||!row.id} value={row.mode}
        onChange={event=>void changeSettings({id:row.id,mode:event.target.value})}>
        <option value="auto">Auto</option><option value="strata">STRATA</option><option value="lod">LOD</option>
      </StudioSelect></label>)}
    <StaticGeometryDiagnostics project={projectPath}/>
  </section>;
}
