import {DeformationBody,validBody,type MeshBody} from './DeformationBody';
import {useEffect,useState} from 'react';
import {invoke} from '../bridge';
import {StudioButton,StudioInput,StudioSelect} from '../ui';
import './SpriteDeformation.css';

type Position={x:number;y:number;z:number};
type Push=Position & {dx:number;dy:number;dz:number;radius:number;strength:number};
type Zone=Position & {node:string;threshold:number};
type Shape=MeshBody & {points:Push[];interiors:Zone[];byHealth:boolean;collision:boolean;box3dMesh:boolean};
type Preview={activePoints:number;interiors:{node:string;visible:boolean}[]};
const origin={x:0,y:0,z:0};
const initial:Push={...origin,dx:0,dy:1,dz:0,radius:.45,strength:.1};
const zone:Zone={...origin,node:'',threshold:.05};

function fields<T extends Position>(value:T,keys:(keyof T)[],change:(next:T)=>void){
  return <div className="sprite-dent__fields">{keys.map(key=><label key={String(key)}>{String(key)}
    <StudioInput type="number" step="any" value={String(value[key])}
      onChange={event=>{const n=event.target.valueAsNumber;if(Number.isFinite(n))change({...value,[key]:n});}}/>
  </label>)}</div>;
}

export default function ObjectDeformation({project,type,busy,save}:{
  project:string;type:unknown;busy:boolean;save:(value:Shape|null)=>Promise<boolean>
}){
  const view=(type as {view?:{deformation?:Partial<Shape>;model?:string}})?.view;
  const source=view?.deformation;
  const [recipe,setRecipe]=useState<Shape>(()=>({...source,box3dMesh:source?.box3dMesh??false,collision:source?.collision??true,byHealth:source?.byHealth??false,
    points:(source?.points??[]).map(p=>({...initial,...p,strength:p.strength??1})),
    interiors:(source?.interiors??[]).map(z=>({...zone,...z,threshold:z.threshold??.01}))}));
  const [open,setOpen]=useState(false);
  const [hp,setHp]=useState(0);
  const [index,pick]=useState(0);
  const [zoneId,choose]=useState(0);
  const [result,setResult]=useState<Preview|null>(null);
  const [error,setError]=useState('');
  const {points,interiors}=recipe;
  const selected=points[index],detail=interiors[zoneId];
  useEffect(()=>{
    if(!open)return;
    let live=true;
    setResult(null);
    const timer=setTimeout(()=>{
      void invoke('studio.op',{op:'object_deformation_preview',expectedProject:project,params:{recipe,hp}})
        .then(({result})=>{if(live){setResult(result as Preview);setError('');}})
        .catch(e=>{if(live)setError(String(e));});
    },60);
    return ()=>{live=false;clearTimeout(timer);};
  },[project,open,recipe,hp]);
  const changeZone=(next:Zone)=>setRecipe({...recipe,interiors:interiors.map((z,i)=>i===zoneId?next:z)});
  return <details className="sprite-dent rules__group" open={open} onToggle={e=>setOpen(e.currentTarget.open)}>
    <summary>3D deformation</summary>
    {open&&<fieldset disabled={busy}>
      <small>Use a rigid model with a shared local origin. Radius and displacement use mesh units. Check the final shape in Play.</small>
      <div className="sprite-dent__actions">
        {selected&&<StudioSelect aria-label="3D point" value={index} onChange={e=>pick(Number(e.target.value))}>
          {points.map((_,i)=><option key={i} value={i}>Point {i+1} / {points.length}</option>)}
        </StudioSelect>}
        <StudioButton onClick={()=>{pick(points.length);setRecipe({...recipe,points:[...points,{...initial}]});}}>Add 3D point</StudioButton>
        {selected&&<StudioButton onClick={()=>{pick(Math.max(0,index-1));setRecipe({...recipe,points:points.filter((_,i)=>i!==index)});}}>Delete point</StudioButton>}
      </div>
      {selected&&fields(selected,['x','y','z','dx','dy','dz','radius','strength'],
        next=>setRecipe({...recipe,points:points.map((p,i)=>i===index?next:p)}))}
      <strong>Interior parts</strong>
      <small>Enter a model node name and a local anchor. Its subtree appears when displacement at the anchor reaches the threshold.</small>
      <div className="sprite-dent__actions">
        {detail&&<StudioSelect aria-label="Interior part" value={zoneId} onChange={e=>choose(Number(e.target.value))}>
          {interiors.map((z,i)=><option key={i} value={i}>{z.node||'Part '+(i+1)}</option>)}
        </StudioSelect>}
        <StudioButton onClick={()=>{choose(interiors.length);setRecipe({...recipe,interiors:[...interiors,{...zone}]});}}>Add part</StudioButton>
        {detail&&<StudioButton onClick={()=>{choose(Math.max(0,zoneId-1));setRecipe({...recipe,interiors:interiors.filter((_,i)=>i!==zoneId)});}}>Delete part</StudioButton>}
      </div>
      {detail&&<><label>Node <StudioInput value={detail.node} onChange={e=>changeZone({...detail,node:e.target.value})}/></label>
        {fields(detail,['x','y','z','threshold'],changeZone)}</>}
      <label><input type="checkbox" checked={recipe.collision} onChange={e=>setRecipe({...recipe,collision:e.target.checked,box3dMesh:e.target.checked&&recipe.box3dMesh})}/>Deform collision body</label>
      <small>Changes unit separation and projectile contacts. The body follows local dents up to twice its original radius.</small>
      <label><input type="checkbox" disabled={!recipe.collision} checked={recipe.box3dMesh}
        onChange={e=>setRecipe({...recipe,box3dMesh:e.target.checked})}/>Rebuild Box3D triangle mesh</label>
      {recipe.box3dMesh&&!view?.model&&<small role="alert">Assign a rigid model before applying mesh collision.</small>}
      {recipe.box3dMesh&&<DeformationBody body={recipe} change={patch=>setRecipe({...recipe,...patch})}/>}
      <small>Requires physics-enabled offline Play. Uses the rigid model and visible interior triangles. GameCore uses its own contact radius.</small>
      <label><input type="checkbox" checked={recipe.byHealth} onChange={e=>setRecipe({...recipe,byHealth:e.target.checked})}/>Scale with lost health</label>
      {recipe.byHealth&&<label>Preview HP<input type="range" min="0" max="1" step=".01" value={hp} onChange={e=>setHp(Number(e.target.value))}/><output>{Math.round(hp*100)}%</output></label>}
      {result&&<small>Active points {result.activePoints} · Visible parts {result.interiors.filter(z=>z.visible).map(z=>z.node).join(', ')||'none'}</small>}
      {error&&<div role="alert">{error}</div>}
      <div className="sprite-dent__actions">
        <StudioButton disabled={(recipe.box3dMesh&&!validBody(recipe))||!result||!!error||(recipe.box3dMesh&&!view?.model)} onClick={()=>void save(recipe)}>Apply to model</StudioButton>
        {source&&<StudioButton onClick={()=>void save(null)}>Remove deformation</StudioButton>}
      </div>
    </fieldset>}
  </details>;
}
