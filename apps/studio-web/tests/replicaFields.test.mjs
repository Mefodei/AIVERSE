import {test} from 'node:test';
import assert from 'node:assert/strict';
import {reconcileSimulation,simulationCommand,simulationProfiles,simulationSummary} from '../src/panels/replicaFields.ts';
import {networkFields,networkSummary,validateNetwork,parsePrefabDrafts,rpcFieldAvailable,sceneFields,updateField,validateFields,changeType,fieldTypes,bindings} from '../src/panels/replicaFields.ts';

const row={key:'Bag.slot',read:'owner',write:'owner',min:0,max:5,initial:2};
test('Place editing preserves unrelated JSON bytes and nested sections',()=>{
  const text='{"bodies":[],"id":9007199254740993,"extra":{"replication":[]},"s":"[} \\""}';
  const saved=sceneFields(text).replace([row]);
  assert.ok(saved.endsWith(text.slice(1)));
  assert.deepEqual(sceneFields(saved).rows,[row]);
  const again=sceneFields(saved).replace([]);
  assert.ok(again.endsWith(text.slice(1)));
  assert.deepEqual(sceneFields(again).rows,[]);
  assert.throws(()=>sceneFields('{"bodies":[],"replication":[],"replication":[]}'));
});
test('Place policy rejects unknown keys, unsafe owner writes and invalid ranges',()=>{
  for(const delta of [{read:'server'},{read:'all'},{key:'../../x'},{initial:6},{initial:1.5},
      {max:2147483648},{extra:1},{min:4},{key:'x'.repeat(65)+'.a'}])
    assert.throws(()=>validateFields([{...row,...delta}]));
  assert.throws(()=>validateFields([row,row]));
  assert.throws(()=>validateFields(Array.from({length:33},(_,i)=>({...row,key:'Bag.f'+i}))));
});

test('typed fields round trip without mixing entity scopes',()=>{
  const rows=fieldTypes.map(type=>({...row,key:'Bag.'+type,...changeType(type)}));
  const bound=Object.entries(bindings).map(([name,type],i)=>({...row,target:'gate',owner:'studio-1',
    key:'Pose.f'+i,...changeType(type,name)}));
  const src=sceneFields('{"bodies":[]}').replace([...rows,...bound]);
  const saved=sceneFields(src).rows;
  assert.equal(saved.length,13);
  assert.deepEqual(saved.find(r=>r.type==='quat').initial,[0,0,0,1]);
  assert.equal(saved.at(-1).binding,'LocalTransform.rotation');
  validateFields([row,{...row,target:'other'}]);
});
test('native fields reject aliases, type confusion and invalid vectors',()=>{
  const r={...row,target:'gate',...changeType('vec3','Transform.pos')};
  for(const delta of [{binding:'Owner.player'},{target:undefined},{initial:[0,1]},{type:'float'},
    {initial:[0,0,Infinity]},{target:'../test'},{initial:[0,0,101]}])
    assert.throws(()=>validateFields([{...r,...delta}]));
  assert.throws(()=>validateFields([r,{...r,key:'Pose.other'}]));
  assert.throws(()=>validateFields([r,{...r,binding:undefined,key:'Pose.other',owner:'another'}]));
  assert.throws(()=>validateFields([{...row,type:'quat',initial:[0,0,0,0]}]));
  assert.throws(()=>validateFields([{...row,type:'string',initial:'ы'.repeat(128)}]));
  assert.throws(()=>validateFields(Array.from({length:18},(_,i)=>({...row,key:'K.x'+i,type:'string',initial:''}))));
});

test('visuals require one public native position and survive save and reopen',()=>{
  const pose={...row,...changeType('vec3','LocalTransform.position'),read:'public',target:'gate',visual:'box'};
  for(const visual of ['box','sphere']){
    const text=sceneFields('{"bodies":[]}').replace([{...pose,visual}]);
    assert.deepEqual(sceneFields(text).rows,[{...pose,visual}]);
  }
  for(const delta of [{visual:'other'},{read:'owner'},{read:'server',write:'server'},
    {binding:'LocalTransform.scale'},{binding:undefined},{max:1025},{min:-1025}])
    assert.throws(()=>validateFields([{...pose,...delta}]));
  assert.throws(()=>validateFields([pose,{...pose,key:'Gate.second',binding:'Transform.pos'}]));
  validateFields([pose,{...pose,target:'other'}]);
});

const part={model:'models/a.glb'};
const sprite={sprite:'icons/name.png',parent:0,offset:[0,1,0],scale:[1,1,1],rotation:[0,0,0,1]};
const asset={id:'crate',parts:[part,sprite]};
const pose={...row,...changeType('vec3','Transform.pos'),target:'crate',read:'public',
  visual:'prefab',prefab:'crate',clip:'Run',loop:false,speed:0,fade:0.15};
const call={name:'setPower',target:'crate',field:pose.key,event:'powerChanged'};

test('RPC and prefab sections edit independently without rewriting unrelated bytes',()=>{
  const text='{"bodies":[],"id":9007199254740993,"other":{"rpc":[],"prefabs":[]},"text":"[} \\""}';
  const saved=sceneFields(text).replace([pose],[call],[asset]);
  assert.ok(saved.endsWith(text.slice(1)));
  const scene=sceneFields(saved);
  assert.deepEqual(scene.rows,[pose]);
  assert.deepEqual(scene.rpc,[call]);
  assert.deepEqual(scene.prefabs,[asset]);
  assert.equal(scene.replace([pose],[call],[asset]),saved);
  const compact='{"bodies":[],"prefabs":'+JSON.stringify([asset])+',"replication":'+JSON.stringify([pose])+',"rpc":'+JSON.stringify([call])+'}';
  const edit=sceneFields(compact).replace([pose],[{...call,event:'changed'}]);
  assert.ok(edit.startsWith(compact.split('"rpc":')[0]));
  const cleared=sceneFields(edit).replace([],[],[]);
  assert.deepEqual(JSON.parse(cleared),{bodies:[],prefabs:[],replication:[],rpc:[]});
  for(const key of ['rpc','prefabs']){
    assert.throws(()=>sceneFields('{"bodies":[],"'+key+'":[],"'+key+'":[]}'));
    assert.throws(()=>sceneFields(JSON.stringify({bodies:[],[key]:null})));
  }
  assert.throws(()=>sceneFields('{"bodies":[],"r\\u0070c":[],"rpc":[]}'));
});

test('RPC signatures resolve owner writes within the correct entity or player',()=>{
  const player={...call,target:undefined};
  validateFields([row],[player]);
  validateFields([row],[{...player,target:''}]);
  validateFields([row],[{...player,name:'_'.repeat(48),event:'a'.repeat(48)}]);
  for(const delta of [{name:''},{name:'1first'},{event:'bad-name'},{event:'я'},{name:'a'.repeat(49)},
    {field:'Bag.other'},{target:null},{target:'missing'},{method:'post'}])
    assert.throws(()=>validateFields([row],[{...player,...delta}]));
  for(const delta of [{event:'different'},{name:'other'}])
    assert.throws(()=>validateFields([row],[player,{...player,...delta}]));
  assert.throws(()=>validateFields([row,{...row,write:'server',target:'crate'}],[call]));
  const many=Array.from({length:33},(_,i)=>({...player,name:'n'+i,event:'e'+i}));
  validateFields([row],many.slice(1));
  assert.throws(()=>validateFields([row],many));
});

test('prefab visuals require the referenced prefab and bounded animation options',()=>{
  const basic={...row,...changeType('vec3','LocalTransform.position'),read:'public',target:'crate',visual:'prefab',prefab:'crate'};
  const text=sceneFields('{"bodies":[]}').replace([basic],[],[asset]);
  assert.deepEqual(sceneFields(text).rows,[basic]);
  validateFields([{...pose,speed:8,fade:5,clip:'ы'.repeat(32)}],[],[asset]);
  for(const delta of [{visual:'box'},{visual:undefined},{read:'owner'},{prefab:'other'},{prefab:undefined},
    {clip:'ы'.repeat(33)},{clip:null},{loop:0},{speed:8.1},{speed:null},{fade:5.1},{fade:-1}])
    assert.throws(()=>validateFields([{...pose,...delta}],[],[asset]));
  assert.throws(()=>sceneFields(text).replace([basic],[],[]));
  for(const delta of [{read:'owner'},{visual:'sphere'},{binding:undefined}]){
    const changed=updateField(pose,delta);
    for(const key of ['prefab','speed','clip','fade','loop'])assert.ok(!(key in changed));
    validateFields([changed]);
  }
});

test('prefab drafts check content paths, earlier parents, vectors and collection bounds',()=>{
  assert.deepEqual(parsePrefabDrafts([{id:'crate',parts:JSON.stringify(asset.parts)}]),[asset]);
  assert.throws(()=>parsePrefabDrafts([{id:'crate',parts:'['}]));
  const check=parts=>validateFields([],[],[{...asset,parts}]);
  check([part,{...sprite,offset:[-1024,0,1024],scale:[0.01,1,100]}]);
  check(Array(32).fill({model:'ы'.repeat(120)}));
  for(const path of ['','/abs','a/../b','a//b','./b','a/.','foo/','a\\b','C:/b','a\0b','ы'.repeat(121)])
    assert.throws(()=>check([{model:path}]));
  for(const parts of [[],[{}],[null],[sprite],[{...part,sprite:'b'}],Array(33).fill(part)])
    assert.throws(()=>check(parts));
  for(const delta of [{parent:1},{parent:-1},{parent:0.5},{extra:1},{offset:[0,1]},{offset:[0,1,1025]},
    {rotation:[0,0,0,0]},{rotation:[0,0,1]},{scale:[0,1,1]},{scale:[1,1,101]}])
    assert.throws(()=>check([part,{...sprite,...delta}]));
  for(const id of ['','*','x'.repeat(65)])assert.throws(()=>validateFields([],[],[{...asset,id}]));
  assert.throws(()=>validateFields([],[],[asset,asset]));
  const many=Array.from({length:65},(_,i)=>({...asset,id:'a'+i}));
  validateFields([],[],many.slice(1));
  assert.throws(()=>validateFields([],[],many));
});

test('visual delivery options survive shape changes and clear when the visual goes away',()=>{
  const visible={...pose,radius:12.5,priority:3};
  for(const visual of ['box','sphere','prefab']){
    const next=updateField(visible,{visual});
    validateFields([next],[],[asset]);
    assert.equal(next.radius,12.5);
    assert.equal(next.priority,3);
    if(visual!=='prefab')assert.ok(!('clip' in next));
  }
  for(const delta of [{visual:undefined},{read:'owner'},{binding:undefined}]){
    const changed=updateField(visible,delta);
    assert.equal(changed.visual,undefined);
    assert.ok(!('radius' in changed)&&!('priority' in changed));
    validateFields([changed]);
  }
  for(const delta of [{radius:0},{priority:1}])assert.throws(()=>validateFields([{...row,...delta}]));
  for(const delta of [{radius:0},{radius:0.1,priority:0.1},{radius:1024,priority:10}])
    validateFields([{...pose,...delta}],[],[asset]);
  for(const delta of [{radius:0.01},{radius:-1},{radius:1025},{radius:null},{radius:'0'},{radius:NaN},
    {priority:0},{priority:0.09},{priority:10.01},{priority:Infinity},{priority:false},{priority:null}])
    assert.throws(()=>validateFields([{...pose,...delta}],[],[asset]));
});

test('RPC cooldown requires whole ticks, compatible burst and exclusive target field',()=>{
  const player={...call,target:undefined};
  const alias={...player,name:'alias',event:'aliasChanged',target:''};
  const limited={...player,cooldownTicks:1,burst:16};
  for(const delta of [{cooldownTicks:3600},{cooldownTicks:0,burst:1},{burst:1},{cooldownTicks:1,burst:16}])
    validateFields([row],[{...player,...delta}]);
  for(const delta of [{cooldownTicks:3601},{cooldownTicks:-1},{cooldownTicks:1.5},{cooldownTicks:'1'},{cooldownTicks:null},
    {burst:2},{cooldownTicks:0,burst:2},{burst:null},{cooldownTicks:1,burst:0},{cooldownTicks:2,burst:17},
    {cooldownTicks:1,burst:1.5},{cooldownTicks:1,burst:'1'}])
    assert.throws(()=>validateFields([row],[{...player,...delta}]));
  validateFields([row],[player,alias]);
  assert.equal(rpcFieldAvailable([limited],'',limited.field),false);
  assert.equal(rpcFieldAvailable([limited],undefined,limited.field,0),true);
  assert.equal(rpcFieldAvailable([player],undefined,player.field),true);
  assert.equal(rpcFieldAvailable([limited],'other',limited.field),true);
  assert.equal(rpcFieldAvailable([limited],undefined,'Bag.second'),true);
  assert.equal(rpcFieldAvailable([limited,alias],undefined,limited.field,0),false);
  for(const calls of [[limited,alias],[alias,limited],[limited,{...alias,cooldownTicks:2}]])
    assert.throws(()=>validateFields([row],calls),/exclusive/);
  validateFields([row,{...row,target:'crate'}],[limited,{...alias,target:'crate',cooldownTicks:1}]);
  validateFields([row,{...row,key:'Bag.second'}],[limited,{...alias,field:'Bag.second'}]);
});

test('replication limits preserve missing defaults, explicit zeroes and untouched source bytes',()=>{
  const original=sceneFields('{"bodies":[],"id":9007199254740993,"other":{"rpc":[]}}').replace([pose],[call],[asset]);
  const scene=sceneFields(original);
  assert.equal(scene.replace(scene.rows,scene.rpc,scene.prefabs),original);
  for(const [radius,priority,cooldownTicks,burst] of [[0,1,0,1],[0.1,10,3600,16]]){
    const rows=[{...pose,radius,priority}],calls=[{...call,cooldownTicks,burst}];
    const saved=scene.replace(rows,calls);
    assert.equal(saved.slice(saved.indexOf('"prefabs"')),original.slice(original.indexOf('"prefabs"')));
    assert.ok(saved.includes('9007199254740993'));
    const loaded=sceneFields(saved);
    assert.deepEqual(loaded.rows,rows);
    assert.deepEqual(loaded.rpc,calls);
    assert.equal(loaded.replace([pose],[call]),original);
  }
});

test('scene network settings are optional and only patch the root object',()=>{
  const text='{"bodies":[],"id":9007199254740993,"other":{"network":{"v":"}["}},"rpc":[],"replication" : [ ]}';
  const base=sceneFields(text);
  assert.deepEqual(base.network,{});
  assert.equal(base.replace([],[],[],{snapshotRate:undefined}),text);
  const network={snapshotRate:30,bytesPerSecond:64000,maxSnapshotBytes:8192};
  const first=base.replace([],[],[],network);
  assert.ok(first.endsWith(text.slice(1)));
  const loaded=sceneFields(first);
  assert.deepEqual(loaded.network,network);
  assert.equal(loaded.replace([]),first);
  const changed=loaded.replace([],[],[],{snapshotRate:1});
  assert.ok(changed.endsWith(text.slice(1)));
  assert.deepEqual(sceneFields(changed).network,{snapshotRate:1});
  assert.deepEqual(sceneFields(sceneFields(changed).replace([],[],[],{})).network,{});
  const compact='{"bodies":[],"net\\u0077ork": { "bytesPerSecond": 48000 },"id":9007199254740993}';
  assert.ok(sceneFields(compact).replace([row]).endsWith(compact.slice(1)));
  const together=sceneFields(compact).replace([pose],[call],[asset],network);
  const roundtrip=sceneFields(together);
  assert.deepEqual(roundtrip.network,network);
  assert.deepEqual(roundtrip.rows,[pose]);
  assert.deepEqual(roundtrip.prefabs,[asset]);
  assert.deepEqual(roundtrip.rpc,[call]);
  assert.ok(together.includes('"id":9007199254740993'));
  assert.throws(()=>sceneFields('{"bodies":[],"network":{},"net\\u0077ork":{}}'),/Duplicate/);
});

test('snapshot budgets require known integer fields within server bounds',()=>{
  const fields={snapshotRate:[1,120,20],bytesPerSecond:[4096,10000000,48000],maxSnapshotBytes:[512,120000,16000]};
  assert.deepEqual(Object.fromEntries(networkFields.map(f=>[f.key,[f.min,f.max,f.defaultValue]])),fields);
  const base=sceneFields('{"bodies":[]}');
  for(const settings of [null,[],true,42,'', {unknown:1}]){
    assert.throws(()=>sceneFields(JSON.stringify({bodies:[],network:settings})));
    assert.throws(()=>base.replace([],[],[],settings));
  }
  for(const [key,[min,max]] of Object.entries(fields)){
    for(const value of [min,max])validateNetwork({[key]:value});
    for(const value of [min-1,max+1,min+0.1,null,String(min),true,NaN,Infinity])
      assert.throws(()=>base.replace([],[],[],{[key]:value}));
  }
});

test('Place status reports live slots and session counters separately from byte budgets',()=>{
  const peer={slot:1,snapshots:44,snapshotBytes:60010,reliableBytes:503,starved:4,relevant:9,bytesPerSecond:48000};
  const status={tick:5931,tickMs:0.342,rpcRateLimited:3,peers:[peer,{...peer,slot:2,snapshots:77}]};
  const view=networkSummary(status);
  assert.equal(view.timing,'0.34 ms/tick');
  assert.equal(view.server,'Server tick 5931 · 3 RPCs rate-limited');
  assert.deepEqual(view.peers[0],{slot:1,current:'9 visible · 48000 B/s budget',
    totals:'44 snapshots (60010 B) · 503 B reliable · 4 deferred updates'});
  assert.match(view.peers[1].totals,/^77 snapshots/);
  const reconnect=networkSummary({...status,peers:[{...peer,slot:255,snapshots:0,snapshotBytes:0}]});
  assert.deepEqual(reconnect.peers.map(p=>p.slot),[255]);
  assert.match(reconnect.peers[0].totals,/^0 snapshots \(0 B\)/);
  assert.deepEqual(networkSummary({...status,peers:[]}).peers,[]);
});

test('simulation controls require a ready group with native support and preserve generation exactly',()=>{
  const generation='9007199254740993';
  const group={generation,state:'ready',network:{simulation:{profile:'off'}}};
  assert.deepEqual(simulationProfiles.map(p=>p.id),['off','lan','wifi','4g','3g','bad']);
  for(const {id,hint} of simulationProfiles){
    assert.ok(hint.length>0);
    const command=simulationCommand(group,id);
    if(id==='off')assert.equal(command,undefined);
    else assert.deepEqual(command,{action:'simulate',generation,profile:id});
  }
  assert.deepEqual(simulationCommand({...group,network:{simulation:{profile:'wifi'}}},'off'),
    {action:'simulate',generation,profile:'off'});
  assert.equal(simulationCommand(group,'unknown'),undefined);
  for(const state of ['starting','reconnecting','stopping','failed','idle'])
    assert.equal(simulationCommand({...group,state},'bad'),undefined);
  for(const network of [undefined,{}])
    assert.equal(simulationCommand({...group,network},'3g'),undefined);
});

test('confirmation waits for the requested profile, survives reconnect and never follows a new group',()=>{
  const request={generation:'72',profile:'4g',pollsLeft:10};
  const status={generation:'72',state:'ready',network:{simulation:{profile:'lan'}}};
  assert.equal(reconcileSimulation(undefined,status),undefined);
  const waiting=reconcileSimulation(request,status);
  assert.deepEqual(waiting,{...request,pollsLeft:9});
  assert.equal(reconcileSimulation(waiting,{...status,state:'reconnecting',network:undefined}),waiting);
  assert.equal(reconcileSimulation(waiting,{...status,network:{}}),waiting);
  const confirmed={...status,network:{simulation:{profile:'4g'}}};
  assert.equal(reconcileSimulation(waiting,confirmed),undefined);
  assert.equal(reconcileSimulation(waiting,{...status,generation:'73'}),undefined);
  for(const state of ['stopping','failed','idle'])
    assert.equal(reconcileSimulation(waiting,{...status,state}),undefined);
  const timedOut=reconcileSimulation({...request,pollsLeft:1},status);
  assert.equal(timedOut.pollsLeft,0);
  assert.equal(reconcileSimulation(timedOut,status),timedOut);
  assert.equal(reconcileSimulation(timedOut,confirmed),undefined);
});

test('simulation labels show cumulative group packets and confirmed profile without changing scene settings',()=>{
  assert.equal(simulationSummary(undefined),undefined);
  assert.equal(simulationSummary({profile:'unknown'}),undefined);
  const counters={sent:100,dropped:17,delivered:80,duplicated:2};
  const summary=simulationSummary({profile:'bad',...counters});
  assert.match(summary.preset.hint,/75–115 ms.*20% loss.*1% duplication/);
  assert.equal(summary.counts,'100 attempted · 17 dropped · 80 delivered · 2 duplicated');
  assert.equal(simulationSummary({profile:'off',...counters}).counts,summary.counts);
  assert.throws(()=>validateNetwork({simulation:{profile:'wifi'}}));
});

test('owner prediction persists for individual named ECS fields only',()=>{
  const predicted={...row,...changeType('vec3','Transform.pos'),target:'crate',read:'public',owner:'studio-1',prediction:true};
  const sibling={...row,target:'crate',owner:'studio-1',key:'Box.count'};
  const saved=sceneFields('{"bodies":[]}').replace([predicted,sibling]);
  assert.deepEqual(sceneFields(saved).rows,JSON.parse(JSON.stringify([predicted,sibling])));
  for(const delta of [{owner:''},{target:undefined,owner:undefined},{write:'server'}]){
    assert.throws(()=>validateFields([{...predicted,...delta}]));
    assert.equal(updateField(predicted,delta).prediction,undefined);
  }
  assert.throws(()=>validateFields([{...predicted,prediction:1}]),/boolean/);
  assert.throws(()=>validateFields([predicted],[call]),/Prediction/);
  validateFields([{...predicted,prediction:false}],[call]);
  const labels=Array.from({length:14},(_,i)=>({...row,key:'Box.label'+i,target:'crate',owner:'studio-1',
    type:'string',initial:'a',min:0,max:0,read:'public'}));
  validateFields(labels);
  assert.throws(()=>validateFields(labels.map(r=>({...r,prediction:true}))),/budget/);
});

test('each client confirms its own independent network profile',()=>{
  const generation='92';
  const client=(id,profile)=>({client:id,simulation:{profile},pending:2,corrections:4,replays:3});
  const group={generation,state:'ready',network:{simulation:{profile:'bad'},clients:[client(2,'wifi'),client(1,'bad')]}};
  assert.equal(simulationCommand(group,'bad',1),undefined);
  assert.equal(simulationCommand(group,'bad',3),undefined);
  const command=simulationCommand(group,'bad',2);
  assert.deepEqual(command,{action:'simulate',generation,profile:'bad',client:2});
  const pending={...command,pollsLeft:10};
  assert.equal(reconcileSimulation(pending,group).pollsLeft,9);
  group.network.clients=[client(2,'bad'),client(1,'off')];
  assert.equal(reconcileSimulation(pending,group),undefined);
  delete group.network.clients;
  assert.equal(simulationCommand(group,'3g',2),undefined);
  assert.equal(reconcileSimulation(pending,group).pollsLeft,9);
});

test('network physics persists independently and leaves unowned Place data intact',()=>{
  const text='{"bodies":[],"place":{"spawns":[[1,2,3]],"id":9007199254740993,"push":{"speed":2.00,"tag":"x,}","nested":{"lagCompensationMs":8}}}}';
  const base=sceneFields(text);
  assert.deepEqual(base.physics,{bodyPredictionRadius:0,lagCompensationMs:0});
  assert.equal(base.replace([]),text);
  const settings={bodyPredictionRadius:25,lagCompensationMs:250};
  const saved=base.replace([row],[],[],{snapshotRate:20},settings);
  const loaded=sceneFields(saved);
  assert.deepEqual(loaded.physics,settings);
  assert.deepEqual(loaded.rows,[row]);
  assert.match(saved,/"id":9007199254740993/);
  assert.ok(saved.includes('"speed":2.00,"tag":"x,}","nested":{"lagCompensationMs":8}'));
  const disabled=loaded.replace([row],[],[],loaded.network,base.physics);
  assert.deepEqual(sceneFields(disabled).physics,base.physics);
  assert.equal(JSON.parse(disabled).place.push.nested.lagCompensationMs,8);
  const minimal=sceneFields('{"bodies":[]}').replace([],[],[],{},settings);
  assert.deepEqual(JSON.parse(minimal).place,{bodyPredictionRadius:25,push:{lagCompensationMs:250}});
});

test('network physics rejects invalid values on open and save',()=>{
  const source=sceneFields('{"bodies":[]}');
  for(const [key,max] of [['bodyPredictionRadius',25],['lagCompensationMs',250]]){
    for(const value of [-1,0.5,max+1,null,'3',false,NaN]){
      const place=key==='bodyPredictionRadius'?{[key]:value}:{push:{[key]:value}};
      assert.throws(()=>sceneFields(JSON.stringify({bodies:[],place})));
      assert.throws(()=>source.replace([],[],[],{},{...source.physics,[key]:value}));
    }
  }
  const duplicate=sceneFields('{"bodies":[],"place":{"push":{},"pu\\u0073h":{}}}');
  assert.throws(()=>duplicate.replace([],[],[],{},{...duplicate.physics,lagCompensationMs:100}),/Duplicate/);
});

test('world channels round trip without rounding plant keys or editing unrelated data',()=>{
  const text='{"bodies":[],"id":9007199254740993,"extra":{"worldReplication":[]}}';
  const rows=[{...row,target:'oak'}];
  const src=sceneFields(text);
  assert.equal(src.replace([]),text);
  const plant={speciesId:4294967295,key:'18446744073709551615'};
  const world=[{target:'oak',fracture:true,deformation:'mesh',plant}];
  const saved=src.replace(rows,[],[],{},{bodyPredictionRadius:8,lagCompensationMs:100},world);
  assert.ok(saved.includes(text.slice(1)));
  const next=sceneFields(saved);
  assert.deepEqual(next.streams,world);
  assert.equal(next.replace(rows),saved);
  assert.throws(()=>next.replace([]),/target/);
  const changed=next.replace(rows,[],[],{},next.physics,[{target:'oak',deformation:'sprite'}]);
  assert.deepEqual(sceneFields(changed).streams,[{target:'oak',deformation:'sprite'}]);
  assert.deepEqual(sceneFields(next.replace(rows,[],[],{},next.physics,[])).streams,[]);
});

test('reject invalid public world channels both on open and on save',()=>{
  const rows=[{...row,target:'oak'}];
  const src=sceneFields('{"bodies":[]}');
  const valid={target:'oak',fracture:true};
  const bad=[null,{},[null],[valid,valid],[{...valid,target:'tree'}],Array(65).fill(valid),
    ...[{}, {fracture:false},{fracture:1},{deformation:'3d'},{unknown:true},{plant:null},
      ...['','0','01','18446744073709551616','1e2',1].map(key=>({plant:{speciesId:1,key}})),
      ...[0,1.1,4294967296,'1'].map(speciesId=>({plant:{speciesId,key:'2'}}))
    ].map(fields=>[{target:'oak',...fields}])];
  for(const worldReplication of bad){
    assert.throws(()=>sceneFields(JSON.stringify({bodies:[],replication:rows,worldReplication})));
    assert.throws(()=>src.replace(rows,[],[],{},src.physics,worldReplication));
  }
});
