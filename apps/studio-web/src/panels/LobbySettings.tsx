import {useEffect,useId,useRef,useState} from 'react';
import {invoke} from '../bridge';
import {StudioAlert,StudioBadge,StudioButton,StudioField,StudioInput,StudioSection,StudioSelect,StudioProgress} from '../ui';
import {hostingWrite,lobbyWrite,queueCapacity,validFleet,type FleetNode,readLobby,roomSizeValid,type LobbyPolicy} from './lobbyPolicy';

type Load = {id:string;queue:string;state:string;capacity:number;running:number;clients:number;latencyMs:number;checkpoints?:number;recovering?:number;worker?:string;cpuTenths?:number;rssKiB?:number};
function RemoteHosts({queue,rows,disabled,save}:{queue:LobbyPolicy['queues'][number];rows:Load[];disabled:boolean;save:(nodes:FleetNode[]|null)=>void}){
  const prefix=useId();
  const [id,setId]=useState('');
  const [region,setRegion]=useState('');
  const [address,setAddress]=useState('');
  const [control,setControl]=useState('');
  const nodes=queue.fleet??[];
  const candidate={id:id.trim(),...(region.trim()?{region:region.trim()}:{}),address:address.trim(),control:control.trim(),drain:false};
  const valid=validFleet([...nodes,candidate]);
  return <div className="au-stack">
    <strong>Remote servers · {queue.id}</strong>
    {queue.fleet&&nodes.length===0&&<StudioAlert>No hosts registered. Matches wait in this queue.</StudioAlert>}
    {nodes.length>0&&<small>Enable recovery on two or more updated hosts with synchronized clocks. Changes apply to new matches.</small>}
    {nodes.filter(n=>n.recovery&&!n.drain).length===1&&<StudioAlert>Enable a second recovery host for failover.</StudioAlert>}
    {nodes.map(node=>{
      const load=rows.find(r=>r.id===node.id&&r.queue===queue.id);
      return <div className="au-stack au-stack--tight" key={node.id}>
        <div className="au-row">
          <strong>{node.id}</strong>
          {node.region&&<StudioBadge tone="neutral">{node.region}</StudioBadge>}
          <StudioBadge tone={load?.state==='ready'?'success':load?.state==='offline'?'danger':'neutral'}>{load?.state??'No recent status'}</StudioBadge>
        </div>
        <small style={{overflowWrap:'anywhere'}}>{node.address}</small>
        {load?.checkpoints!==undefined&&(node.recovery||load.checkpoints>0||!!load.recovering)&&
          <small>{load.checkpoints} fresh checkpoints · {load.recovering??0} recovering</small>}
        {load?.worker&&<small>Worker {load.worker}
          {load.worker==='running'&&<> · CPU {(load.cpuTenths??-1)<0?'—':(load.cpuTenths!/10).toFixed(1)+'%'}
            {' · RAM '}{(load.rssKiB??-1)<0?'—':(load.rssKiB!/1024).toFixed(1)+' MiB'}</>}
        </small>}
        {!!load?.capacity&&<>
          <small>{load.running} / {load.capacity} matches</small>
          <StudioProgress label={load.running+' / '+load.capacity+' matches'} value={load.running} max={load.capacity}/>
          <small>{load.clients} clients · {load.latencyMs} ms control round trip</small>
        </>}
        <div className="au-row">
          <StudioBadge tone={node.recovery?'success':'neutral'}>{node.recovery?'Recovery on':'Recovery off'}</StudioBadge>
          <StudioButton disabled={disabled} size="sm" onClick={()=>save(nodes.map(n=>n.id===node.id?{...n,recovery:!n.recovery}:n))}>
            {node.recovery?'Disable recovery':'Enable recovery'}
          </StudioButton>
        </div>
        <div className="au-row">
          <StudioButton disabled={disabled} size="sm" onClick={()=>save(nodes.map(n=>n.id===node.id?{...n,drain:!n.drain}:n))}>{node.drain?'Resume placement':'Drain'}</StudioButton>
          {node.drain&&<StudioButton disabled={disabled||!!load?.running} size="sm" onClick={()=>save(nodes.filter(n=>n.id!==node.id))}>Remove</StudioButton>}
        </div>
      </div>;
    })}
    {nodes.length<16&&<>
      <StudioField label="Node ID" htmlFor={prefix+'id'}><StudioInput id={prefix+'id'} placeholder="eu-1" value={id} onChange={e=>setId(e.target.value)}/></StudioField>
      <StudioField label="Region (optional)" htmlFor={prefix+'region'}><StudioInput id={prefix+'region'} placeholder="eu-west" value={region} onChange={e=>setRegion(e.target.value)}/></StudioField>
      <small>Setting a region shares this game address with signed-in players for ping tests.</small>
      <StudioField label="Game address" htmlFor={prefix+'game'}><StudioInput id={prefix+'game'} placeholder="play.example.com:27017" value={address} onChange={e=>setAddress(e.target.value)}/></StudioField>
      <StudioField label="Private control address" htmlFor={prefix+'control'}><StudioInput id={prefix+'control'} placeholder="battle.internal:27018" value={control} onChange={e=>setControl(e.target.value)}/></StudioField>
      {!!id&&!!address&&!!control&&!valid&&<small>Check the region, unique IDs and host:port endpoints.</small>}
      <StudioButton disabled={disabled||!valid} onClick={()=>save([...nodes,candidate])}>Register server</StudioButton>
    </>}
    {queue.fleet&&!nodes.length&&<StudioButton disabled={disabled} onClick={()=>save(null)}>Use game host</StudioButton>}
    <small>Register running battle servers. Drain stops new assignments and keeps existing matches. Restart Online when changing hosting mode.</small>
  </div>;
}

export function LobbySettings({project,onChanged}:{project:string;onChanged?:()=>void}){
  const id=useId();
  const request=useRef(0);
  const [policy,setPolicy]=useState<LobbyPolicy>();
  const [size,setSize]=useState(4);
  const [open,setOpen]=useState(false);
  const [busy,setBusy]=useState(false);
  const [error,setError]=useState('');
  const [saved,setSaved]=useState(false);
  const [loads,setLoads]=useState<Load[]>([]);
  useEffect(()=>{
    let live=true;
    let timer:ReturnType<typeof setTimeout>;
    async function read(){
      try{
        const {result}=await invoke('studio.op',{expectedProject:project,op:'online_fleet_status',params:{}});
        const data=result as {fresh:boolean;nodes:Load[]};
        if(live)setLoads(data.fresh&&Array.isArray(data.nodes)?data.nodes:[]);
      }catch{if(live)setLoads([]);}
      if(live)timer=setTimeout(read,2500);
    }
    setLoads([]);
    if(policy?.queues.some(q=>q.fleet?.length))void read();
    return ()=>{live=false;clearTimeout(timer);};
  },[project,policy]);
  async function run(write?:LobbyPolicy,queueId?:string,fleet?:FleetNode[]|null){
    const sequence=++request.current;
    setBusy(true);setError('');setSaved(false);
    try{
      const {result}=await invoke('studio.op',{expectedProject:project,
        op:write?'online_rooms_set':'online_rooms_get',params:write&&fleet!==undefined?{queueId,expectedRevision:write.revision,...(fleet===null?{managed:false}:{fleet})}:write?(queueId?hostingWrite(write,queueId):lobbyWrite(write,size,open)):{}});
      if(sequence!==request.current)return;
      const next=readLobby(result);
      setPolicy(next);setSize(next.maxSize||4);setOpen(next.publicRooms);
      if(write){setSaved(true);onChanged?.();}
    }catch(e){
      if(sequence===request.current)setError(e instanceof Error?e.message:String(e));
    }finally{
      if(sequence===request.current)setBusy(false);
    }
  }
  useEffect(()=>{
    setPolicy(undefined);
    void run();
    return ()=>{++request.current;};
  },[project]);
  const edited=policy&&(size!==(policy.maxSize||4)||open!==policy.publicRooms);
  const dirty=policy&&(size!==policy.maxSize||open!==policy.publicRooms);
  return <StudioSection title="Lobby settings" actions={
    <StudioButton size="sm" disabled={busy} onClick={()=>void run()}>Reload</StudioButton>}>
    <div className="au-stack">
      {error&&<StudioAlert tone="danger">{error}</StudioAlert>}
      {!policy&&busy&&<StudioBadge>Loading rooms…</StudioBadge>}
      {policy&&<>
        {!policy.maxSize&&<StudioAlert>Saving enables parties for this project.</StudioAlert>}
        <StudioField label="Room size" htmlFor={id+'-size'} error={roomSizeValid(size)?undefined:'Choose a whole number from 2 to 64.'}>
          <StudioInput id={id+'-size'} type="number" step={1} min={2} max={64} disabled={busy}
            value={Number.isNaN(size)?'':size} onChange={e=>{setSize(e.target.valueAsNumber);setSaved(false);}}/>
        </StudioField>
        <StudioField label="Room discovery" htmlFor={id+'-discovery'} hint={open?
          'Leaders can list rooms for compatible players in a queue. Private rooms still use invite codes.':
          'Players need an invite code to join a room.'}>
          <StudioSelect id={id+'-discovery'} disabled={busy} value={open?'public':'private'}
            onChange={e=>{setOpen(e.target.value==='public');setSaved(false);}}>
            <option value="private">Invite only</option>
            <option value="public">Allow public listings</option>
          </StudioSelect>
        </StudioField>
        {policy.queues.length===0?<StudioAlert>Add a queue in server configuration to match players.</StudioAlert>:
          <div className="au-stack au-stack--tight">
            <strong>Queue capacity</strong>
            <small>A party must fit on one team.</small>
            {policy.queues.map(q=>{
              const cap=queueCapacity(size,q.teamSize);
              return <div key={q.id} className="au-row">
                <span style={{overflowWrap:'anywhere'}}>{q.id}</span>
                <small>{q.teams} × {q.teamSize}</small>
                <StudioBadge tone={cap===1?'warning':'neutral'}>{!cap?'—':cap===1?'Solo only':cap+' per room'}</StudioBadge>
              </div>;
            })}
          </div>}
        <StudioButton variant="primary" disabled={busy||!dirty||!roomSizeValid(size)} onClick={()=>void run(policy)}>Save lobby settings</StudioButton>
        {policy.queues.length>0&&<div className="au-stack au-stack--tight">
          <strong>Dedicated servers</strong>
          <small>Managed queues start local workers on demand. Configure --worker-binary on the online server.</small>
          {policy.queues.map(q=><div key={q.id} className="au-row">
            <span style={{overflowWrap:'anywhere'}}>{q.id}</span>
            {q.managed&&<StudioBadge>{q.mode==='lockstep'?'Checkpoint recovery':'New match on loss'}</StudioBadge>}
            <StudioBadge>{q.fleet?'Remote':q.external?'External':q.managed?'Managed':'Game hosted'}</StudioBadge>
            {!q.external&&!q.fleet&&<StudioButton size="sm" disabled={busy||edited} onClick={()=>void run(policy,q.id)}>
              {q.managed?'Use game host':'Enable pool'}
            </StudioButton>}
          </div>)}
          {policy.queues.filter(q=>q.mode==='lockstep'&&!q.managed&&!q.external).map(q=>
            <RemoteHosts key={q.id+':'+policy.revision} queue={q} rows={loads} disabled={busy||!!edited} save={nodes=>void run(policy,q.id,nodes)}/>)}
          {policy.queues.some(q=>q.managed&&q.mode==='lockstep')&&
            <small>Players resume from a recent agreed tick. Without a usable checkpoint they requeue.</small>}
          {edited&&<small>Save lobby edits or reload before changing hosting.</small>}
        </div>}
        {saved&&<StudioAlert tone="success">Saved. Fleet node edits reload automatically. Restart Online for other changes.</StudioAlert>}
      </>}
    </div>
  </StudioSection>;
}
