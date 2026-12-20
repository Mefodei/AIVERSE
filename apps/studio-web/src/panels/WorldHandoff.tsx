import {useEffect,useState} from 'react';
import {StudioAlert,StudioBadge,StudioButton,StudioSection,StudioField, StudioInput, StudioSelect} from '../ui';
import type {StudioWorldOps,StudioWorldStatus} from '../types';

type PoolOp = Extract<keyof StudioWorldOps,`world_save_pool_${string}`>;
type Call = <K extends PoolOp>(project:string,op:K,params:StudioWorldOps[K]['params'])=>Promise<StudioWorldOps[K]['result']>;
export function AuthorityMonitor({project,call,handoff,disabled}:{project:string;call:Call;handoff?:StudioWorldStatus['handoff'];disabled:boolean}){
  const [status,setStatus]=useState<StudioWorldOps['world_save_pool_status']['result']>();
  const [pending,setPending]=useState(false);
  const [error,setError]=useState('');
  const [offline,setOffline]=useState(false);
  const [revision,refresh]=useState(0);
  useEffect(()=>{
    let live=true;
    let timer:ReturnType<typeof setTimeout>;
    async function read(){
      try{
        const result=await call(project,'world_save_pool_status',{});
        if(live){setStatus(result);setOffline(false);}
      }catch{if(live)setOffline(true);}
      if(live)timer=setTimeout(read,1500);
    }
    void read();
    return ()=>{live=false;clearTimeout(timer);};
  },[project,call,revision]);
  async function act(work:()=>Promise<unknown>){
    setPending(true);setError('');
    try{await work();}
    catch(e){setError(e instanceof Error?e.message:String(e));}
    finally{refresh(n=>n+1);setPending(false);}
  }
  const pools=status?.pools.filter(p=>!p.done)??[];
  const managed=pools.some(p=>p.world===handoff?.worldId);
  return <StudioSection title="Local authority pool">
    <small>Loopback only · Up to four worlds · Workers exit with this host</small>
    {offline&&<StudioAlert>Monitor unavailable. Worker data may be stale.</StudioAlert>}
    {error&&<StudioAlert>{error}</StudioAlert>}
    {status&&!status.available&&<small>Server worker unavailable in this build.</small>}
    {pools.map(p=><div key={p.id} className="au-stack">
      <strong style={{overflowWrap:'anywhere'}}>{p.world}</strong>
      {p.workers.map(w=><div key={w.port} className="au-stack" style={{borderLeft:'2px solid currentColor',paddingLeft:10}}>
        <div className="world-persistence-actions">
          <StudioBadge tone={w.state==='active'?'success':w.state==='failed'?'danger':'neutral'}>{w.state}</StudioBadge>
          <strong>UDP {w.port}</strong>
          <span>{w.pid?'PID '+w.pid:'No process'}</span>
        </div>
        <small>{w.state==='active'?'Finalized tick '+w.tick+' · ':''}Starts {w.starts}{w.reason?' · Last stop '+w.reason:''}</small>
        <StudioButton disabled={pending||offline||p.stopping||w.state==='stopping'} onClick={()=>void act(()=>call(project,'world_save_pool_restart',{id:p.id,port:w.port}))}>Restart {w.port}</StudioButton>
      </div>)}
      {p.workers.some(w=>w.state==='active')&&<code style={{overflowWrap:'anywhere'}}>{'AiverseGame --project "$PROJECT" --connect udp://127.0.0.1:'+
        p.workers.find(w=>w.state==='active')?.port+' --standby udp://127.0.0.1:'+
        p.workers.find(w=>w.state!=='active')?.port+' --world-id '+p.world+' --failover-ms 3000'}</code>}
      <StudioButton disabled={pending||offline||p.stopping} onClick={()=>void act(()=>call(project,'world_save_pool_stop',{id:p.id}))}>{p.stopping?'Stopping…':'Stop pair'}</StudioButton>
    </div>)}
    {!handoff&&pools.length===0&&<small>Inspect a saved world to configure a server pair.</small>}
    {handoff&&!managed&&<WorldHandoff key={handoff.worldId+':'+handoff.minimumTick} handoff={handoff}
      blocked={pending||offline||disabled||pools.length>=4}
      start={status?.available?(primary,standby)=>void act(()=>call(project,'world_save_pool_start',{
        world:handoff.worldId,seed:handoff.seed,minimumTick:handoff.minimumTick,primary,standby
      })):undefined}/>}
  </StudioSection>;
}

export function WorldHandoff({handoff,blocked,start}:{handoff:NonNullable<StudioWorldStatus['handoff']>;blocked?:boolean;start?:(a:number,b:number)=>void}) {
  const {worldId,seed,minimumTick}=handoff;
  const [cut,setCut]=useState(String(minimumTick+600));
  const [seconds,setSeconds]=useState('120');
  const [mode,setMode]=useState('crash');
  const [primary,setPrimary]=useState('27100');
  const [backup,setBackup]=useState('27200');
  const [silence,setSilence]=useState('3000');
  const planned=mode==='planned';
  const port=(s:string)=>/^\d{1,5}$/.test(s)&&Number(s)>0&&Number(s)<65535;
  const validBackup=port(backup)&&Math.abs(Number(primary)-Number(backup))>1;
  const validSilence=/^\d{1,5}$/.test(silence)&&Number(silence)>=500&&Number(silence)<=60000;
  const validTick=/^[0-9]+$/.test(cut)&&Number(cut)>minimumTick&&Number(cut)<=4294967295;
  const validWait=/^[0-9]+$/.test(seconds)&&Number(seconds)>0&&Number(seconds)<=86400;
  if(!/^[a-f0-9]{32}$/.test(worldId)||!/^\d{1,20}$/.test(seed)||!Number.isInteger(minimumTick))return null;
  const base='aiverse_actor_server --loopback --project "$PROJECT" --world-dir "$SHARED_WORLD" --world-id '+worldId+' --world-seed '+seed;
  return <div className="au-stack">
    <strong>Authority handoff</strong>
    <small>Use the same project and shared world directory on both hosts. Storage must enforce exclusive locks across hosts.</small>
    <StudioField label="Standby mode" htmlFor="wp-mode">
      <StudioSelect id="wp-mode" value={mode} onChange={e=>setMode(e.target.value)}>
        <option value="planned">Transfer at tick</option>
        <option value="crash">Recover on owner loss</option>
      </StudioSelect>
    </StudioField>
    {planned&&<StudioField label="Transfer at tick" htmlFor="wp-cut" error={validTick?undefined:'Choose a future tick after '+minimumTick}>
      <StudioInput id="wp-cut" value={cut} onChange={e=>setCut(e.target.value)}/>
    </StudioField>}
    <StudioField label="Owner UDP port" htmlFor="wp-primary" error={port(primary)?undefined:'Choose 1 to 65534'}>
      <StudioInput id="wp-primary" value={primary} onChange={e=>setPrimary(e.target.value)}/>
    </StudioField>
    <StudioField label="Standby UDP port" htmlFor="wp-backup" error={validBackup?undefined:'Use a separate port pair between 1 and 65535'}>
      <StudioInput id="wp-backup" value={backup} onChange={e=>setBackup(e.target.value)}/>
    </StudioField>
    <StudioField label="Manual client timeout (ms)" htmlFor="wp-silence" error={validSilence?undefined:'Choose 500 to 60000 ms'}>
      <StudioInput id="wp-silence" value={silence} onChange={e=>setSilence(e.target.value)}/>
    </StudioField>
    {!planned&&start&&<>
      <StudioButton variant="primary" disabled={blocked||!port(primary)||!validBackup||Number(primary)<1024||Number(backup)<1024}
        onClick={()=>start(Number(primary),Number(backup))}>Start managed pair</StudioButton>
      <small>Managed workers require ports above 1023. Studio renews the reserve automatically. The wait below applies to manual commands.</small>
    </>}
    <StudioField label="Standby timeout (seconds)" htmlFor="wp-wait" error={validWait?undefined:'Choose 1 to 86400 seconds'}>
      <StudioInput id="wp-wait" value={seconds} onChange={e=>setSeconds(e.target.value)}/>
    </StudioField>
    {(!planned||validTick)&&validWait&&validBackup&&port(primary)&&validSilence&&<>
      <small>Start the owner first. Wait for its listener before starting the standby.</small>
      <strong>Owner</strong>
      <code style={{overflowWrap:'anywhere'}}>{base+' --port '+primary+' --world-min-tick '+minimumTick+(planned?' --world-handoff-tick '+cut:' --world-checkpoint-ticks 300')}</code>
      <strong>Standby</strong>
      <code style={{overflowWrap:'anywhere'}}>{base+' --port '+backup+' --world-standby-seconds '+seconds+' --world-min-tick '+(planned?cut:minimumTick)}</code>
      <strong>Game client</strong>
      <code style={{overflowWrap:'anywhere'}}>{'AiverseGame --project "$PROJECT" --connect udp://127.0.0.1:'+primary+
        ' --standby udp://127.0.0.1:'+backup+' --world-id '+worldId+' --failover-ms '+silence}</code>
      <small>Local single-player connection test. Start all three commands manually. The standby exits when its wait expires. Use authenticated seats for multiple players.</small>
    </>}
  </div>;
}
