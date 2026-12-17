import {useReferenceDrag,referenceTarget} from '../ui/useReferenceDrag';
import { useEffect, useMemo, useRef, useState, type DragEvent } from 'react';
import {copyText} from '../clipboard';
import {useLocale, tr} from '../locale';
import { menuShortcut, shortcutKey } from '../keyboard';
import { Box, ChevronDown, ChevronRight, Copy, Eye, EyeOff, Focus, Lightbulb, ListTree, Lock, LockOpen, Plus, RefreshCw, Search, Shield, Trash2, User, X } from 'lucide-react';
import { hierarchyAssignmentIds, hierarchyTypeIds, nestedDocumentRows, groupedHierarchy, matchesHierarchy, parseHierarchyFilter, rangeIds, type HierarchyGrouping } from '../hierarchyFilter';
import { HierarchyPreviewRow } from './HierarchyPreviewRow';
import { invoke, nativeConnected, onNativeEvent } from '../bridge';
import type { StudioHierarchyAssignment, StudioHierarchyGroup, StudioMapProperties, StudioEntity, StudioEntityCatalog, StudioSnapshot, StudioHierarchyPaths } from '../types';
import { StudioButton, StudioIconButton, StudioSelect, type StudioMenuItem } from '../ui';
import type { StudioPanelContext } from './StudioPanelRenderer';
import './HierarchyPanel.css';
import { useLuaMenu } from './useLuaMenu';
import { useCollabSelection } from './useCollabSelection';
import { ExtensionSlot, StudioPart } from '../components/ExtensionSlot';

const DRAG_MIME = 'application/x-aiverse-entity';
const kindIcon = (node: StudioEntity) => node.kind === 'Light' ? Lightbulb
  : node.kind === 'Collider' ? Shield : node.kind === 'Spawn' ? User : Box;

function uniqueName(base:string,names:string[]){
  const used=new Set(names);
  if(!used.has(base))return base;
  let index=2;
  while(used.has(base+'_'+index))index++;
  return base+'_'+index;
}

/** Compact, content-first Hierarchy: search on top, dense rows, drag reorder, context menu. */
export default function HierarchyPanel({ snapshot, busy, connected, search, setSearch,
  rows, select, selectIds, hoverId, playing, updateSnapshot, setBusy, showPanel }: StudioPanelContext) {
  const locale=useLocale();
  const [grouping, setGrouping] = useState<HierarchyGrouping>('scene');
  const peerSelection = useCollabSelection();
  const [showGame,setShowGame]=useState(true);
  const [autoRefresh,setAutoRefresh]=useState(false);
  const [preview,setPreview]=useState<StudioEntity[]>([]);
  const [paths,setPaths]=useState<StudioHierarchyPaths>();
  const [parents,setParents]=useState<Record<string,string>>();
  const [refresh,refreshGroups]=useState(0);
  const refreshSeen=useRef(0);
  const [collapsed, setCollapsed] = useState<Set<string>>(new Set());
  const anchor = useRef<string | null>(null);
  const [catalog, setCatalog] = useState<StudioEntityCatalog | null>(null);
  const [error, setError] = useState('');
  const [creating, setCreating] = useState(false);
  const [type, setType] = useState('');
  const [status, setStatus] = useState('');
  const lua = useLuaMenu(updateSnapshot, showPanel, setStatus, setError);
  const [drop, setDrop] = useState<{ id: string; placement: 'before' | 'after' } | null>(null);
  const [recordEdit,setRecordEdit]=useState<{value:string;epoch:string;revision:string;apply:(name:string)=>void}|null>(null);
  const [rename, setRename] = useState<{id: string; epoch: unknown; revision?:string; value: string} | null>(null);
  const renameTarget = snapshot?.inspector;
  const startRename = (id: string) => {
    if (playing || busy || !scope) return;
    if (editable(id) || (renameTarget?.id === id && renameTarget.nameEditable))
      setRename({ id, epoch: scope.epoch, revision:scope.revision,
        value:editable(id)?(id.startsWith('entity:@')?id.slice(8):''):renameTarget?.name??'' });
  };
  const searchRef = useRef<HTMLInputElement>(null);
  const listRef = useRef<HTMLDivElement>(null);
  const project = snapshot?.project.path;
  useEffect(() => {
    let active = true;
    setGrouping('scene'); setCollapsed(new Set()); anchor.current = null;
    setCatalog(null); setCreating(false); setError('');
    if (connected && project) void invoke('studio.entityCatalog', {}).then(result => {
      if (active) { setCatalog(result); setType(result.types[0]?.id ?? ''); }
    }).catch(e => { if (active) setError(String(e)); });
    return () => { active = false; };
  }, [connected, project, snapshot?.graphDocument?.epoch, snapshot?.project.historyVersion]);
  const [playersOpen, setPlayersOpen] = useState(false);
  const [areasOpen, setAreasOpen] = useState(false);
  const [blocksOpen,setBlocksOpen]=useState(false);
  const [roadsOpen,setRoadsOpen]=useState(false);
  const [scenarioOpen,setScenarioOpen]=useState(false);
  const [surfacesOpen,setSurfacesOpen] = useState(false);
  const planetary = snapshot?.scene.mapProperties && snapshot.scene.mapRegions === false && !snapshot.scene.worldSpace;
  const [records, setRecords] = useState<{revision: string; epoch: string; names: string[]; blocks:NonNullable<StudioMapProperties['blockIndexList']>; roads:NonNullable<StudioMapProperties['roadIndex']>; scenario:NonNullable<StudioMapProperties['scenarioIndex']>; areas: string[]; bodies: {id:string;faceSize:number;metadata:Record<string,unknown>}[]}>();
  const searching = search.trim().length > 0;
  const needRecords = playersOpen || areasOpen || blocksOpen || roadsOpen || scenarioOpen || (planetary && surfacesOpen) || searching;
  const scope = snapshot?.graphDocument;
  useEffect(() => {
    if (!needRecords || !scope || snapshot?.scene.worldSpace) return;
    let current = true;
    void invoke('studio.mapProperties', {scope,includeBodies:!!planetary,scenarioIndex:searching || scenarioOpen,blockIndexList:searching || blocksOpen,roadIndex:searching || roadsOpen}).then(data => {
      if (current) setRecords({ revision: data.scope.revision, epoch: data.scope.epoch, names: data.roster.map(p => p.name), areas: Object.keys(data.areas).sort(), blocks:data.blockIndexList ?? [], roads:data.roadIndex ?? [], scenario:data.scenarioIndex ?? [], bodies:data.bodies ?? [] });
    }).catch(e => { if (current) setError(String(e)); });
    return () => { current = false; };
  }, [needRecords, searching, blocksOpen, roadsOpen, scenarioOpen, planetary, scope?.projectPath, scope?.mapPath, scope?.epoch, scope?.revision, snapshot?.scene.worldSpace]);
  const currentRecords = scope && records?.revision === scope.revision && records.epoch === scope.epoch ? records : undefined;
  useEffect(()=>{
    setRename(null);
    setRecordEdit(null);
    setAreaToken('');
  },[scope?.projectPath,scope?.mapPath,scope?.epoch,scope?.revision,playing]);
  const [regionsOpen,setRegionsOpen] = useState(false);
  const [regionList,setRegionList] = useState<{epoch:string;revision:string;items:{letter:string;name:string;cells:number}[]}>();
  const needRegions = (searching || regionsOpen) && snapshot?.scene.mapRegions;
  useEffect(() => {
    if (!needRegions || !scope) return;
    let current = true;
    void invoke('studio.mapRegions',{scope,letter:'A'}).then(data=>{
      if (current) setRegionList({epoch:scope.epoch,revision:scope.revision,items:data.regions.filter(r=>r.cells || r.name)});
    }).catch(e=>{if(current)setError(String(e));});
    return ()=>{current=false;};
  },[needRegions,scope?.projectPath,scope?.mapPath,scope?.epoch,scope?.revision]);
  const currentRegions = scope && regionList?.epoch===scope.epoch && regionList.revision===scope.revision ? regionList.items : undefined;
  const selectRecord = (params: {kind:'block';key:string;index?:number} | {kind:'player'|'wave'|'trigger'|'road';index:number} | {kind:'area'|'region'|'body';key:string}) => {
    if (scope && (params.kind==='region' ? currentRegions : params.kind==='player' || currentRecords)) void invoke('studio.op', { op:'editor_select', expectedProject:scope.projectPath,
      expectedDocumentEpoch:scope.epoch, expectedDocumentRevision:scope.revision, params }).catch(e => setError(String(e)));
  };
  const mapEntities = !!catalog?.mapEntities;
  const canCreate = mapEntities && (catalog?.types.length ?? 0) > 0;
  const selectedId = snapshot?.selectedId ?? null;
  const selectedSet = useMemo(() => new Set(snapshot?.selectedIds ?? (selectedId ? [selectedId] : [])), [snapshot?.selectedIds, selectedId]);
  const editable = (id: string | null | undefined) => mapEntities && !!id?.startsWith('entity:');
  const allRows=useMemo(()=>[...rows,...preview.map(node=>({node,depth:0}))],[rows,preview]);
  const filter = useMemo(() => parseHierarchyFilter(search), [search]);
  const matches = useMemo(() => allRows.filter(({node}) => matchesHierarchy(node, filter, selectedSet, currentRecords?.names)), [allRows, filter, selectedSet, currentRecords]);
  const players = (currentRecords?.names ?? []).map((name, i) => ({name, index:i+1}))
    .filter(({name, index}) => matchesHierarchy({id:`player:${index}`, name, kind:'player', owner:index}, filter, selectedSet, currentRecords?.names));
  const areas = (currentRecords?.areas ?? []).filter(name =>
    matchesHierarchy({id:`area:${name}`, name, kind:'area'}, filter, selectedSet));

  const regions = (currentRegions ?? []).filter(({letter,name}) =>
    matchesHierarchy({id:`region:${letter}`,name:letter+' '+name,kind:'region'},filter,selectedSet));

  const blocks=(currentRecords?.blocks ?? []).flatMap(({key,entries})=>{
    const hit=(name:string)=>matchesHierarchy({id:key,name,kind:'block'},filter,selectedSet);
    const children=entries.map((name,index)=>({name,index})).filter(row=>hit(key+' '+row.name));
    return hit(key) || children.length ? [{key,children}] : [];
  });
  const roads=(currentRecords?.roads ?? []).filter(({name,index})=>
    matchesHierarchy({id:'road:'+index,kind:'road',name},filter,selectedSet));
  const scenario=(currentRecords?.scenario ?? []).filter(({kind,name,index})=>
    matchesHierarchy({id:kind+':'+index,kind,name},filter,selectedSet));
  const bodies = (currentRecords?.bodies ?? []).filter(({id,faceSize,metadata}) =>
    matchesHierarchy({id,name:id,kind:[metadata.kind,'body',faceSize ? 'planet surface' : ''].join(' ')},filter,selectedSet));
  const showSurface = (body:string) => {
    if(scope && currentRecords) void invoke('studio.planetSceneBody',{body,mapPath:scope.mapPath,expectedRevision:scope.revision})
      .catch(e=>setError(String(e)));
  };

  const selectPreview=async(id:string)=>{
    if(!scope || !snapshot || busy)return;
    try {
      updateSnapshot(await invoke('studio.select',{previewRef:id.slice('preview:'.length),scope,historyVersion:snapshot.project.historyVersion ?? ''}));
      setError('');
    }catch(e){setError(String(e));}
  };
  const group=grouping.startsWith('project:')?Number(grouping.slice(8)):-1;
  useEffect(()=>{
    setPaths(undefined);setParents(undefined);setPreview([]);
    if(!mapEntities || !project || !scope)return;
    let active=true,timer:number|undefined;
    const load=async(force:boolean)=>{
      try{
        const result=await invoke('studio.hierarchyGroups',{expectedProject:project,scope,...(group>=0?{group}:{}),refresh:force,showInScene:showGame});
        if(!active)return;
        if(result.pending)timer=window.setTimeout(()=>void load(false),120);
        else {
          setPreview(result.preview??[]);setParents(result.parents);setPaths(result.paths??{});
          if(autoRefresh&&!playing)timer=window.setTimeout(()=>void load(true),3000);
        }
      }catch(e){if(active)setError(String(e));}
    };
    const force=refreshSeen.current!==refresh;
    refreshSeen.current=refresh;
    void load(force);
    return ()=>{active=false;window.clearTimeout(timer);};
  },[mapEntities,project,scope?.mapPath,scope?.epoch,scope?.revision,snapshot?.project.historyVersion,group,refresh,autoRefresh,playing,showGame,snapshot?.scene.hierarchyFlags?.map(f=>[f.owner,f.type,f.hidden].join(':')).join('|')]);
  const display = useMemo(() => group>=0 && !paths ? [] : group>=0 && parents ? nestedDocumentRows(matches,parents,collapsed) : groupedHierarchy(matches, grouping, collapsed,paths), [matches, grouping, collapsed,paths,group,parents]);
  const visible = useMemo(() => display.flatMap(row => 'node' in row && !row.node.preview ? [row] : []), [display]);
  const occurrenceKeys = useMemo(() => visible.map(r => r.occurrence ?? r.node.id), [visible]);
  const idsByOccurrence = useMemo(() => new Map(visible.map(r => [r.occurrence ?? r.node.id, r.node.id])), [visible]);
  const dragReference=useReferenceDrag('hierarchy',JSON.stringify([project,scope?.epoch,scope?.revision]));
  const entities=useMemo(()=>new Map(rows.map(({node})=>[node.id,node])),[rows]);
  const activations=useRef(Promise.resolve());
  const generation=useRef(0);
  useEffect(()=>()=>{generation.current++},[project,scope?.epoch,scope?.revision,grouping,search]);
  const activate=(event:Pick<React.MouseEvent,'metaKey'|'ctrlKey'|'shiftKey'>,run:(intent:'replace'|'toggle'|'range'|'extend')=>Promise<void>)=>{
    const current=generation.current;
    const keys:string[]=[];
    if(event.shiftKey)keys.push('ShiftLeft');
    if(event.ctrlKey)keys.push('ControlLeft');
    if(event.metaKey)keys.push('MetaLeft');
    activations.current=activations.current.then(async()=>{
      if(current!==generation.current)return;
      const result=nativeConnected()?await invoke('studio.panelInput',{panel:'hierarchy',viewport:'rows',
        widgetSelection:true,samples:[{cancel:false,keys}]}):undefined;
      if(current===generation.current && result?.focused!==false)await run(result?.selection??'replace');
    }).catch(e=>{if(current===generation.current)setError(String(e))});
  };
  const canReorder = grouping === 'scene' && !search && !busy;
  // Selection targets for row actions: the whole selection when the row is part of it.
  const toggleCollapsed=(key:string)=>setCollapsed(current=>{
    const next=new Set(current);if(next.has(key))next.delete(key);else next.add(key);return next;
  });
  const targets = (id: string) => selectedSet.has(id) ? [...selectedSet] : [id];
  const click = (event: React.MouseEvent | React.KeyboardEvent, id: string, occurrence:string) => activate(event, async intent=>{
    if ((intent==='range'||intent==='extend') && anchor.current) {
      const range=rangeIds(occurrenceKeys, anchor.current, occurrence);
      const ids=new Set(range.map(key=>idsByOccurrence.get(key)!));
      ids.delete(id);
      await selectIds([...ids,id], intent==='extend'?'add':'replace');
      return;
    }
    anchor.current = occurrence;
    await select(id,intent==='toggle'?'toggle':'replace');
  });
  const setFlags = (ids: string[], flags: { hidden?: boolean; locked?: boolean }) =>
    void mutate(() => invoke('studio.entityFlags', { entityIds: ids, scope, ...flags }));
  const hover = (id: string) => void invoke('studio.viewportInput', { kind: 'hover', id }).catch(() => {});

  const mutate = async (operation: () => Promise<StudioSnapshot>) => {
    if (busy) return;
    setBusy(true); setError('');
    try { updateSnapshot(await operation()); setCreating(false); }
    catch (e) { setError(e instanceof Error ? e.message : String(e)); }
    finally { setBusy(false); }
  };
  const [areaToken,setAreaToken]=useState('');
  useEffect(()=>{
    if(!areaToken||!scope||playing)return;
    let active=true;
    const token=areaToken;
    const off=onNativeEvent((event,payload)=>{
      const result=payload as {token?:string;rect?:number[];error?:string};
      if(!active||event!=='area.picked'||result.token!==token)return;
      setAreaToken('');
      if(result.error)setError(result.error);
      const rect=result.rect;
      if(rect)void mutate(async()=>{
        const {areas}=await invoke('studio.mapProperties',{scope});
        return invoke('studio.mapArea',{scope,action:'create',name:uniqueName('area',Object.keys(areas)),rect});
      });
    });
    void invoke('studio.areaPick',{token,armed:true}).catch(e=>{
      if(active){setError(String(e));setAreaToken('');}
    });
    return ()=>{
      active=false;off();void invoke('studio.areaPick',{token,armed:false}).catch(()=>{});
    };
  },[areaToken,scope?.epoch,scope?.revision,scope?.mapPath,scope?.projectPath,playing]);
  type RecordTarget = {kind:'block';key:string;index:number}|{kind:'player'|'road'|'wave'|'trigger';index:number;name:string}|{kind:'area'|'region';key:string};
  const recordActions=(row:RecordTarget):StudioMenuItem[]=>{
    if(!scope || busy)return [];
    const items:StudioMenuItem[]=[];
    const action=(id:string,label:string,onSelect:()=>void)=>items.push({id,label:tr(locale,label),onSelect,danger:id==='delete'});
    const rename=(value:string,apply:(name:string)=>void)=>action('rename','Rename',()=>
      setRecordEdit({value,apply,revision:scope.revision,epoch:scope.epoch}));
    if(row.kind!=='trigger'&&row.kind!=='region'&&snapshot?.scene.mapRegions){
      const record={kind:row.kind,...('key' in row?{key:row.key}:{}),...('index' in row?{index:row.index}:{})};
      action('focus','Focus in Scene',()=>void invoke('studio.viewportInput',{scope,kind:'focusRecord',record})
        .catch(e=>setError(String(e))));
    }
    if(playing)return items;
    if(row.kind==='player'){
      action('player','Player properties',()=>selectRecord({kind:'player',index:row.index}));
      rename(row.name,name=>void mutate(()=>invoke('studio.mapPlayer',{scope,slot:row.index,action:'edit',changes:{name}})));
    }else if(row.kind==='area'){
      const change=(mode:'duplicate'|'edit'|'remove',newName?:string)=>void mutate(async()=>{
        const {areas}=await invoke('studio.mapProperties',{scope});
        const rect=areas[row.key];
        if(mode==='remove')return invoke('studio.mapArea',{scope,action:'remove',name:row.key});
        if(!Array.isArray(rect))throw new Error('Invalid area');
        return mode==='duplicate'
          ?invoke('studio.mapArea',{scope,action:'create',name:uniqueName(row.key,Object.keys(areas)),rect})
          :invoke('studio.mapArea',{scope,action:'edit',name:row.key,newName,rect});
      });
      rename(row.key,name=>change('edit',name));
      action('duplicate','Duplicate',()=>change('duplicate'));
      action('delete','Delete',()=>change('remove'));
    }else if(row.kind==='region'){
      action('paint','Paint this region',()=>void invoke('studio.sceneBrush',{scope,kind:'region',regionLetter:row.key,armed:true})
        .then(()=>{showPanel('scene');selectRecord({kind:'region',key:row.key});}).catch(e=>setError(String(e))));
    }else if(row.kind==='road'){
      action('delete','Delete',()=>void mutate(()=>invoke('studio.mapPropertiesSet',{scope,changes:{removeRoad:row.index}})));
    }else if(row.kind==='wave'||row.kind==='trigger'){
      const group=row.kind==='wave'?'waves':'triggers';
      const index=row.index;
      const change=(id?:string)=>void mutate(async()=>{
        const {scenarioRecords:records=[]}=await invoke('studio.mapProperties',{scope,scenarioGroup:group});
        const value=records[index];
        if(!value)throw new Error('Invalid scenario record');
        if(id)return invoke('studio.mapPropertiesSet',{scope,changes:{scenarioRecord:{group,index,value:{...value,id}}}});
        const copy=group==='waves'?value:{...value,id:uniqueName(String(value.id||'trigger'),records.map(r=>String(r.id)))};
        return invoke('studio.mapPropertiesSet',{scope,changes:{appendScenario:{group,value:copy}}});
      });
      if(group==='triggers')rename(row.name,change);
      action('duplicate','Duplicate',()=>change());
      action('delete','Delete',()=>void mutate(()=>invoke('studio.mapPropertiesSet',{scope,changes:{scenarioRecord:{group,index,remove:true}}})));
    }
    return items;
  };
  const recordMenu=(row:RecordTarget)=>(event:React.MouseEvent)=>void lua.open(event,'hierarchy',
    'name' in row?row.name:row.key,recordActions(row),tr(locale,'Record actions'));
  const addRecords=():StudioMenuItem[]=>{
    if(!scope || !mapEntities || playing || busy)return [];
    return [
      ...(snapshot?.scene.mapRegions?[{id:'draw-area',label:tr(locale,'Draw area'),disabled:!!areaToken,
        onSelect:()=>{showPanel('scene');setAreaToken('hierarchy-'+crypto.randomUUID());}}]:[]),
      {id:'add-wave',label:tr(locale,'Add wave'),onSelect:()=>void mutate(()=>invoke('studio.mapPropertiesSet',{scope,
        changes:{appendScenario:{group:'waves',value:{time:60,player:Math.min(2,snapshot?.scene.owners?.length??0),
          at:[10,10],every:0,spawn:catalog?.types.length?[{type:catalog.types[0].id,count:5}]:[]}}}}))},
      {id:'add-trigger',label:tr(locale,'Add trigger'),onSelect:()=>void mutate(async()=>{
        const {scenarioRecords=[]}=await invoke('studio.mapProperties',{scope,scenarioGroup:'triggers'});
        const id=uniqueName('new_trigger',scenarioRecords.map(r=>String(r.id)));
        return invoke('studio.mapPropertiesSet',{scope,changes:{appendScenario:{group:'triggers',
          value:{id,event:{type:'time',seconds:30},actions:[]}}}});
      })},
      {id:'add-area',label:tr(locale,'Add area'),onSelect:()=>void mutate(async()=>{
        const {areas}=await invoke('studio.mapProperties',{scope});
        return invoke('studio.mapArea',{scope,name:uniqueName('area',Object.keys(areas)),action:'create',rect:[0,0,1,1]});
      })},
    ];
  };
  // Native delete/duplicate act on the current selection: select the target first.
  const onSelected = (id: string, op: (id: string) => Promise<StudioSnapshot>) => mutate(async () => {
    if (selectedId !== id) await invoke('studio.select', { id });
    return op(id);
  });
  const remove = (id: string) => {
    const ids = targets(id).filter(editable);
    if (ids.length > 1 && scope) void mutate(() => invoke('studio.entitiesDelete', { entityIds: ids, scope }));
    else if (editable(id)) void onSelected(id, entityId => invoke('studio.entityDelete', { entityId }));
  };
  const duplicate = (id: string) => {
    const ids = targets(id).filter(editable);
    if (ids.length > 1 && scope) void mutate(() => invoke('studio.entitiesDuplicate', { entityIds: ids, scope }));
    else if (editable(id)) void onSelected(id, entityId => invoke('studio.entityDuplicate', { entityId }));
  };
  const focus = async (id: string) => {
    if (selectedId !== id) await select(id);
    void invoke('studio.viewportInput', { kind: 'focus' }).catch(console.warn);
  };
  const create = () => { if (canCreate && type) void mutate(() => invoke('studio.entityCreate', { type, x: 0, z: 0, owner: 0 })); };

  const keyCodes=useRef(new Set<string>());
  useEffect(()=>{
    let active=true;
    const refresh=()=>{
      if(!nativeConnected())return;
      void invoke('studio.panelInput.get',{}).then(({bindings})=>{
        if(active)keyCodes.current=new Set(bindings.filter(b=>b.label.startsWith('Hierarchy')||b.label.startsWith('Delete')).map(b=>b.key));
      }).catch(e=>{if(active)setError(String(e));});
    };
    refresh();
    window.addEventListener('focus',refresh);
    return ()=>{active=false;window.removeEventListener('focus',refresh);};
  },[]);
  // Capture a discrete sample. Only the focused native InputFlow owner resolves a command.
  const command=(event:React.KeyboardEvent,items:()=>StudioMenuItem[])=>{
    if(event.altKey || event.nativeEvent.isComposing || !keyCodes.current.has(event.code))return;
    event.preventDefault();event.stopPropagation();
    if(event.repeat || busy || playing)return;
    const keys=[event.code];
    if(event.metaKey)keys.push('MetaLeft');
    if(event.ctrlKey)keys.push('ControlLeft');
    if(event.shiftKey)keys.push('ShiftLeft');
    const focused=document.activeElement,token=generation.current;
    void invoke('studio.panelInput',{panel:'hierarchy',viewport:'commands',widgetSelection:true,samples:[{cancel:false,keys}]})
      .then(reply=>{
        if(reply.focused===false || token!==generation.current || document.activeElement!==focused || !document.hasFocus())return;
        const item=items().find(item=>reply.events.some(action=>action.kind===item.id));
        if(item&&!item.disabled)item.onSelect?.();
      }).catch(e=>setError(String(e)));
  };
  const recordInput=(target:RecordTarget)=>({
    onContextMenu:recordMenu(target),
    onKeyDown:(event:React.KeyboardEvent)=>command(event,()=>recordActions(target))
  });
  const onKeyDown = (event: React.KeyboardEvent) => {
    if (event.target instanceof HTMLElement && event.target.closest('input,select,textarea')) {
      if (event.key === 'ArrowDown' && event.target === searchRef.current) {
        event.preventDefault();
        listRef.current?.querySelector<HTMLElement>('.hier__group button[aria-expanded], [role=option], .hier-preview summary')?.focus();
      }
      return;
    }
    const key = shortcutKey(event);
    if ((event.metaKey || event.ctrlKey) && key === 'f') { event.preventDefault(); searchRef.current?.focus(); return; }
    if (busy) return;
    // The map record is not necessarily the currently selected scene entity.
    if(event.target instanceof HTMLElement && event.target.closest('.hier__players'))return;
    const focusedRow = event.target instanceof HTMLElement ? event.target.closest<HTMLElement>('[data-hierarchy-key]') : null;
    if (focusedRow && !event.shiftKey && (event.key === 'ArrowUp' || event.key === 'ArrowDown')) {
      event.preventDefault();
      const rows = Array.from(listRef.current?.querySelectorAll<HTMLElement>('[data-hierarchy-key]') ?? []);
      const next = rows[rows.indexOf(focusedRow) + (event.key === 'ArrowDown' ? 1 : -1)];
      if (next?.dataset.id) {
        anchor.current = next.dataset.occurrence ?? next.dataset.id;
        next.focus();
        void select(next.dataset.id, 'replace');
      } else if (next?.dataset.previewId) {
        next.querySelector('summary')?.focus();
      } else {
        next?.querySelector('button')?.focus();
      }
      return;
    }
    const focused = event.target instanceof HTMLElement ? event.target.closest<HTMLElement>('[data-occurrence]')?.dataset.occurrence : undefined;
    if(focusedRow?.dataset.id && keyCodes.current.has(event.code)){
      command(event,()=>currentItems.current(focusedRow.dataset.id!));
      return;
    }
    const index = focused ? occurrenceKeys.indexOf(focused) : visible.findIndex(({node}) => node.id === selectedId);
    if ((event.metaKey || event.ctrlKey) && key === 'a') {
      event.preventDefault();
      if (group >= 0 && !paths) return;
      const expanded = group >= 0 && parents
        ? nestedDocumentRows(matches, parents, new Set())
        : groupedHierarchy(matches, grouping, new Set(), paths);
      const ids = new Set(expanded.flatMap(row => 'node' in row && !row.node.preview ? [row.node.id] : []));
      if (ids.size) void selectIds([...ids]);
      return;
    }
    if ((event.key === 'Enter' || event.key === ' ') && event.target instanceof HTMLElement && event.target.matches('[role=option]')) {
      const id = event.target.dataset.id;
      if (id) { event.preventDefault(); click(event,id,focused??id); }
      return;
    }
    if ((event.key === 'ArrowLeft' || event.key === 'ArrowRight') && event.target instanceof HTMLElement) {
      const element = event.target.closest<HTMLElement>('[data-hierarchy-key]');
      if (!element) return;
      const key = element.dataset.hierarchyKey!;
      const rowIndex = display.findIndex(row => ('members' in row ? row.key : row.occurrence ?? row.node.id) === key);
      const row = display[rowIndex];
      if (!row) return;
      const branch = 'members' in row || !!row.children;
      const collapseKey = 'members' in row ? row.key : row.node.id;
      event.preventDefault();
      if (branch && collapsed.has(collapseKey) === (event.key === 'ArrowRight')) {
        toggleCollapsed(collapseKey);
      } else {
        const next = event.key === 'ArrowLeft'
          ? display.slice(0, rowIndex).reverse().find(candidate => candidate.depth < row.depth)
          : display[rowIndex + 1];
        if (!next || (event.key === 'ArrowRight' && (!branch || next.depth <= row.depth))) return;
        const nextKey = 'members' in next ? next.key : next.occurrence ?? next.node.id;
        const target = listRef.current?.querySelector<HTMLElement>(`[data-hierarchy-key="${CSS.escape(nextKey)}"]`);
        if ('members' in next) target?.querySelector('button')?.focus();
        else if (next.node.preview) target?.querySelector('summary')?.focus();
        else {
          target?.focus();
          anchor.current = nextKey;
          void select(next.node.id, 'replace');
        }
      }
      return;
    }
    if (!visible.length) return;
    if (event.key === 'ArrowDown' || event.key === 'ArrowUp') {
      event.preventDefault();
      const next = visible[Math.max(0, Math.min(visible.length - 1, index + (event.key === 'ArrowDown' ? 1 : -1)))];
      if (next) { anchor.current = next.occurrence ?? next.node.id; void select(next.node.id, event.shiftKey ? 'add' : 'replace');
        listRef.current?.querySelector<HTMLElement>(`[data-occurrence="${CSS.escape(next.occurrence ?? next.node.id)}"]`)?.focus(); }
    }
  };

  const dragOver = (event: DragEvent<HTMLElement>, id: string) => {
    if (!canReorder || !event.dataTransfer.types.includes(DRAG_MIME) || !editable(id)) return;
    event.preventDefault();
    event.dataTransfer.dropEffect = 'move';
    const r = event.currentTarget.getBoundingClientRect();
    const placement = event.clientY < r.top + r.height / 2 ? 'before' : 'after';
    if (drop?.id !== id || drop.placement !== placement) setDrop({ id, placement });
  };
  const onDrop = (event: DragEvent<HTMLElement>, targetId: string) => {
    const entityId = event.dataTransfer.getData(DRAG_MIME);
    const placement = drop?.placement ?? 'before';
    setDrop(null);
    if (!canReorder || !entityId || entityId === targetId || !editable(entityId) || !editable(targetId)) return;
    event.preventDefault();
    void mutate(() => invoke('studio.entityMove', { entityId, targetId, placement }));
  };

  const owners=[{id:0,name:tr(locale,'Neutral')},{id:-1,name:tr(locale,'Hostile')},
    ...(snapshot?.scene.owners??[]).map((name,i)=>({id:i+1,name:(i+1)+' · '+(name||tr(locale,'Player'))}))];
  const assign=(ids:string[],change:StudioHierarchyAssignment)=>{
    if(!scope||playing||busy)return;
    if(!ids.length){setError(tr(locale,'Select only map objects'));return}
    void mutate(()=>invoke('studio.entitiesAssign',{entityIds:ids,scope,...change}));
  };
  const dropOwner=(owner:number)=>({
    'data-reference-target':'owner',
    title:tr(locale,'Drop objects to change owner'),
    ref:referenceTarget({
      accepts:source=>source===DRAG_MIME&&!busy&&!playing&&!!scope,
      assign:id=>assign(hierarchyAssignmentIds(id,selectedSet,entities),{owner})
    })
  });
  const actions=(ids:string[],kind?:string):StudioMenuItem[]=>{
    const items:StudioMenuItem[]=[];
    if(kind && catalog?.types.some(t=>t.id===kind)){
      items.push({id:'select-type',label:tr(locale,'Select all of this type'),disabled:busy,
        onSelect:()=>void selectIds(hierarchyTypeIds(kind,entities))},
        {id:'rules-type',label:tr(locale,'Open type in Rules'),onSelect:()=>{
          showPanel('rules');
          window.setTimeout(()=>window.dispatchEvent(new CustomEvent('studio:rules-type',{detail:kind})),0);
        }});
    }
    if(ids.length && ids.every(editable) && scope && !playing){
      items.push({id:'owner',label:tr(locale,'Change owner'),disabled:busy,onSelect:()=>{},
        children:owners.map(({id,name})=>({id:'owner-'+id,label:name,onSelect:()=>assign(ids,{owner:id})}))},
        {id:'type',label:tr(locale,'Change type'),disabled:busy||!catalog?.types.length,onSelect:()=>{},
          children:catalog?.types.map(({id,name})=>({id:'type-'+id,label:name&&name!==id?name+' · '+id:id,
            onSelect:()=>assign(ids,{type:id})}))});
    }
    return items;
  };
  const groupItems=(ids:string[],owner?:number,kind?:string):StudioMenuItem[]=>{
    const items=actions(ids,kind);
    if(owner!==undefined&&owner>0&&scope){
      items.push(...recordActions({kind:'player',index:owner,name:snapshot?.scene.owners?.[owner-1]??''}));
    }
    if(ids.length&&ids.every(editable)&&scope&&!playing){
      items.push({id:'group-copy',label:tr(locale,'Duplicate all'),disabled:busy,
        onSelect:()=>void mutate(()=>invoke('studio.entitiesDuplicate',{scope,entityIds:ids}))},
        {id:'group-delete',label:tr(locale,'Delete all')+' ('+ids.length+')',danger:true,disabled:busy,
          onSelect:()=>void mutate(()=>invoke('studio.entitiesDelete',{scope,entityIds:ids}))});
    }
    return items;
  };
  const menuItems = (id: string): StudioMenuItem[] => [
    ...actions(targets(id),editable(id)?entities.get(id)?.kind:undefined),
    { id: 'focus', label: 'Focus in Scene', shortcut: 'F', icon: <Focus size={13}/>, onSelect: () => void focus(id) },
    { id: 'rename', label: tr(locale,'Rename'), shortcut: 'F2', disabled: busy || playing || (!editable(id) && (renameTarget?.id !== id || !renameTarget.nameEditable)), onSelect: () => startRename(id) },
    { id: 'duplicate', label: 'Duplicate', shortcut: menuShortcut('D'), icon: <Copy size={13}/>, disabled: !editable(id) || busy, onSelect: () => duplicate(id) },
    { id: 'delete', label: 'Delete', shortcut: '⌫', icon: <Trash2 size={13}/>, danger: true, disabled: !editable(id) || busy, onSelect: () => remove(id) },
    { id: 'hide', label: rows.find(r => r.node.id === id)?.node.visible === false ? 'Show in Scene' : 'Hide in Scene', icon: <EyeOff size={13}/>, separator: true,
      disabled: busy, onSelect: () => setFlags(targets(id), { hidden: rows.find(r => r.node.id === id)?.node.visible !== false }) },
    { id: 'lock', label: rows.find(r => r.node.id === id)?.node.locked ? 'Unlock Picking' : 'Lock Picking', icon: <Lock size={13}/>,
      disabled: busy, onSelect: () => setFlags(targets(id), { locked: !rows.find(r => r.node.id === id)?.node.locked }) },
    { id: 'create', label: 'Create Entity…', icon: <Plus size={13}/>, separator: true, disabled: !canCreate || busy, onSelect: () => setCreating(true) },
  ];

  const currentItems = useRef(menuItems);
  currentItems.current = menuItems;

  const groupingLabels: Record<HierarchyGrouping,string> = {
    scene: tr(locale,'Scene order'), type: tr(locale,'Type'), 'owner-type': tr(locale,'Owner → type'),
    ...Object.fromEntries((snapshot?.scene.groupings ?? []).map((title,i)=>['project:'+i,title])),
  };
  const groupLabel=tr(locale,'Group scene objects by');
  const toolbarProps = { projectPath: project ?? '', selectedIds: [...selectedSet] };
  return <div className="hier" onKeyDown={onKeyDown} onContextMenu={event => {
    const row = (event.target as Element).closest<HTMLElement>('[data-hierarchy-label]');
    const previewId=row?.dataset.previewId;
    if(project&&previewId){
      void lua.open(event,'hierarchy',row?.dataset.hierarchyLabel??'',[{id:'copy-ref',label:tr(locale,'Copy reference'),
        onSelect:()=>void copyText(previewId.slice('preview:'.length)).then(ok=>setStatus(tr(locale,ok?'Reference copied':'Cannot copy reference')))}]);
      return;
    }
    if (project && row) void lua.open(event, 'hierarchy', row.dataset.hierarchyLabel ?? '');
  }}>
    <StudioPart part="hierarchy.toolbar" props={toolbarProps}><div className="hier__toolbar">
      <label className="hier__search">
        <Search size={12} aria-hidden="true"/>
        <input ref={searchRef} type="search" placeholder="Search hierarchy…" title="Search by name, #map-id, t:type, p:player, owner:1 or is:hidden" aria-label="Search scene objects"
          value={search} onChange={event => setSearch(event.target.value)}
          onKeyDown={event => { if (event.key === 'Escape' && search) { event.stopPropagation(); setSearch(''); } }}/>
        {search && <button type="button" aria-label="Clear search" onClick={() => setSearch('')}><X size={11}/></button>}
      </label>
      {project && <label className="hier__grouping" data-grouped={grouping!=='scene'||undefined}
        title={groupLabel+' · '+(groupingLabels[grouping]??groupingLabels.scene)}>
        <ListTree size={15} aria-hidden="true"/>
        <StudioSelect value={grouping} aria-label={groupLabel} onChange={event=>{
          setGrouping(event.target.value as HierarchyGrouping);
          setCollapsed(new Set()); anchor.current=null; setDrop(null);
        }}>
          {Object.entries(groupingLabels).map(([id,title])=><option key={id} value={id}>{title}</option>)}
        </StudioSelect>
      </label>}
      {project && mapEntities && <StudioIconButton className="hier__tool" aria-label="Refresh preview"
        title="Refresh preview from project files" icon={<RefreshCw size={13}/>} onClick={()=>refreshGroups(v=>v+1)}/>}
      <StudioIconButton className="hier__tool" aria-label="Create entity" title="Create entity"
        icon={<Plus size={14}/>} disabled={busy || !canCreate} aria-expanded={creating}
        onClick={() => setCreating(value => !value)}/>
      <ExtensionSlot slot="hierarchy.toolbar" props={toolbarProps}/>
    </div></StudioPart>
    {project && mapEntities && <details className="hier__players">
      <summary>{tr(locale,'Record actions')}</summary>
      <label><input type="checkbox" checked={showGame} onChange={event=>setShowGame(event.target.checked)}/>{tr(locale,'Show game objects in Scene')}</label>
      <label><input type="checkbox" checked={autoRefresh} onChange={event=>setAutoRefresh(event.target.checked)}/>{tr(locale,'Auto refresh preview')}</label>
      <div>{areaToken&&<StudioButton size="sm" onClick={()=>setAreaToken('')}>{tr(locale,'Cancel')}</StudioButton>}
      {addRecords().map(action=><StudioButton key={action.id} disabled={action.disabled} size="sm" onClick={()=>action.onSelect?.()}>{action.label}</StudioButton>)}</div>
    </details>}
    {group>=0&&!paths&&!error&&<div className="hier__create" role="status">Reading preview…</div>}
    {creating && <form className="hier__create" onSubmit={event => { event.preventDefault(); create(); }}>
      <StudioSelect aria-label="Entity type" value={type} disabled={busy} onChange={event => setType(event.target.value)}>
        {catalog?.types.map(item => <option key={item.id} value={item.id}>{item.name || item.id}</option>)}
      </StudioSelect>
      <StudioButton type="submit" variant="primary" disabled={busy || !type}>Create</StudioButton>
      <StudioIconButton aria-label="Cancel" icon={<X size={13}/>} onClick={() => setCreating(false)}/>
    </form>}
    {recordEdit && recordEdit.epoch===scope?.epoch && recordEdit.revision===scope.revision &&
      <form className="hier__create" onSubmit={event=>{
        event.preventDefault();
        const value=recordEdit.value.trim();
        if(!busy&&!playing&&value){recordEdit.apply(value);setRecordEdit(null);}
      }}>
        <input className="au-input hier__name" autoFocus aria-label={tr(locale,'Rename')} value={recordEdit.value}
          onChange={event=>setRecordEdit({...recordEdit,value:event.target.value})}/>
        <StudioButton disabled={busy||playing||!recordEdit.value.trim()} type="submit">{tr(locale,'Rename')}</StudioButton>
        <StudioIconButton aria-label={tr(locale,'Cancel')} icon={<X size={13}/>} onClick={()=>setRecordEdit(null)}/>
      </form>}
    {status && <div className="hier__footer" role="status">{status}</div>}
    {error && <div className="hier__error" role="alert">{error}
      <button type="button" aria-label="Dismiss" onClick={() => setError('')}><X size={11}/></button></div>}
    <div ref={listRef} className="hier__list" role="listbox" aria-label="Scene objects" aria-multiselectable="true"
      onContextMenu={event => {
        if (!project || !(event.target === event.currentTarget || (event.target as Element).closest('.hier__empty'))) return;
        void lua.open(event, 'hierarchy', '', [{ id: 'create', label: 'Create Entity…', disabled: !canCreate || busy,
          onSelect: () => setCreating(true) },...addRecords()], 'Hierarchy actions');
      }}
      onMouseLeave={() => hover('')}
      onDragLeave={event => { if (!event.currentTarget.contains(event.relatedTarget as Node)) setDrop(null); }}>
      {!project && <p className="hier__empty">Open a project to see its scene objects.</p>}
      {project && matches.length === 0 && (!searching || (!players.length && !areas.length && !regions.length && !bodies.length && !scenario.length && !roads.length && !blocks.length)) && <p className="hier__empty">{search ? 'No matching objects.' : 'The scene is empty.'}</p>}
      {display.map(row => {
        if ('members' in row) {
          const documentMembers=[...new Set(row.members.filter(id=>entities.has(id)))];
          const members=documentMembers.map(id=>entities.get(id)!);
          const kind=members.length && members.every(n=>n.id.startsWith('entity:')&&n.kind===members[0].kind)?members[0].kind:undefined;
          const owner=row.group?.owner;
          const dynamic:StudioHierarchyGroup|undefined=!searching && documentMembers.length && documentMembers.every(editable) &&
            (!row.group?.type || catalog?.types.some(t=>t.id===row.group?.type))?row.group:undefined;
          const flags=dynamic?snapshot?.scene.hierarchyFlags?.find(f=>f.owner===dynamic.owner&&f.type===dynamic.type):undefined;
          const hidden=dynamic?!!flags?.hidden:members.every(n=>n.visible===false);
          const locked=dynamic?!!flags?.locked:members.every(n=>n.locked);
          const changeFlags=(change:{hidden?:boolean;locked?:boolean})=>{
            if(dynamic&&scope)void mutate(()=>invoke('studio.entityFlags',{scope,group:dynamic,...change}));
            else setFlags(documentMembers,change);
          };
          const label=owner!==undefined&&!row.group?.type?owners.find(item=>item.id===owner)?.name??row.label:row.label;
          const Chevron = row.collapsed ? ChevronRight : ChevronDown;
          return <div key={'group:'+row.key} className="hier__group" data-hierarchy-key={row.key} data-hierarchy-label={row.label} style={{paddingInlineStart:4+row.depth*12}}
            {...(owner!==undefined&&!row.group?.type?dropOwner(owner):{})}
            onContextMenu={event=>void lua.open(event,'hierarchy',row.label,groupItems(documentMembers,owner,kind),tr(locale,'Group actions'))}>
            <button type="button" aria-label={(row.collapsed?'Expand ':'Collapse ')+row.label} aria-expanded={!row.collapsed}
              onClick={() => toggleCollapsed(row.key)}><Chevron size={13}/></button>
            <button type="button" title={documentMembers.length?'Select '+documentMembers.length+' map objects':'Preview objects'} disabled={busy || !documentMembers.length}
              onClick={event => activate(event,async intent=>{anchor.current = visible.find(r=>r.node.id===documentMembers.at(-1) && r.occurrence?.startsWith(row.key.slice(0,-1)+','))?.occurrence ?? null; await selectIds(documentMembers,intent==='toggle'||intent==='extend'?'add':'replace');})}>
              <span>{label}</span><small>{row.members.length}</small>
            </button>
            {!!members.length&&scope&&!playing&&<>
              <StudioIconButton icon={hidden?<EyeOff size={13}/>:<Eye size={13}/>} disabled={busy}
                aria-label={tr(locale,hidden?'Show group':'Hide group')+' · '+label}
                title={tr(locale,hidden?'Show group':'Hide group')} onClick={()=>changeFlags({hidden:!hidden})}/>
              <StudioIconButton icon={locked?<Lock size={13}/>:<LockOpen size={13}/>} disabled={busy}
                aria-label={tr(locale,locked?'Unlock group':'Lock group')+' · '+label}
                title={tr(locale,locked?'Unlock group':'Lock group')} onClick={()=>changeFlags({locked:!locked})}/>
            </>}
            {scope && snapshot?.scene.mapRegions && <StudioIconButton icon={<Focus size={13}/>} disabled={busy}
              aria-label={'Show '+row.label+' group in Scene'} title="Show group in Scene"
              onClick={()=>void invoke('studio.viewportInput',{kind:'focusGroup',ids:row.members,scope}).catch(e=>setError(String(e)))}/>}
          </div>;
        }
        const {node, depth} = row;
        const Icon = kindIcon(node);
        const selected = selectedSet.has(node.id);
        const hidden = node.visible === false;
        const dragging=editable(node.id)&&!busy;
        const captured=connected&&dragging&&rename?.id!==node.id;
        const occurrence=row.occurrence ?? node.id;
        if(node.preview)return <HierarchyPreviewRow key={occurrence} occurrence={occurrence} onSelect={()=>void selectPreview(node.id)} selected={snapshot?.selectedPreviewIds?.includes(node.id)} node={node} depth={depth}
          childCount={row.children} collapsed={collapsed.has(node.id)} toggle={()=>toggleCollapsed(node.id)}/>;
        return <div key={occurrence} data-hierarchy-key={occurrence} data-occurrence={occurrence} data-id={node.id} data-nested-leaf={row.children===0 || undefined} role="option" aria-selected={selected} tabIndex={selected ? 0 : -1}
          className={'hier__row' + (selected ? ' is-selected' : '') + (node.id === selectedId ? ' is-primary' : '') +
            (node.id === hoverId ? ' is-hover' : '') + (hidden ? ' is-hidden' : '') +
            (drop?.id === node.id ? ' is-drop-' + drop.placement : '')}
          style={{ paddingInlineStart: 6 + depth * 12 }}
          draggable={dragging&&!captured}
          onPointerDown={captured?event=>{
            if((event.target as Element).closest('button,input'))return;
            dragReference(event,{
              source:DRAG_MIME,value:node.id,select:()=>click(event,node.id,occurrence),
              clear:()=>setDrop(null),
              over:(element,_x,y,end)=>{
                const row=element?.closest<HTMLElement>('.hier__row[data-id]');
                const targetId=row?.dataset.id;
                if(!canReorder||!row||!targetId||targetId===node.id||!editable(targetId)){setDrop(null);return}
                const r=row.getBoundingClientRect();
                const placement=y<r.top+r.height/2?'before':'after';
                if(end)void mutate(()=>invoke('studio.entityMove',{entityId:node.id,targetId,placement}));
                else setDrop(current=>current?.id===targetId&&current.placement===placement?current:{id:targetId,placement});
              }
            });
          }:undefined}
          onDragStart={event => { event.dataTransfer.setData(DRAG_MIME, node.id); event.dataTransfer.effectAllowed = 'copyMove'; }}
          onDragEnd={() => setDrop(null)}
          onDragOver={event => dragOver(event, node.id)}
          onDrop={event => onDrop(event, node.id)}
          onClick={event => {if(!captured||!event.detail)click(event, node.id, occurrence)}}
          onMouseEnter={() => hover(node.id)}
          onDoubleClick={() => void focus(node.id)}
          onContextMenu={event => { if (!selectedSet.has(node.id)) void select(node.id); void lua.open(event, 'hierarchy', node.name, () => currentItems.current(node.id), 'Entity actions'); }}>
          {!!row.children && <button type="button" className="hier__disclosure" aria-expanded={!collapsed.has(node.id)}
            aria-label={(collapsed.has(node.id)?'Expand ':'Collapse ')+node.name}
            onClick={event=>{event.stopPropagation();toggleCollapsed(node.id);}}>{collapsed.has(node.id)?<ChevronRight size={13}/>:<ChevronDown size={13}/>}</button>}
          <Icon size={12} className="hier__icon"/>
          {rename?.id === node.id && (editable(node.id)||renameTarget?.id===node.id) && scope && rename.epoch===scope.epoch && rename.revision===scope.revision ?
            <input className="au-input hier__name" aria-label={tr(locale,'Rename object')} autoFocus value={rename.value}
              onFocus={event => event.currentTarget.select()} onClick={event => event.stopPropagation()}
              onChange={event => setRename({ ...rename, value: event.target.value })}
              onBlur={() => setRename(null)} onKeyDown={event => {
                event.stopPropagation();
                if (event.key === 'Escape') setRename(null);
                if (event.key === 'Enter') {
                  event.preventDefault();
                  const value = rename.value.trim();
                  setRename(null);
                  if (value && editable(node.id)) void mutate(()=>invoke('studio.mapPropertiesSet',
                    {scope,changes:{renameEntity:{entityId:node.id,id:value}}}));
                  else if (value && value !== renameTarget?.name) void mutate(() => invoke('studio.setProperty',
                    { entityId: node.id, componentId: 'Entity', key: 'name', value }));
                }
              }}/> : <span className="hier__name" title={node.name}>{node.name}</span>}
          {node.kind && node.kind !== node.name && <span className="hier__kind">{node.kind}</span>}
          {peerSelection.get(node.id) && <span className="hier__peers" role="img"
            aria-label={'Selected by ' + peerSelection.get(node.id)!.map(m => m.name).join(', ')}
            title={'Selected by ' + peerSelection.get(node.id)!.map(m => m.name).join(', ')}>
            {peerSelection.get(node.id)!.slice(0, 3).map(m => <span key={m.actor} className="hier__peer" style={{ background: m.color }}/>)}
          </span>}
          <ExtensionSlot slot="hierarchy.row" props={{entityId: node.id, name: node.name, kind: node.kind ?? ''}}/>
          <button type="button" className={'hier__flag' + (hidden ? ' is-on' : '')} aria-label={hidden ? 'Show in Scene' : 'Hide in Scene'}
            title={hidden ? 'Hidden in Scene' : 'Hide in Scene'} disabled={busy}
            onClick={event => { event.stopPropagation(); setFlags(targets(node.id), { hidden: !hidden }); }}>
            {hidden ? <EyeOff size={11}/> : <Eye size={11}/>}</button>
          <button type="button" className={'hier__flag' + (node.locked ? ' is-on' : '')} aria-label={node.locked ? 'Unlock picking' : 'Lock picking'}
            title={node.locked ? 'Locked: not pickable in Scene' : 'Lock picking'} disabled={busy}
            onClick={event => { event.stopPropagation(); setFlags(targets(node.id), { locked: !node.locked }); }}>
            {node.locked ? <Lock size={11}/> : <LockOpen size={11}/>}</button>
        </div>;
      })}
    </div>
    {scope && !snapshot?.scene.worldSpace && (!searching || players.length > 0) && <details className="hier__players" open={searching || playersOpen}
      onToggle={event => { if (!searching) setPlayersOpen(event.currentTarget.open); }}>
      <summary>Map players</summary>
      {(playersOpen || searching) && players.map(({name,index}) => <StudioButton key={index} size="sm" disabled={busy}
          data-hierarchy-label={name} {...dropOwner(index)} {...recordInput({kind:'player',index,name})} onClick={() => selectRecord({kind:'player',index})}>
          {index} · {name}
        </StudioButton>)}
    </details>}
    {scope && !snapshot?.scene.worldSpace && (!searching || areas.length > 0) && <details className="hier__players" open={searching || areasOpen}
      onToggle={event => { if (!searching) setAreasOpen(event.currentTarget.open); }}>
      <summary>Map areas</summary>
      {(areasOpen || searching) && currentRecords && (areas.length ? areas.map(key =>
        <StudioButton key={key} size="sm" disabled={busy} data-hierarchy-label={key} {...recordInput({kind:'area',key})} onClick={() => selectRecord({kind:'area',key})}>{key}</StudioButton>)
        : <span>No named areas</span>)}
    </details>}
    {scope && snapshot?.scene.mapRegions && (!searching || regions.length > 0) && <details className="hier__players" open={searching || regionsOpen}
      onToggle={event => { if (!searching) setRegionsOpen(event.currentTarget.open); }}>
      <summary>Map regions</summary>
      {(regionsOpen || searching) && currentRegions && (regions.length ? regions.map(({letter,name,cells}) =>
        <StudioButton key={letter} size="sm" disabled={busy} data-hierarchy-label={name || letter} {...recordInput({kind:'region',key:letter})} onClick={()=>selectRecord({kind:'region',key:letter})}>
          {letter}{name && ' · '+name} ({cells})
        </StudioButton>) : <span>No named or painted regions</span>)}
    </details>}
    {scope && !snapshot?.scene.worldSpace && (!searching || blocks.length>0) && <details className="hier__players" open={searching || blocksOpen}
      onToggle={e=>{if(!searching)setBlocksOpen(e.currentTarget.open);}}>
      <summary>Additional map blocks</summary>
      {(searching || blocksOpen) && blocks.map(({key,children})=><div key={key}>
        <StudioButton size="sm" disabled={busy} data-hierarchy-label={key} onClick={()=>selectRecord({kind:'block',key})}>{key}</StudioButton>
        {!!children.length && <details open={searching || undefined}><summary>Entries ({children.length})</summary>
          {children.map(({name,index})=><StudioButton key={index} size="sm" disabled={busy}
            data-hierarchy-label={name} {...recordInput({kind:'block',key,index})} onClick={()=>selectRecord({kind:'block',key,index})}>{name}</StudioButton>)}</details>}
      </div>)}
      {blocksOpen && !searching && currentRecords && !blocks.length && <span>No additional blocks</span>}
    </details>}
    {scope && snapshot?.scene.mapRegions && (!searching || roads.length>0) && <details className="hier__players" open={searching || roadsOpen}
      onToggle={event=>{if(!searching)setRoadsOpen(event.currentTarget.open);}}>
      <summary>Movement roads</summary>
      {(searching || roadsOpen) && roads.map(({index,name})=><StudioButton key={index} size="sm" disabled={busy}
        data-hierarchy-label={name} {...recordInput({kind:'road',index,name})} onClick={()=>selectRecord({kind:'road',index})}>{name}</StudioButton>)}
      {roadsOpen && !searching && currentRecords && !roads.length && <span>No movement roads</span>}
    </details>}
    {scope && !snapshot?.scene.worldSpace && (!searching || scenario.length>0) && <details className="hier__players" open={searching || scenarioOpen}
      onToggle={event=>{if(!searching)setScenarioOpen(event.currentTarget.open);}}>
      <summary>Waves and triggers</summary>
      {(searching || scenarioOpen) && scenario.map(({kind,index,name})=><StudioButton key={kind+index} size="sm" disabled={busy}
        data-hierarchy-label={name} {...recordInput({kind,index,name})} onClick={()=>selectRecord({kind,index})}>{name}</StudioButton>)}
      {scenarioOpen && !searching && currentRecords && !scenario.length && <span>No waves or triggers</span>}
    </details>}
    {planetary && (!searching || bodies.length > 0) && <details className="hier__players" open={searching || surfacesOpen}
      onToggle={event=>{if(!searching)setSurfacesOpen(event.currentTarget.open);}}>
      <summary>Celestial bodies</summary>
      {(surfacesOpen || searching) && currentRecords && <>
        {!searching && <StudioButton size="sm" disabled={busy} onClick={()=>showSurface('')}>Follow entity selection</StudioButton>}
        {bodies.map(({id,faceSize})=><div key={id}>
          <StudioButton size="sm" disabled={busy} data-hierarchy-label={id} onClick={()=>selectRecord({kind:'body',key:id})}>
            {id} · {faceSize ? faceSize+' × '+faceSize+' per face' : 'No surface'}
          </StudioButton>
          {faceSize>0 && <StudioIconButton aria-label={'Show '+id+' in Scene'} title={'Show '+id+' in Scene'} disabled={busy}
            icon={<Focus size={13}/>} onClick={()=>showSurface(id)}/>}
        </div>)}
      </>}
    </details>}
    <div className="hier__footer">{search ? `${matches.length} / ${allRows.length}` : allRows.length} objects{preview.length>0 && ` · ${preview.length} preview`}{selectedSet.size > 1 ? ` · ${selectedSet.size} selected` : ''}</div>
    {lua.popup}
  </div>;
}
