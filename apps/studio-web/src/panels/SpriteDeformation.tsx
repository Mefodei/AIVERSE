import {DeformationBody,validBody,type MeshBody} from './DeformationBody';
import {useEffect,useRef,useState} from 'react';
import {invoke} from '../bridge';
import {createPanelInput,StudioButton,StudioSelect,StudioInput} from '../ui';
import './SpriteDeformation.css';

type Control={x:number;y:number;radius:number;dx:number;dy:number;strength:number};
const defaultGrid={columns:12,rows:8};
type Recipe=MeshBody & typeof defaultGrid & {points:Control[];byHealth:boolean;collision:boolean;box3dMesh:boolean};
function readRecipe(value?:Partial<Control & Recipe>):Recipe{
  const {byHealth=false,box3dMeshPairs,box3dMeshCCD,box3dMeshImpactLimit,box3dMeshImpactPolicy,box3dRestitution,box3dDynamic,box3dMass,box3dInertia,box3dGravity,box3dMesh=false,collision=true,columns=defaultGrid.columns,rows=defaultGrid.rows,points,...single}=value??{};
  return {byHealth,box3dMeshPairs,box3dMeshCCD,box3dMeshImpactLimit,box3dMeshImpactPolicy,box3dRestitution,box3dDynamic,box3dMass,box3dInertia,box3dGravity,box3dMesh,collision,columns,rows,points:(Array.isArray(points)&&points.length?points:[single]).map(p=>({...defaults,...p}))};
}
type Grid=typeof defaultGrid & {points:[number,number,number,number][];indices:number[]};
type Sprite={size?:number|number[];pixelsPerCell?:number;sheet?:string;frame?:number[];mode?:string;deformation?:Partial<Control & Recipe>};
const defaults:Control={x:.5,y:0,radius:.45,dx:0,dy:1,strength:1};
const controls=[['x','Impact X',0],['y','Impact Y',0],['radius','Radius',.15],['strength','Strength',0],['dx','Horizontal push',-1],['dy','Vertical push',-1]] as const;

// Studio receives both UV and final positions from the native mesh owner.
// Each source triangle maps affinely to its displaced destination.
function paint(canvas:HTMLCanvasElement,grid:Grid,image:HTMLImageElement|null,wire:boolean,handles:Control[],selected:number){
  const ctx=canvas.getContext('2d');
  if(!ctx)return null;
  ctx.clearRect(0,0,canvas.width,canvas.height);
  const ratio=image?image.width/image.height:1.8;
  const width=Math.max(1,...grid.points.map(p=>Math.abs(p[2]-.5)*2));
  const height=Math.max(1,...grid.points.map(p=>Math.abs(p[3]-.5)*2));
  const w=Math.min(660/width,344*ratio/height),h=w/ratio;
  const path=new Path2D();
  for(let i=0;i<grid.indices.length;i+=3){
    const [a,b,c]=grid.indices.slice(i,i+3).map(index=>grid.points[index]);
    const x=(p:typeof a)=>canvas.width/2+(p[2]-.5)*w;
    const y=(p:typeof a)=>canvas.height/2+(p[3]-.5)*h;
    const triangle=new Path2D();
    triangle.moveTo(x(a),y(a));triangle.lineTo(x(b),y(b));triangle.lineTo(x(c),y(c));triangle.closePath();
    path.addPath(triangle);
    if(!image)continue;
    const u=b[0]-a[0],v=b[1]-a[1],s=c[0]-a[0],t=c[1]-a[1],det=u*t-v*s;
    const transform=(f:typeof x)=>{
      const m=((f(b)-f(a))*t-(f(c)-f(a))*v)/det;
      const n=((f(c)-f(a))*u-(f(b)-f(a))*s)/det;
      return [m,n,f(a)-m*a[0]-n*a[1]];
    };
    const [xx,xy,tx]=transform(x),[yx,yy,ty]=transform(y);
    // Adjacent antialiased triangle masks sum to full coverage along shared edges.
    ctx.save();ctx.globalCompositeOperation='lighter';ctx.clip(triangle);ctx.setTransform(xx,yx,xy,yy,tx,ty);
    ctx.drawImage(image,0,0,1,1);ctx.restore();
  }
  if(wire||!image){ctx.strokeStyle='#99e7cd';ctx.lineWidth=1.3;ctx.stroke(path);}
  if(handles.length){
    ctx.strokeStyle='#ffffff88';ctx.setLineDash([6,6]);ctx.strokeRect(380-w/2,210-h/2,w,h);ctx.setLineDash([]);
    handles.forEach((point,i)=>{
      const x=380+w*(point.x-.5),y=210+h*(point.y-.5);
      if(i===selected){
        ctx.strokeStyle='#ffcb70';ctx.beginPath();ctx.ellipse(x,y,w*point.radius,h*point.radius,0,0,Math.PI*2);ctx.stroke();
      }
      ctx.fillStyle=i===selected?'#ffbf57':'#fff';ctx.strokeStyle='#152238';ctx.lineWidth=3;
      ctx.beginPath();ctx.arc(x,y,i===selected?11:8,0,Math.PI*2);ctx.fill();ctx.stroke();
    });
  }
  return {w,h};
}

export default function SpriteDeformation({project,type,busy,save}:{
  project:string;type:unknown;busy:boolean;save:(value:Sprite)=>Promise<boolean>
}){
  const sprite=(type as {sprite?:Sprite})?.sprite;
  const [open,setOpen]=useState(false);
  const [sheet,setSheet]=useState(sprite?.sheet??'');
  const [assets,setAssets]=useState<string[]>([]);
  const [recipe,setRecipe]=useState<Recipe>(()=>readRecipe(sprite?.deformation));
  const size=sprite?.size;
  const [dimensions,setDimensions]=useState<number[]>(()=>Array.isArray(size)?[size[0]??1,size[1]??1]:[size??1,size??1]);
  function apply(){
    const next={...sprite,sheet,deformation:recipe};
    if(recipe.box3dMesh){
      next.size=dimensions;
      delete next.pixelsPerCell;
    }
    return save(next);
  }
  const [selected,select]=useState(0);
  const [handles,showHandles]=useState(true);
  const point=recipe.points[selected];
  function update(patch:Partial<Control>){
    setRecipe(current=>({...current,points:current.points.map((p,i)=>i===selected?{...p,...patch}:p)}));
  }
  function append(){
    select(recipe.points.length);
    setRecipe({...recipe,points:[...recipe.points,{...defaults,y:.5}]});
  }
  function remove(){
    select(Math.max(0,selected-1));
    setRecipe({...recipe,points:recipe.points.filter((_,i)=>i!==selected)});
  }
  const [hp,setHp]=useState(0);
  const [wire,setWire]=useState(true);
  const [grid,setGrid]=useState<Grid|null>(null);
  const [error,setError]=useState('');
  const [image,setImage]=useState<HTMLImageElement|null>(null);
  const canvas=useRef<HTMLCanvasElement>(null);
  useEffect(()=>{
    if(!open)return;
    let live=true;
    void invoke('studio.assets',{}).then(({files})=>{
      if(live)setAssets(files.map(f=>f.path).filter(p=>/\.(png|jpe?g|webp)$/i.test(p)).sort());
    }).catch(()=>{if(live)setAssets([]);});
    return ()=>{live=false;};
  },[project,open]);
  useEffect(()=>{
    setImage(null);
    if(!open||!sheet||sprite?.frame)return;
    let live=true;
    void invoke('studio.assetThumbnail',{path:'content/'+sheet}).then(({url})=>{
      if(!url||!live)return;
      const img=new Image();img.onload=()=>{if(live)setImage(img);};img.src=url;
    }).catch(()=>{ /* The wire preview also works for unavailable textures. */ });
    return ()=>{live=false;};
  },[project,open,sheet,sprite?.frame]);
  useEffect(()=>{
    if(!open)return;
    let live=true;
    const timer=setTimeout(()=>{
      void invoke('studio.op',{op:'sprite_deformation_preview',expectedProject:project,params:{recipe,hp}})
        .then(({result})=>{if(live){setError('');setGrid(result as Grid);}})
        .catch(e=>{if(live){setError(String(e));setGrid(null);}});
    },45);
    return ()=>{live=false;clearTimeout(timer);};
  },[project,open,recipe,hp]);
  const frame=useRef<{w:number;h:number}|null>(null);
  const latest=useRef({recipe,selected});
  latest.current={recipe,selected};
  useEffect(()=>{
    frame.current=open&&grid&&canvas.current?paint(canvas.current,grid,image,wire,handles?recipe.points:[],selected):null;
  },[open,grid,image,wire,recipe,selected,handles]);
  useEffect(()=>{
    const surface=canvas.current;
    if(!open||!handles||busy||!surface)return;
    let drag:{before:typeof latest.current;index:number;w:number;h:number}|null=null;
    const commit=(next:typeof latest.current)=>{
      latest.current=next;setRecipe(next.recipe);select(next.selected);
    };
    const cancel=()=>{if(drag)commit(drag.before);drag=null;};
    const input=createPanelInput((method,params)=>invoke(method,params),{
      panel:'rules',viewport:'sprite_deformation',gestureOnly:true,latestPosition:true,
      onCancel:cancel,onError:e=>{cancel();setError(String(e));},
      onEvents:events=>{
        for(const e of events){
          if(e.kind==='cancel'||e.kind==='dragCancel'){cancel();continue;}
          const size=drag??frame.current;
          if(!size)continue;
          const {w,h}=size,rect=surface.getBoundingClientRect();
          if(!rect.width||!rect.height)continue;
          const x=.5+(e.x/rect.width-.5)*surface.width/w,y=.5+(e.y/rect.height-.5)*surface.height/h;
          const current=latest.current.recipe,points=current.points.slice();
          if(e.kind==='select'||e.kind==='dragStart'){
            let index=-1,nearest=11;
            points.forEach((p,i)=>{
              const distance=Math.hypot((p.x-x)*w*rect.width/surface.width,(p.y-y)*h*rect.height/surface.height);
              if(distance<nearest){nearest=distance;index=i;}
            });
            if(index<0){
              if(x<0||x>1||y<0||y>1)continue;
              index=points.length;points.push({...defaults,x,y});
            }
            if(e.kind==='dragStart')drag={before:latest.current,index,w,h};
            commit({recipe:{...current,points},selected:index});
          }else if(drag&&(e.kind==='drag'||e.kind==='dragEnd')){
            const clamp=(n:number)=>Math.max(0,Math.min(1,n));
            points[drag.index]={...points[drag.index],x:clamp(x),y:clamp(y)};
            commit({recipe:{...current,points},selected:drag.index});
            if(e.kind==='dragEnd')drag=null;
          }
        }
      },
    });
    const detach=input.attach(surface);
    return ()=>{detach();drag=null;};
  },[open,handles,busy,project]);
  const gridReady=grid?.columns===recipe.columns&&grid?.rows===recipe.rows;
  if(sprite?.mode==='ground')return <p className="rules__note">Sprite deformation requires billboard or upright mode.</p>;
  return <details className="sprite-dent rules__group" open={open} onToggle={e=>setOpen(e.currentTarget.open)}>
    <summary>Sprite deformation</summary>
    {open&&<fieldset disabled={busy}>
      <label>Sprite image <StudioSelect value={sheet} onChange={e=>setSheet(e.target.value)}>
        <option value="">Select a content image</option>
        {sheet&&!assets.includes(sheet)&&<option>{sheet}</option>}
        {assets.map(p=><option key={p}>{p}</option>)}
      </StudioSelect></label>
      <canvas ref={canvas} width={760} height={420} aria-label="Deformed sprite mesh"/>
      <div className="sprite-dent__actions">
        <strong>Mesh detail</strong>
        <small>{(recipe.columns+1)*(recipe.rows+1)} vertices · {2*recipe.columns*recipe.rows} triangles</small>
        <StudioButton disabled={recipe.columns===defaultGrid.columns&&recipe.rows===defaultGrid.rows}
          onClick={()=>setRecipe({...recipe,...defaultGrid})}>Reset grid</StudioButton>
      </div>
      {(['columns','rows'] as const).map(axis=><label key={axis}>{axis==='columns'?'Columns':'Rows'}
        <input type="range" min="2" max="48" step="1" value={recipe[axis]}
          onChange={e=>setRecipe({...recipe,[axis]:Number(e.target.value)})}/>
        <output>{recipe[axis]}</output>
      </label>)}
      <label><input type="checkbox" checked={handles} onChange={e=>showHandles(e.target.checked)}/>Edit points</label>
      {handles&&<small>Click inside the original frame to add a point. Drag a dot to move it. The ring shows its influence.</small>}
      <div className="sprite-dent__actions">
        <StudioSelect aria-label="Active point" value={selected} onChange={e=>select(Number(e.target.value))}>
          {recipe.points.map((_,i)=><option key={i} value={i}>Point {i+1} / {recipe.points.length}</option>)}
        </StudioSelect>
        <StudioButton onClick={append}>Add point</StudioButton>
        <StudioButton disabled={recipe.points.length===1} onClick={remove}>Delete point</StudioButton>
      </div>
      {error&&<div role="alert">{error}</div>}
      {!image&&<small>{sprite?.frame?'Frame grid preview. Check animation textures in Play.':'Mesh preview. Select a single image to preview its texture.'}</small>}
      <div className="sprite-dent__actions">
        {(['Left','Center','Right'] as const).map((text,i)=><StudioButton key={text} onClick={()=>update({x:[.12,.5,.88][i],y:0,dy:1,dx:0})}>Damage {text}</StudioButton>)}
      </div>
      {controls.map(([key,title,min])=><label key={key}>{title}
        <input type="range" min={min} max="1" step=".01" value={point[key]} onChange={e=>update({[key]:Number(e.target.value)})}/>
        <output>{Math.round(point[key]*100)}%</output>
      </label>)}
      <label><input type="checkbox" checked={wire} onChange={e=>setWire(e.target.checked)}/>Show mesh</label>
      <label><input type="checkbox" checked={recipe.collision} onChange={e=>setRecipe({...recipe,collision:e.target.checked,box3dMesh:e.target.checked&&recipe.box3dMesh})}/>Deform collision body</label>
      <small>Changes unit separation and projectile contacts. The body follows local dents up to twice its original radius.</small>
      <label><input type="checkbox" disabled={!recipe.collision} checked={recipe.box3dMesh}
        onChange={e=>setRecipe({...recipe,box3dMesh:e.target.checked})}/>Rebuild Box3D triangle mesh</label>
      {recipe.box3dMesh&&<DeformationBody body={recipe} change={patch=>setRecipe({...recipe,...patch})}/>}
      <small>Requires physics-enabled offline Play. The local XY plane rotates with a dynamic body. GameCore uses its own contact radius.</small>
      {recipe.box3dMesh&&<>
        <small>Explicit size replaces automatic aspect ratio and pixels per cell.</small>
        {['Width','Height'].map((title,i)=><label key={title}>{title}
          <StudioInput type="number" min=".001" step="any" value={String(dimensions[i])}
            onChange={e=>{const n=e.target.valueAsNumber;if(Number.isFinite(n))setDimensions(dimensions.map((v,j)=>i===j?n:v));}}/>
        </label>)}
      </>}
      <label><input type="checkbox" checked={recipe.byHealth} onChange={e=>setRecipe({...recipe,byHealth:e.target.checked})}/>Scale with lost health</label>
      {recipe.byHealth&&<label>Preview HP<input type="range" min="0" max="1" step=".01" value={hp} onChange={e=>setHp(Number(e.target.value))}/><output>{Math.round(hp*100)}%</output></label>}
      <div className="sprite-dent__actions">
        <StudioButton disabled={(recipe.box3dMesh&&!validBody(recipe))||!sheet||!gridReady||!!error||(recipe.box3dMesh&&dimensions.some(n=>!(n>0)))} onClick={()=>void apply()}>Apply to sprite</StudioButton>
        {sprite?.deformation&&<StudioButton onClick={()=>{const next={...sprite};delete next.deformation;void save(next);}}>Remove deformation</StudioButton>}
      </div>
    </fieldset>}
  </details>;
}
