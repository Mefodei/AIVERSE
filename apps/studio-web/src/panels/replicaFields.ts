import type {PlaceNetworkStatus,PlaceSimulationProfile,StudioResult} from '../types';

export const fieldTypes=['int','float','bool','string','vec2','vec3','quat'] as const;
export type FieldType=typeof fieldTypes[number];
export const bindings:Record<string,FieldType>={
  'Transform.pos':'vec3','Transform.yaw':'float','Rotation':'quat',
  'LocalTransform.position':'vec3','LocalTransform.scale':'vec3','LocalTransform.rotation':'quat'
};
export type ReplicaField = {
  key:string; read:'server'|'owner'|'public'; write:'server'|'owner';
  visual?:'box'|'sphere'|'prefab'; radius?:number; priority?:number;
  prefab?:string; clip?:string; speed?:number; loop?:boolean; fade?:number;
  target?:string; owner?:string; prediction?:boolean; binding?:string; type?:FieldType;
  min:number; max:number; initial:number|number[]|boolean|string;
};

export function canShowVisual(row:ReplicaField) {
  return !!row.target && row.read==='public' &&
    (row.binding==='Transform.pos'||row.binding==='LocalTransform.position');
}

export function changeType(type:FieldType,binding?:string):Partial<ReplicaField>{
  const initial=type==='quat'?[0,0,0,1]:type==='vec3'?(binding==='LocalTransform.scale'?[1,1,1]:[0,0,0]):
    type==='vec2'?[0,0]:type==='string'?'':type==='bool'?false:0;
  const yaw=binding==='Transform.yaw';
  return {type,binding,initial,min:yaw?0:-100,max:yaw?0.99998:100};
}

export type ReplicaRpc = {
  name:string;target?:string;field:string;event:string;
  cooldownTicks?:number;burst?:number;
};
type ReplicaPart = {model?:string;sprite?:string;parent?:number;offset?:number[];scale?:number[];rotation?:number[]};
export type ReplicaPrefab = {id:string;parts:ReplicaPart[]};

export type PrefabDraft = {id:string;parts:string};
export function parsePrefabDrafts(drafts:PrefabDraft[]):ReplicaPrefab[]{
  return drafts.map(({id,parts})=>{
    try{return {id,parts:JSON.parse(parts)};}
    catch{throw Error('Invalid parts JSON for prefab '+(id||'(unnamed)'));}
  });
}

const animationKeys=['prefab','clip','speed','loop','fade'] as const;
const bytes=new TextEncoder();
const bounded=(value:unknown,min:number,max:number)=>typeof value==='number'&&min<=value&&value<=max;
const onlyKeys=(item:object,keys:readonly string[])=>item&&typeof item==='object'&&!Array.isArray(item)&&
  Object.keys(item).every(k=>keys.includes(k));

export function canPredict(row:ReplicaField,rpc:ReplicaRpc[]=[]){
  return !!row.target&&!!row.owner&&row.write==='owner'&&row.read!=='server'&&
    !rpc.some(call=>call.target===row.target&&call.field===row.key);
}

export function updateField(row:ReplicaField,delta:Partial<ReplicaField>){
  const next={...row,...delta};
  if(!canPredict(next))delete next.prediction;
  if(!canShowVisual(next))delete next.visual;
  if(!next.visual){
    delete next.radius;
    delete next.priority;
  }
  if(next.visual!=='prefab')for(const key of animationKeys)delete next[key];
  return next;
}

function validatePrefabs(prefabs:ReplicaPrefab[]){
  if(!Array.isArray(prefabs)||prefabs.length>64)throw Error('Use up to 64 prefabs.');
  const ids=new Set<string>();
  for(const prefab of prefabs){
    if(!onlyKeys(prefab,['id','parts'])||typeof prefab.id!=='string'||!/^[a-zA-Z0-9_-]{1,64}$/.test(prefab.id)||ids.has(prefab.id))
      throw Error('Each prefab needs a unique ID of 1–64 letters, digits, underscores or hyphens.');
    ids.add(prefab.id);
    if(!Array.isArray(prefab.parts)||!prefab.parts.length||prefab.parts.length>32)
      throw Error('Use 1–32 parts for prefab '+prefab.id);
    for(const [index,part] of prefab.parts.entries()){
      const where=' in '+prefab.id+' part '+index;
      if(!onlyKeys(part,['model','sprite','parent','offset','scale','rotation'])||
          Object.hasOwn(part,'model')===Object.hasOwn(part,'sprite'))
        throw Error('Specify exactly one model or sprite and only supported properties'+where);
      const path=part.model??part.sprite;
      if(typeof path!=='string'||!path.trim()||bytes.encode(path).length>240||path.split('/').some(s=>!s||s==='.')||
          path.includes('..')||/[\\:\x00-\x1f\x7f]/.test(path))
        throw Error('Use a content-relative asset path up to 240 bytes'+where);
      if(part.parent!==undefined&&(!Number.isInteger(part.parent)||part.parent<0||part.parent>=index))
        throw Error('Parent must reference an earlier part, starting at index 0'+where);
      for(const key of ['offset','scale','rotation'] as const){
        const vector=part[key];
        if(vector===undefined)continue;
        if(!Array.isArray(vector)||vector.length!==(key==='rotation'?4:3)||
            !vector.every(n=>key==='scale'?bounded(n,0.01,100):bounded(n,-1024,1024))||
            (key==='rotation'&&Math.hypot(...vector)<=1e-10))
          throw Error('Invalid '+key+where);
      }
    }
  }
  return ids;
}

// index -1 represents a new method with the default unlimited policy.
export function rpcFieldAvailable(rpc:ReplicaRpc[],target:string|undefined,field:string,index=-1){
  const limited=(rpc[index]?.cooldownTicks??0)>0;
  return !rpc.some((other,i)=>i!==index&&other.field===field&&(other.target??'')===(target??'')&&
    (limited||(other.cooldownTicks??0)>0));
}

function validateRpc(rpc:ReplicaRpc[],rows:ReplicaField[]){
  if(!Array.isArray(rpc)||rpc.length>32)throw Error('Use up to 32 RPCs.');
  const names=new Set<string>(),events=new Set<string>();
  const valid=(id:string)=>typeof id==='string'&&/^[A-Za-z_][A-Za-z0-9_]{0,47}$/.test(id);
  for(const item of rpc){
    if(!onlyKeys(item,['name','event','target','field','cooldownTicks','burst'])||!valid(item.name)||!valid(item.event)||
        names.has(item.name)||events.has(item.event))
      throw Error('Use unique RPC names and events with 1–48 ASCII letters, digits or underscores. Start with a letter or underscore.');
    names.add(item.name);
    events.add(item.event);
    if((item.target!==undefined&&typeof item.target!=='string')||
        !rows.some(r=>r.write==='owner'&&(r.target??'')===(item.target??'')&&r.key===item.field))
      throw Error('Choose an owner-writable field on the selected target for RPC '+item.name);
    const {cooldownTicks=0,burst=1}=item;
    if(!Number.isInteger(cooldownTicks)||!bounded(cooldownTicks,0,3600))
      throw Error('Use a whole cooldown from 0 to 3600 ticks for RPC '+item.name);
    if(!Number.isInteger(burst)||!bounded(burst,1,16)||(cooldownTicks===0&&burst!==1))
      throw Error('Use a burst of 1–16 calls, or 1 without a cooldown, for RPC '+item.name);
  }
  for(const [i,item] of rpc.entries()){
    if(!rpcFieldAvailable(rpc,item.target,item.field,i))
      throw Error('A rate-limited RPC needs exclusive access to '+(item.target||'player')+' / '+item.field);
  }
}

export function validateFields(rows:ReplicaField[],rpc:ReplicaRpc[]=[],prefabs:ReplicaPrefab[]=[]){
  const ids=validatePrefabs(prefabs);
  if(!Array.isArray(rows))throw Error('Expected a list of replication fields.');
  const visuals=new Set<string>();
  const groups=new Map<string,{owner:string;keys:Set<string>;members:Set<string>;public:number;ownerBytes:number;predicted:boolean}>();
  const maxBytes={int:11,float:16,bool:5,string:256,vec2:35,vec3:52,quat:69};
  for(const field of rows){
    if(!field||typeof field.key!=='string'||field.key.length>64||!/^[a-zA-Z0-9_]+\.[a-zA-Z0-9_]+$/.test(field.key))
      throw Error('Use Component.field with up to 64 letters, digits, underscores and one dot.');
    const {target,owner,binding,type='int',min,max,initial,key}=field;
    if((target!==undefined&&(typeof target!=='string'||!/^[a-zA-Z0-9_-]{1,64}$/.test(target)))||
       (owner!==undefined&&(!target||typeof owner!=='string'||bytes.encode(owner).length>64)))
      throw Error('Check entity name and owner ID on '+key);
    const group=groups.get(target??'')??{owner:owner??'',keys:new Set<string>(),members:new Set<string>(),public:2,ownerBytes:2,predicted:false};
    groups.set(target??'',group);
    if(group.owner!==(owner??''))throw Error('Use the same owner ID for every field of '+target);
    if(group.keys.has(key))throw Error('Duplicate field '+key);
    group.keys.add(key);
    if(group.keys.size>32)throw Error('Use up to 32 fields per entity.');
    if(Object.keys(field).some(k=>!['key','read','write','type','target','owner','prediction','binding','visual','radius','priority',...animationKeys,'min','max','initial'].includes(k))||
       !['owner','public','server'].includes(field.read)||!fieldTypes.includes(type)||
       !['owner','server'].includes(field.write)||(field.read==='server'&&field.write!=='server'))
      throw Error('Invalid permissions or properties on '+key);
    if(field.visual!==undefined){
      if(!target||!canShowVisual(field)||!['box','sphere','prefab'].includes(field.visual)||visuals.has(target)||min< -1024||max>1024)
        throw Error('Use one public visual position per entity with bounds inside −1024 to 1024.');
      const {radius=0,priority=1}=field;
      if(radius!==0&&!bounded(radius,0.1,1024))
        throw Error('Use radius 0 for everyone or 0.1–1024 world units on '+key);
      if(!bounded(priority,0.1,10))throw Error('Use priority 0.1–10 on '+key);
      visuals.add(target);
    }else if(field.radius!==undefined||field.priority!==undefined){
      throw Error('Radius and priority require a visual on '+key);
    }
    if(field.visual==='prefab'){
      const {prefab,clip,speed,loop,fade}=field;
      if(!prefab||!ids.has(prefab))throw Error('Choose an existing prefab for '+key);
      if((clip!==undefined&&(typeof clip!=='string'||bytes.encode(clip).length>64))||
          (speed!==undefined&&!bounded(speed,0,8))||(fade!==undefined&&!bounded(fade,0,5))||
          (loop!==undefined&&typeof loop!=='boolean'))
        throw Error('Check clip (64 bytes), speed (0–8), loop and fade (0–5 seconds) on '+key);
    }else if(animationKeys.some(k=>field[k]!==undefined)){
      throw Error('Animation settings require a prefab visual on '+key);
    }
    if(binding!==undefined){
      if(!target||!Object.hasOwn(bindings,binding)||bindings[binding]!==type||group.members.has(binding)||
         Math.max(Math.abs(min),Math.abs(max))>1e12||(binding==='Transform.yaw'&&(min<0||max>=1)))
        throw Error('Check target, unique binding, type and bounds on '+key);
      group.members.add(binding);
    }
    const inRange=(v:unknown)=>typeof v==='number'&&Number.isFinite(Math.fround(v))&&min<=v&&v<=max;
    if(!inRange(min)||!inRange(max))throw Error('Invalid bounds on '+key);
    if(type==='int'&&(![min,initial,max].every(n=>Number.isInteger(n))||min< -2147483648||max>2147483647||!inRange(initial)))
      throw Error('Use signed 32-bit integers with Min ≤ Initial ≤ Max on '+key);
    if(type==='float'&&!inRange(initial))throw Error('Invalid float on '+key);
    if(type==='bool'&&typeof initial!=='boolean')throw Error('Expected a boolean on '+key);
    if(type==='string'&&(typeof initial!=='string'||bytes.encode(JSON.stringify(initial)).length>256))
      throw Error('Use at most 256 encoded JSON bytes on '+key);
    if(type==='quat'||type==='vec2'||type==='vec3'){
      if(!Array.isArray(initial)||initial.length!==(type==='quat'?4:type==='vec3'?3:2)||
         !(type==='quat'?initial.every(v=>typeof v==='number'&&Number.isFinite(Math.fround(v)))&&Math.hypot(...initial)>1e-10:initial.every(inRange)))
        throw Error('Invalid vector or zero rotation on '+key);
    }
    if(field.read!=='server'){
      const channel=field.read==='public'?'public':'ownerBytes';
      group[channel]+=key.length+4+maxBytes[type];
      if(field.prediction){
        if(!group.predicted)group.ownerBytes+=40;
        group.predicted=true;
        const rule={type,min,max,binding:field.read==='public'?binding:undefined};
        group.ownerBytes+=key.length+bytes.encode(JSON.stringify(rule)).length+16+maxBytes[type];
      }
      if(group[channel]>4095||group.ownerBytes>4095)throw Error('Reliable field budget exceeded on '+key);
    }
  }
  validateRpc(rpc,rows);
  for(const field of rows){
    if(field.prediction!==undefined&&typeof field.prediction!=='boolean')
      throw Error('Prediction requires a boolean on '+field.key);
    if(field.prediction&&!canPredict(field,rpc))
      throw Error('Prediction requires a named entity, owner ID and owner write access without an RPC on '+field.key);
  }
}

export const networkFields=[
  {key:'snapshotRate',label:'Snapshots/s',min:1,max:120,defaultValue:20},
  {key:'bytesPerSecond',label:'Budget (B/s)',min:4096,max:10000000,defaultValue:48000},
  {key:'maxSnapshotBytes',label:'Snapshot (B)',min:512,max:120000,defaultValue:16000}
] as const;
export type SceneNetwork = Partial<Record<typeof networkFields[number]['key'],number>>;

export function validateNetwork(network:SceneNetwork){
  if(!onlyKeys(network,networkFields.map(field=>field.key)))
    throw Error('Expected a network object with snapshotRate, bytesPerSecond or maxSnapshotBytes.');
  for(const {key,min,max,label} of networkFields){
    const value=network[key];
    if(value!==undefined&&(!Number.isInteger(value)||!bounded(value,min,max)))
      throw Error(label+' must be a whole number from '+min+' to '+max+'.');
  }
}

// One-way link presets from engine/net/SimNet.cpp. Jitter adds to the base delay.
export const simulationProfiles=[
  {id:'off',label:'Off',hint:'No simulated delay or loss.'},
  {id:'lan',label:'LAN',hint:'1 ms delay, no loss.'},
  {id:'wifi',label:'Wi-Fi',hint:'20–30 ms delay, 1% loss.'},
  {id:'4g',label:'4G',hint:'40–70 ms delay, 3% loss, 1% burst chance (4 extra packets).'},
  {id:'3g',label:'3G',hint:'75–135 ms delay, 10% loss, 1% burst chance (6 extra packets).'},
  {id:'bad',label:'Poor link',hint:'75–115 ms delay, 20% loss, 1% burst chance (5 extra packets), 1% duplication.'}
] as const satisfies readonly {id:PlaceSimulationProfile;label:string;hint:string}[];

type Group=StudioResult['studio.placeGroup'];
export type SimulationRequest={generation:string;profile:PlaceSimulationProfile;pollsLeft:number;client?:1|2};

function currentSimulation(group:Group,client?:1|2){
  return client===undefined?group.network?.simulation:
    group.network?.clients?.find(link=>link.client===client)?.simulation;
}

export function simulationCommand(group:Group,profile:string,client?:1|2){
  const next=simulationProfiles.find(p=>p.id===profile);
  const current=currentSimulation(group,client);
  if(group.state!=='ready'||!current||!next||next.id===current.profile)return undefined;
  return {action:'simulate',generation:group.generation,profile:next.id,...(client===undefined?{}:{client})} as const;
}

// The command acknowledges a request. Only a later status confirms its effect.
// A reconnect can temporarily omit network statistics for this generation.
export function reconcileSimulation(request:SimulationRequest|undefined,status:Group){
  if(!request||request.generation!==status.generation||status.state==='stopping'||
      status.state==='idle'||status.state==='failed'||currentSimulation(status,request.client)?.profile===request.profile)
    return undefined;
  if(status.state!=='ready'||(!status.network?.simulation&&!status.network?.clients)||!request.pollsLeft)return request;
  return {...request,pollsLeft:request.pollsLeft-1};
}

export function simulationSummary(sim:PlaceNetworkStatus['simulation']){
  if(!sim)return undefined;
  const preset=simulationProfiles.find(p=>p.id===sim.profile);
  if(!preset)return undefined;
  return {preset,counts:sim.sent+' attempted · '+sim.dropped+' dropped · '+sim.delivered+' delivered · '+sim.duplicated+' duplicated'};
}

// Counters reset on reconnect. Only the configured budget is a byte rate.
export function networkSummary(status:PlaceNetworkStatus){
  return {
    timing:status.tickMs.toFixed(2)+' ms/tick',
    server:'Server tick '+status.tick+' · '+status.rpcRateLimited+' RPCs rate-limited',
    peers:status.peers.map(p=>({
      slot:p.slot,
      current:p.relevant+' visible · '+p.bytesPerSecond+' B/s budget',
      totals:p.snapshots+' snapshots ('+p.snapshotBytes+' B) · '+p.reliableBytes+' B reliable · '+p.starved+' deferred updates'
    }))
  };
}

export const physicsFields=[
  {key:'bodyPredictionRadius',label:'Prediction radius (m)',max:25},
  {key:'lagCompensationMs',label:'Push compensation (ms)',max:250}
] as const;
export type ScenePhysics=Record<typeof physicsFields[number]['key'],number>;

function validatePhysics(settings:ScenePhysics){
  for(const {key,label,max} of physicsFields){
    if(!Number.isInteger(settings[key])||!bounded(settings[key],0,max))
      throw Error(label+' must be a whole number from 0 to '+max+'.');
  }
}

// Scan one level of an already parsed object. Only patch the selected property
// so large IDs, nested data and formatting elsewhere in place survive editing.
function member(text:string,key:string){
  let depth=0,start=-1;
  let found:{start:number;end:number}|undefined;
  for(const hit of text.matchAll(/"(?:\\.|[^"\\])*"|[{}\[\],]/g)){
    const token=hit[0];
    if(depth===1&&start>=0&&(token===','||token==='}')){
      found={start,end:start+text.slice(start,hit.index).trimEnd().length};
      start=-1;
    }
    if(token[0]==='"'){
      if(depth!==1||JSON.parse(token)!==key)continue;
      const after=hit.index+token.length;
      const colon=/^\s*:\s*/.exec(text.slice(after));
      if(!colon)continue;
      if(found)throw Error('Duplicate '+key+' property.');
      start=after+colon[0].length;
    }else if(token==='{'||token==='[')depth++;
    else if(token==='}'||token===']')depth--;
  }
  return found;
}

function patchMember(text:string,key:string,change:(old:string)=>string){
  const span=member(text,key);
  if(span)return text.slice(0,span.start)+change(text.slice(span.start,span.end))+text.slice(span.end);
  const brace=text.indexOf('{')+1;
  return text.slice(0,brace)+JSON.stringify(key)+':'+change('{}')+(/^\s*}/.test(text.slice(brace))?'':',')+text.slice(brace);
}

export type WorldStream={
  target:string;
  fracture?:true;
  deformation?:'sprite'|'mesh';
  plant?:{speciesId:number;key:string};
};

function validateWorld(streams:WorldStream[],rows:ReplicaField[]){
  if(!Array.isArray(streams)||streams.length>64)throw Error('Use up to 64 world state targets.');
  const available=new Set(rows.map(r=>r.target).filter(Boolean));
  for(const entry of streams){
    if(!onlyKeys(entry,['target','fracture','deformation','plant'])||!entry.target||!available.delete(entry.target))
      throw Error('World state requires a unique named replication target.');
    const {target,fracture,deformation,plant}=entry;
    if((fracture!==undefined&&fracture!==true)||
       (deformation!==undefined&&deformation!=='sprite'&&deformation!=='mesh')||
       (!fracture&&!deformation&&!plant))throw Error('Invalid world state channels on '+target);
    if(plant!==undefined&&(!onlyKeys(plant,['speciesId','key'])||
       !Number.isInteger(plant.speciesId)||!bounded(plant.speciesId,1,4294967295)||
       typeof plant.key!=='string'||!/^[1-9][0-9]{0,19}$/.test(plant.key)||BigInt(plant.key)>18446744073709551615n))
      throw Error('Use a positive 32-bit species ID and a positive 64-bit decimal plant key on '+target);
  }
}

// Locate only owned top-level sections. Re-encoding the scene would round
// large IDs, and editing one section should leave other sections untouched.
export function sceneFields(text:string){
  const scene=JSON.parse(text);
  if(!Array.isArray(scene?.bodies))throw Error('Choose a Place scene with a bodies array.');
  const rows:ReplicaField[]=Object.hasOwn(scene,'replication')?scene.replication:[];
  const rpc:ReplicaRpc[]=Object.hasOwn(scene,'rpc')?scene.rpc:[];
  const prefabs:ReplicaPrefab[]=Object.hasOwn(scene,'prefabs')?scene.prefabs:[];
  const network:SceneNetwork=Object.hasOwn(scene,'network')?scene.network:{};
  const onlyObject=(v:unknown)=>typeof v==='object'&&!Array.isArray(v);
  const place=scene.place;
  if((place!=null&&!onlyObject(place))||(place?.push!=null&&!onlyObject(place.push)))
    throw Error('Expected objects for place and push.');
  const physics:ScenePhysics={
    bodyPredictionRadius:place?.bodyPredictionRadius===undefined?0:place.bodyPredictionRadius,
    lagCompensationMs:place?.push?.lagCompensationMs===undefined?0:place.push.lagCompensationMs
  };
  validatePhysics(physics);
  const previous={...physics};
  validateNetwork(network);
  validateFields(rows,rpc,prefabs);
  const streams:WorldStream[]=Object.hasOwn(scene,'worldReplication')?scene.worldReplication:[];
  validateWorld(streams,rows);
  const original={worldReplication:JSON.stringify(streams),replication:JSON.stringify(rows),rpc:JSON.stringify(rpc),prefabs:JSON.stringify(prefabs),network:JSON.stringify(network)};
  const spans=new Map<string,{start:number;end:number}>();
  let depth=0,pending='',start=0;
  for(const hit of text.matchAll(/"(?:\\.|[^"\\])*"|[{}\[\]]/g)){
    const token=hit[0];
    if(token[0]==='"'){
      if(depth===1&&/^\s*:/.test(text.slice(hit.index+token.length))){
        const key=JSON.parse(token);
        if(Object.hasOwn(original,key)){
          if(pending||spans.has(key))throw Error('Duplicate '+key+' section.');
          pending=key;
        }
      }
    }else if(token==='['||token==='{'){
      if(depth===1&&pending)start=hit.index;
      depth++;
    }else if(--depth===1&&pending){
      spans.set(pending,{start,end:hit.index+1});
      pending='';
    }
  }
  return {rows,rpc,prefabs,network,physics,streams,replace(next:ReplicaField[],calls=rpc,assets=prefabs,settings=network,physical=physics,world=streams){
    validatePhysics(physical);
    validateNetwork(settings);
    validateFields(next,calls,assets);
    validateWorld(world,next);
    const edits:{start:number;end:number;value:string}[]=[];
    const added:string[]=[];
    const sections={worldReplication:world,replication:next,rpc:calls,prefabs:assets,network:settings};
    for(const key of ['replication','rpc','prefabs','network','worldReplication'] as const){
      if(JSON.stringify(sections[key])===original[key])continue;
      const value=JSON.stringify(sections[key],null,2).replaceAll('\n','\n  ');
      const span=spans.get(key);
      if(span)edits.push({...span,value});
      else added.push('\n  "'+key+'": '+value+',');
    }
    let result=text;
    for(const {start,end,value} of edits.sort((a,b)=>b.start-a.start))
      result=result.slice(0,start)+value+result.slice(end);
    const brace=text.indexOf('{')+1;
    result=result.slice(0,brace)+added.join('')+result.slice(brace);
    const radius=physical.bodyPredictionRadius!==previous.bodyPredictionRadius;
    const lag=physical.lagCompensationMs!==previous.lagCompensationMs;
    if(!radius&&!lag)return result;
    return patchMember(result,'place',block=>{
      if(block==='null')block='{}';
      if(radius)block=patchMember(block,'bodyPredictionRadius',()=>String(physical.bodyPredictionRadius));
      if(lag)block=patchMember(block,'push',push=>patchMember(push==='null'?'{}':push,'lagCompensationMs',()=>String(physical.lagCompensationMs)));
      return block;
    });
  }};
}
