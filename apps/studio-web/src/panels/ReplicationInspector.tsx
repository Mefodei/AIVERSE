import {useState} from 'react';
import {invoke} from '../bridge';
import {StudioButton,StudioInput,StudioSelect,StudioTextarea} from '../ui';
import {bindings,canPredict,canShowVisual,changeType,fieldTypes,networkFields,physicsFields,parsePrefabDrafts,rpcFieldAvailable,sceneFields,updateField,
  type WorldStream,type FieldType,type PrefabDraft,type ReplicaField,type ReplicaRpc,type SceneNetwork,type ScenePhysics} from './replicaFields';

export function ReplicationInspector({project,disabled}:{project:string;disabled:boolean}){
  const [files,setFiles]=useState<string[]>([]);
  const [file,setFile]=useState('');
  const [source,setSource]=useState('');
  const [rows,setRows]=useState<ReplicaField[]>([]);
  const [streams,setStreams]=useState<WorldStream[]>([]);
  const [rpc,setRpc]=useState<ReplicaRpc[]>([]);
  const [prefabs,setPrefabs]=useState<PrefabDraft[]>([]);
  const [physics,setPhysics]=useState<ScenePhysics>({bodyPredictionRadius:0,lagCompensationMs:0});
  const [network,setNetwork]=useState<SceneNetwork>({});
  const [busy,setBusy]=useState(false);
  const [dirty,setDirty]=useState(false);
  const [message,setMessage]=useState('');
  async function run(task:()=>Promise<void>){
    setBusy(true);setMessage('');
    try{await task();}catch(e){setMessage(e instanceof Error?e.message:'Could not update replication fields.');}
    finally{setBusy(false);}
  }
  async function refresh(){
    const group=await invoke('studio.placeGroup',{action:'status',project});
    setFiles(group.scenes);
    if(!group.scenes.length)setMessage(['idle','failed'].includes(group.state)?
      'Add a Place JSON scene under place/ in this project.':'Stop the Place group before choosing a scene.');
  }
  async function load(name:string){
    setFile(name);setSource('');setRows([]);setStreams([]);setRpc([]);setPrefabs([]);setNetwork({});setDirty(false);
    if(!name)return;
    const {result}=await invoke('studio.op',{expectedProject:project,op:'game_file_read',params:{path:'place/'+name}});
    const text=(result as {text:string}).text;
    const scene=sceneFields(text);
    setRows(scene.rows);
    setStreams(scene.streams);
    setRpc(scene.rpc);
    setNetwork(scene.network);
    setPhysics(scene.physics);
    setPrefabs(scene.prefabs.map(p=>({id:p.id,parts:JSON.stringify(p.parts,null,2)})));
    setSource(text);
  }
  async function save(){
    const text=sceneFields(source).replace(rows,rpc,parsePrefabDrafts(prefabs),network,physics,streams);
    await invoke('studio.op',{expectedProject:project,op:'game_file_write',
      params:{path:'place/'+file,text,expectedText:source}});
    setSource(text);setDirty(false);setMessage('Saved. Start a new group in Game to apply.');
  }
  function change(next:ReplicaField[]){setRows(next);setDirty(true);setMessage('');}
  function patch(index:number,delta:Partial<ReplicaField>){
    change(rows.map((r,i)=>i===index?updateField(r,delta):r));
  }
  const targets=new Set([...rows.flatMap(r=>r.target?[r.target]:[]),...streams.map(s=>s.target)]);
  function patchStream(target:string,delta:Partial<Omit<WorldStream,'target'>>){
    const previous=streams.find(s=>s.target===target);
    const next={target,...previous,...delta};
    if(!next.fracture&&!next.deformation&&!next.plant)setStreams(streams.filter(s=>s.target!==target));
    else setStreams(previous?streams.map(s=>s===previous?next:s):[...streams,next]);
    setDirty(true);setMessage('');
  }
  const writable=rows.filter(r=>r.write==='owner'&&!r.prediction&&r.key);
  const firstFree=writable.find(r=>rpcFieldAvailable(rpc,r.target,r.key));
  function editRpc(next:ReplicaRpc[]){setRpc(next);setDirty(true);setMessage('');}
  function patchRpc(index:number,delta:Partial<ReplicaRpc>){
    editRpc(rpc.map((r,i)=>i===index?{...r,...delta}:r));
  }
  function editPrefabs(next:PrefabDraft[]){setPrefabs(next);setDirty(true);setMessage('');}
  function patchPrefab(index:number,delta:Partial<PrefabDraft>){
    const old=prefabs[index].id;
    if(delta.id!==undefined&&old&&prefabs.filter(p=>p.id===old).length===1)
      change(rows.map(r=>r.prefab===old?{...r,prefab:delta.id}:r));
    editPrefabs(prefabs.map((p,i)=>i===index?{...p,...delta}:p));
  }
  return <details className="insp-replica" onToggle={e=>{
    if(e.currentTarget.open&&!file&&!busy)void run(refresh);
  }}>
    <summary>Network · Place replication{dirty?' •':''}</summary>
    <fieldset disabled={disabled||busy}>
      <div className="insp-comp__hint">Leave Entity blank for players. Matching entity names share one object. Owner ID is the authenticated player ID.</div>
      <StudioSelect aria-label="Replication scene" value={file} disabled={dirty}
        onChange={e=>void run(()=>load(e.target.value))}>
        <option value="">Choose project scene</option>
        {files.map(name=><option key={name} value={name}>place/{name}</option>)}
      </StudioSelect>
      {!file&&<StudioButton onClick={()=>void run(refresh)}>Refresh</StudioButton>}
      {source&&<details>
        <summary>Snapshot budget</summary>
        <fieldset>
          <small>Per client. The simulation rate caps snapshots per second. Leave a field blank to use its default.</small>
          {networkFields.map(({key,min,max,label,defaultValue})=>
            <label key={key}>{label}<StudioInput type="number" step={1} min={min} max={max}
              value={network[key]??''} placeholder={String(defaultValue)} title={min+'–'+max}
              onChange={e=>{
                setNetwork({...network,[key]:e.target.value===''?undefined:e.target.valueAsNumber});
                setDirty(true);setMessage('');
              }}/></label>)}
          <small>Budget limits bytes per second. Snapshot size limits bytes per update.</small>
        </fieldset>
      </details>}
      {source&&<details>
        <summary>Network physics</summary>
        <fieldset>
          <small>Predict nearby moving bodies locally. The server checks delayed pushes against recent contacts.</small>
          {physicsFields.map(({key,label,max})=>
            <label key={key}>{label}<StudioInput type="number" step={1} min={0} max={max}
              value={Number.isNaN(physics[key])?'':physics[key]} title={'0–'+max}
              onChange={e=>{
                setPhysics({...physics,[key]:e.target.valueAsNumber});
                setDirty(true);setMessage('');
              }}/></label>)}
          <small>Set either value to 0 to disable it. Up to 25 m and 250 ms.</small>
        </fieldset>
      </details>}
      {source&&<details>
        <summary>World state</summary>
        <small>Enabled channels are public to observers of the entity. Only the server can update them.</small>
        {!targets.size&&<small>Name an entity in a replication field below to choose channels.</small>}
        {Array.from(targets,target=>{
          const {fracture,deformation,plant}=streams.find(s=>s.target===target)??{target};
          return <fieldset key={target}>
            <legend>{target}</legend>
            {!rows.some(r=>r.target===target)&&<small>Target removed. Restore it or switch off its channels.</small>}
            <label>Fracture<StudioSelect value={fracture?'on':'off'}
              onChange={e=>patchStream(target,{fracture:e.target.value==='on'?true:undefined})}>
              <option value="off">Off</option><option value="on">On</option>
            </StudioSelect></label>
            <label>Deformation<StudioSelect value={deformation??'off'}
              onChange={e=>patchStream(target,{deformation:e.target.value==='off'?undefined:e.target.value as WorldStream['deformation']})}>
              <option value="off">Off</option><option value="sprite">Sprite</option><option value="mesh">3D mesh</option>
            </StudioSelect></label>
            <label>Plant<StudioSelect value={plant?'on':'off'}
              onChange={e=>patchStream(target,{plant:e.target.value==='on'?{speciesId:1,key:''}:undefined})}>
              <option value="off">Off</option><option value="on">On</option>
            </StudioSelect></label>
            {plant&&<>
              <label>Species ID<StudioInput type="number" min={1} max={4294967295} step={1}
                value={Number.isNaN(plant.speciesId)?'':plant.speciesId}
                onChange={e=>patchStream(target,{plant:{...plant,speciesId:e.target.valueAsNumber}})}/></label>
              <label>Plant key<StudioInput inputMode="numeric" value={plant.key}
                onChange={e=>patchStream(target,{plant:{...plant,key:e.target.value}})}/></label>
            </>}
          </fieldset>;
        })}
      </details>}
      {rows.map((r,i)=><fieldset key={i}>
        <label>Entity<StudioInput placeholder="Each player" value={r.target??''}
          onChange={e=>{
            const target=e.target.value||undefined;
            const owner=target?rows.find(row=>row.target===target)?.owner:undefined;
            patch(i,{target,owner,binding:target?r.binding:undefined});
          }}/></label>
        {r.target&&<label>Owner ID<StudioInput placeholder="Server" value={r.owner??''}
          onChange={e=>change(rows.map(row=>row.target===r.target?updateField(row,{owner:e.target.value||undefined}):row))}/></label>}
        <label>Field<StudioInput value={r.key} placeholder="Stats.score" onChange={e=>patch(i,{key:e.target.value})}/></label>
        {r.target&&<label>Binding<StudioSelect value={r.binding??''} onChange={e=>{
          const name=e.target.value;
          patch(i,name?changeType(bindings[name],name):{binding:undefined});
        }}>
          <option value="">Dynamic field</option>
          {Object.keys(bindings).map(k=><option key={k}>{k}</option>)}
        </StudioSelect></label>}
        <label>Type<StudioSelect value={r.type??'int'} disabled={!!r.binding}
          onChange={e=>patch(i,changeType(e.target.value as FieldType))}>
          {fieldTypes.map(t=><option key={t}>{t}</option>)}
        </StudioSelect></label>
        <label>Visible to<StudioSelect value={r.read} onChange={e=>{
          const read=e.target.value as ReplicaField['read'];
          patch(i,{read,write:read==='server'?'server':r.write});
        }}>
          <option value="server">Server only</option><option value="owner">Owner</option><option value="public">All observers</option>
        </StudioSelect></label>
        {canShowVisual(r)&&<>
          <label>Visual shape<StudioSelect value={r.visual??''}
            onChange={e=>patch(i,{visual:(e.target.value||undefined) as ReplicaField['visual']})}>
            <option value="">None</option><option value="box">Box</option><option value="sphere">Sphere</option>
            <option value="prefab">Prefab</option>
          </StudioSelect></label>
          {r.visual==='prefab'&&<>
            <label>Prefab<StudioSelect value={r.prefab??''} onChange={e=>patch(i,{prefab:e.target.value})}>
              <option value="">Choose prefab</option>
              {r.prefab&&!prefabs.some(p=>p.id===r.prefab)&&<option value={r.prefab}>Missing · {r.prefab}</option>}
              {prefabs.map((p,n)=>p.id&&<option key={n} value={p.id}>{p.id}</option>)}
            </StudioSelect></label>
            {!prefabs.length&&<small>Add a prefab below to supply the visual.</small>}
            <label>Clip<StudioInput placeholder="Optional" value={r.clip??''}
              onChange={e=>patch(i,{clip:e.target.value||undefined})}/></label>
            {(['speed','fade'] as const).map(k=><label key={k}>{k==='speed'?'Speed':'Fade (s)'}
              <StudioInput type="number" step="any" min={0} max={k==='speed'?8:5}
                placeholder={k==='speed'?'1':'0.15'} value={r[k]??''}
                onChange={e=>patch(i,{[k]:e.target.value===''?undefined:e.target.valueAsNumber})}/></label>)}
            <label>Loop<StudioSelect value={String(r.loop??true)} onChange={e=>patch(i,{loop:e.target.value==='true'})}>
              <option value="true">Repeat</option><option value="false">Play once</option>
            </StudioSelect></label>
          </>}
          {r.visual&&<>
            <label>Radius<StudioInput type="number" step="any" min={0} max={1024} placeholder="0"
              value={r.radius??''} onChange={e=>patch(i,{radius:e.target.value===''?undefined:e.target.valueAsNumber})}/></label>
            <small>0 sends to everyone. Use 0.1–1024 world units to limit the entire entity. Owners stay in range.</small>
            <label>Priority<StudioInput type="number" step="any" min={0.1} max={10} placeholder="1"
              value={r.priority??''} onChange={e=>patch(i,{priority:e.target.value===''?undefined:e.target.valueAsNumber})}/></label>
            <small>Higher priority (0.1–10) favors this entity when snapshots are full.</small>
            <small>Interpolated on clients. No collider. Position limits −1024 to 1024.</small>
          </>}
        </>}
        <label>Write access<StudioSelect disabled={r.read==='server'} value={r.write}
          onChange={e=>patch(i,{write:e.target.value as ReplicaField['write']})}>
          <option value="server">Server only</option><option value="owner">Server + owner</option>
        </StudioSelect></label>
        {r.target&&<>
          <label>Owner sync<StudioSelect disabled={!r.prediction&&!canPredict(r,rpc)}
            value={r.prediction?'predict':'server'}
            onChange={e=>patch(i,{prediction:e.target.value==='predict'?true:undefined})}>
            <option value="server">Wait for server</option>
            <option value="predict">Predict and reconcile</option>
          </StudioSelect></label>
          {!canPredict(r,rpc)&&<small>Prediction needs an owner ID, owner write access and no RPC on this field.</small>}
        </>}
        {!['string','bool','quat'].includes(r.type??'int')&&(['min','max'] as const).map(k=>
          <label key={k}>{k}<StudioInput type="number" step="any" value={Number.isNaN(r[k])?'':r[k]}
            onChange={e=>patch(i,{[k]:e.target.valueAsNumber})}/></label>)}
        {r.binding==='Transform.yaw'&&<small>Turns from 0 up to 1, exclusive</small>}
        {typeof r.initial==='boolean'?<label>Initial<StudioSelect value={String(r.initial)}
          onChange={e=>patch(i,{initial:e.target.value==='true'})}><option>true</option><option>false</option></StudioSelect></label>
        :typeof r.initial==='string'?<label>Initial<StudioInput value={r.initial} onChange={e=>patch(i,{initial:e.target.value})}/></label>
        :Array.isArray(r.initial)?r.initial.map((v,axis,all)=><label key={axis}>Initial {'XYZW'[axis]}
          <StudioInput type="number" step="any" value={Number.isNaN(v)?'':v}
            onChange={e=>patch(i,{initial:all.map((old,j)=>j===axis?e.target.valueAsNumber:old)})}/></label>)
        :<label>Initial<StudioInput type="number" step={r.type==='float'?'any':1}
            value={Number.isNaN(r.initial)?'':r.initial} onChange={e=>patch(i,{initial:e.target.valueAsNumber})}/></label>}
        {r.type==='quat'&&<small>Nonzero XYZW rotation, normalized on the server</small>}
        <StudioButton onClick={()=>change(rows.filter((_,n)=>n!==i))}>Remove field</StudioButton>
      </fieldset>)}
      {source&&<div>
        <StudioButton onClick={()=>change([...rows,
          {key:'',read:'server',write:'server',initial:0,min:0,max:100}])}>Add field</StudioButton>
        <details>
          <summary>Visual prefabs · {prefabs.length}/64</summary>
          <small>Use paths relative to project content. Each part needs one model or sprite.
            Parent indices start at 0 and refer to earlier parts. Optional transforms use XYZ offset,
            XYZ scale and XYZW rotation.</small>
          {prefabs.map((p,i)=><fieldset key={i}>
            <label>Prefab ID<StudioInput value={p.id} placeholder="crate"
              onChange={e=>patchPrefab(i,{id:e.target.value})}/></label>
            <small>Parts · JSON array (1–32)</small>
            <StudioTextarea aria-label={'Parts for '+(p.id||'prefab '+(i+1))} rows={7} spellCheck={false}
              placeholder='[{"model":"models/crate.glb"}]' value={p.parts} onChange={e=>patchPrefab(i,{parts:e.target.value})}/>
            <StudioButton onClick={()=>editPrefabs(prefabs.filter((_,n)=>n!==i))}>Remove prefab</StudioButton>
          </fieldset>)}
          <StudioButton disabled={prefabs.length>=64} onClick={()=>editPrefabs([...prefabs,
            {id:'',parts:JSON.stringify([{model:''}],null,2)}])}>Add prefab</StudioButton>
        </details>
        <details>
          <summary>RPCs · {rpc.length}/32</summary>
          <small>Choose a field with Server + owner write access. Name and event must be unique.</small>
          {rpc.map((call,i)=>{
            const target=call.target??'';
            const choices=writable.filter(r=>rpcFieldAvailable(rpc,r.target,r.key,i));
            const targets=Array.from(new Set(choices.map(r=>r.target??'')));
            const fields=choices.filter(r=>(r.target??'')===target);
            const conflict=!rpcFieldAvailable(rpc,target,call.field,i);
            return <fieldset key={i}>
              <label>Name<StudioInput value={call.name} placeholder="setPower" maxLength={48}
                onChange={e=>patchRpc(i,{name:e.target.value})}/></label>
              <label>Target<StudioSelect value={target} onChange={e=>{
                const name=e.target.value;
                patchRpc(i,{target:name||undefined,field:choices.find(r=>(r.target??'')===name)?.key??''});
              }}>
                {!targets.includes(target)&&<option value={target}>Unavailable · {target||'Each player'}</option>}
                {targets.map(name=><option key={name} value={name}>{name||'Each player'}</option>)}
              </StudioSelect></label>
              <label>Field<StudioSelect value={call.field} onChange={e=>patchRpc(i,{field:e.target.value})}>
                {!fields.some(r=>r.key===call.field)&&<option value={call.field}>Unavailable · {call.field}</option>}
                {fields.map((r,n)=><option key={n} value={r.key}>{r.key}</option>)}
              </StudioSelect></label>
              {conflict&&<small role="status">A limited RPC cannot share this field. Select another field or remove the other RPC.</small>}
              <label>Event<StudioInput value={call.event} placeholder="powerChanged" maxLength={48}
                onChange={e=>patchRpc(i,{event:e.target.value})}/></label>
              <label>Cooldown<StudioInput type="number" min={0} max={3600} step={1} placeholder="0"
                value={call.cooldownTicks??''} onChange={e=>patchRpc(i,{cooldownTicks:e.target.value===''?undefined:e.target.valueAsNumber})}/></label>
              <label>Burst<StudioInput type="number" min={1} max={16} step={1} placeholder="1"
                value={call.burst??''} onChange={e=>patchRpc(i,{burst:e.target.value===''?undefined:e.target.valueAsNumber})}/></label>
              {(call.cooldownTicks??0)>0
                ?<small>Recover one call every {call.cooldownTicks} {call.cooldownTicks===1?'tick':'ticks'}, up to the burst limit.
                  Direct client writes and other RPCs on this field are blocked.</small>
                :<small>Cooldown in ticks. 0 disables the limit and requires burst 1.</small>}
              <StudioButton onClick={()=>editRpc(rpc.filter((_,n)=>n!==i))}>Remove RPC</StudioButton>
            </fieldset>;
          })}
          <StudioButton disabled={rpc.length>=32||!firstFree} onClick={()=>firstFree&&editRpc([...rpc,
            {name:'',event:'',target:firstFree.target,field:firstFree.key}])}>Add RPC</StudioButton>
        </details>
        <StudioButton disabled={!dirty} onClick={()=>void run(save)}>Save replication</StudioButton>
      </div>}
      {file&&<StudioButton onClick={()=>void run(()=>load(file))}>{dirty?'Discard and reload':'Reload'}</StudioButton>}
      {message&&<div role="status">{message}</div>}
    </fieldset>
  </details>;
}
