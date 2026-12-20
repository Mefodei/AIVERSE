import type { StudioMethod, StudioParams, StudioResult, StudioSnapshot } from './types';
import { mockBuildPanel, mockCloudBuildOp } from './mockCloudBuild.ts';
import { webCollabInvoke } from './collab/webCollabMock.ts';

let snapshot: StudioSnapshot = {
  project: { name: 'AIVERSE Demo', path: 'DEMO / no native project', dirty: false },
  scene: {
    name: 'Sample scene',
    entities: [
      { id: 'root', name: 'Environment', kind: 'Group', visible: true },
      { id: 'sun', name: 'Directional Light', kind: 'Light', parentId: 'root', visible: true },
      { id: 'terrain', name: 'Terrain', kind: 'Mesh', parentId: 'root', visible: true },
      { id: 'camera', name: 'Main Camera', kind: 'Camera', visible: true },
      { id: 'player', name: 'Player', kind: 'Entity', visible: true }
    ]
  },
  selectedId: 'camera',
  properties: [], // Project the selected fields only when returning a snapshot.
  logs: [{ level: 'info', text: 'HTML5 Studio preview loaded — native engine is not connected.', time: 'preview' }],
  mode: 'edit',
  history: { canUndo: false, canRedo: false }
};
let entityFields = new Map<string, StudioSnapshot['properties']>();
const fieldsFor = (id: string): StudioSnapshot['properties'] => {
  const cached = entityFields.get(id);
  if (cached) return cached;
  const entity = snapshot.scene.entities.find(item => item.id === id);
  if (!entity) throw Error('Unknown entity: ' + id);
  const fields: StudioSnapshot['properties'] = [
    { key: 'name', label: 'Name', type: 'text', value: entity.name },
    { key: 'x', label: 'Position X', type: 'number', value: 0 },
    { key: 'y', label: 'Position Y', type: 'number', value: id === 'camera' ? 3 : 0 },
    { key: 'z', label: 'Position Z', type: 'number', value: id === 'camera' ? -6 : 0 },
  ];
  // Match the native map entity transform in StudioSession::inspectorFor.
  for (const axis of ['X','Y','Z']) {
    fields.push({key:'rotation'+axis, label:'Rotation '+axis, type:'number', value:0,
      min:-360000, max:360000, step:1, description:'Rotation '+axis+' (°)'});
  }
  for (const axis of ['X','Y','Z']) {
    fields.push({key:'scale'+axis, label:'Scale '+axis, type:'number', value:1, min:0.001, max:10000});
  }
  fields.push({key:'enabled', label:'Enabled', type:'boolean', value:true});
  entityFields.set(id, fields);
  return fields;
};
// DEMO inspector: the demo has no document components, only these fields.
const demoInspector = (id: string): NonNullable<StudioSnapshot['inspector']> => {
  const entity = snapshot.scene.entities.find(item => item.id === id);
  if (!entity) throw Error('Unknown entity: ' + id);
  const fields = fieldsFor(id);
  const transform = fields.filter(field=>field.key!=='name' && field.key!=='enabled');
  return { id, name: entity.name, kind: entity.kind, nameEditable: true,
    enabled: fields.find(field=>field.key==='enabled')?.value === true,
    components: [{ id:'Transform', title:'Transform', properties:structuredClone(transform) }] };
};
// Keep inactive and pinned entities in the same history entry as the selection.
const checkpoint = () => structuredClone({snapshot, entityFields});
type DemoState = ReturnType<typeof checkpoint>;
const undoStack: DemoState[] = [];
const redoStack: DemoState[] = [];

// Public overload preserves method -> parameter -> result correlation.
// Implementation uses the union of valid method results, since TypeScript
 // cannot narrow generic M through a runtime method comparison.
export function mockInvoke<M extends StudioMethod>(method: M, params: StudioParams[M]): Promise<StudioResult[M]>;
export async function mockInvoke(method: StudioMethod, params: StudioParams[StudioMethod]): Promise<StudioResult[StudioMethod]> {
  // Browser participant of a collaborative session (docs/collab.md, C10): collab methods, and the scene while joined.
  const web = webCollabInvoke(method, params);
  if (web !== undefined) return web as StudioResult[StudioMethod];
  if(method.startsWith('studio.previewSession.')||method==='studio.previewPackage.openInstalled')throw new Error('Native Studio preview is unavailable in browser demo mode');
  if (method === 'studio.worldProcessDiagnostics') return {active:false} as StudioResult['studio.worldProcessDiagnostics'];
  if (method === 'studio.evolveState') return {active:false,regions:[]} as StudioResult['studio.evolveState'];
  if (method === 'studio.evolveLayer') return {layer: (params as StudioParams['studio.evolveLayer']).layer ?? 'combined',live:(params as StudioParams['studio.evolveLayer']).live??false,granularCellCm:(params as StudioParams['studio.evolveLayer']).granularCellCm??0,liveGravity:(params as StudioParams['studio.evolveLayer']).liveGravity??false,aetherLayer:(params as StudioParams['studio.evolveLayer']).aetherLayer??'off',liveFracture:(params as StudioParams['studio.evolveLayer']).liveFracture??false,liveMorph:(params as StudioParams['studio.evolveLayer']).liveMorph??false,liveEcho:(params as StudioParams['studio.evolveLayer']).liveEcho??false,liveCrowd:(params as StudioParams['studio.evolveLayer']).liveCrowd??false,liveCircuit:(params as StudioParams['studio.evolveLayer']).liveCircuit??false,liveSociety:(params as StudioParams['studio.evolveLayer']).liveSociety??false,liveForest:(params as StudioParams['studio.evolveLayer']).liveForest??false} as StudioResult['studio.evolveLayer'];
  if (method === 'studio.worldProcessAreaPreview' ||
      method === 'studio.worldProcessGroupPivot' ||
      method === 'studio.worldProcessAreaBatchResize')
    throw Error('EVOLVE group authoring requires the native AIVERSE host');
  if (method === 'studio.gameEntities') return {active:false,epoch:'0',tick:0,rows:[],total:0};
  if (method === 'studio.gameSelectEntity' || method === 'studio.gameInspect') throw Error('Runtime inspection requires native gameplay');
  if (method === 'studio.gameDevices') return [];
  if (method === 'studio.uiAutomation') { // browser demo: keep the last report for page scripts and tests
    (window as unknown as {__aiverseUiAutomation?:unknown}).__aiverseUiAutomation = params;
    return {ok:true} as StudioResult['studio.uiAutomation'];
  }
  if (method === 'studio.markupHistory') throw Error('MARKUP history requires native Studio');
  if (method === 'studio.gameMarkup' || method === 'studio.sceneMarkup') throw Error('MARKUP requires a native viewport');
  if (method === 'studio.gameState') return {device:{id:'none',landscape:true,safeArea:true,width:0,height:0,touch:false},paused:false,canControl:false,canStep:false,active:false,loading:false,progress:0,inMatch:false,tick:0,error:''};
  if (method === 'studio.legacyCameraBookmarks') return [];
  if (method === 'studio.placeGroup') {
    if ((params as StudioParams['studio.placeGroup']).action !== 'status') throw new Error('Open desktop Studio to run Place.');
    return {generation:'0',state:'idle',port:0,error:'',scenes:[],scene:'',previousProject:false,lifetime:'0'};
  }
  if (method === 'studio.networkPlay' || method === 'studio.gameStart' || method === 'studio.gameStop' || method === 'studio.gameControl' || method === 'studio.gameDevice') throw Error('Play requires the native AIVERSE host');
  if (method === 'studio.cavernsGraphInspect') throw Error('Caverns graph inspection requires native Studio');
  if (method === 'studio.project') return {maps: [], currentMap: '', canCreateMap: false, maxMapSize: 0};
  if (method === 'studio.newMap' || method === 'studio.openMap' || method === 'studio.saveAs')
    throw Error('Document operations require a native project');
  if (method === 'studio.hierarchyGroups') return {pending:false,paths:{}};
  if (method === 'studio.entityCatalog') return {types: [], mapEntities: false};
  if (method === 'studio.entityCreate' || method === 'studio.entityDelete' || method === 'studio.entityDuplicate')
    throw Error('Entity authoring requires a native project');
  if (method === 'studio.facialRigList')return {rigs: []};
  if (method === 'studio.facialRigGet' || method === 'studio.facialRigSave')
    throw Error('Facial Rig project files require the native AIVERSE host');
  if (method === 'studio.facialRigValidate') {
    // Browser demo never claims native compile/model/morph verification.
    throw Error('Facial Rig native validation requires the AIVERSE host');
  }
  if (method === 'studio.materials') {
    return { library: {} };
  }
  if (method === 'studio.shaderGraphCatalog') return {nodes:[]};
  if (method === 'studio.shaderGraphs') return {graphs:[]};
  if(method==='studio.shaderGraphPreview')throw new Error('Open the native Studio for GPU preview');
  if (method === 'studio.shaderGraphGet' || method === 'studio.shaderGraphValidate' ||
      method === 'studio.shaderGraphSave')
    throw Error('Shader Graph documents require a native project');
  if (method === 'studio.materialPreview') {
    throw Error('GPU material preview requires the native AIVERSE host');
  }
  if (method === 'studio.materialPublicationQuarantine' || method === 'studio.materialPublicationRestore' || method === 'studio.materialPublicationRetry' || method === 'studio.materialPublicationRepair' || method === 'studio.materialPublicationFinalize' || method === 'studio.materialPublicationRollbackPreview' || method === 'studio.materialPublicationRollbackEmpty') throw Error('Recovery requires a native project');
  if (method === 'studio.materialsToFiles' || method === 'studio.materialPatch' || method === 'studio.materialCreate') {
    throw Error('Editing materials requires the native AIVERSE host');
  }
  if(method==='studio.wind'){
    const curve=(f:(t:number)=>number)=>Array.from({length:32},(_,i)=>Math.round(f(i/31)*1000)/1000);
    return {settings:{enabled:true,speed:6,direction:0,gust:.35,scale:.035,debug:'off'},
      library:{masks:[{name:'trunk',index:2,samples:curve(t=>t<.25?t*.12:t<.6?.03+(t-.25)*.77:.3+(t-.6)*1.75)},
        {name:'branch',index:3,samples:curve(t=>t*t)},{name:'leaf',index:5,samples:curve(t=>Math.min(1,.5+t*.5))}],
        profiles:[],uniqueMasks:8,warnings:[]},scene:{}} as StudioResult['studio.wind'];
  }
  if(method==='studio.windSet')throw Error('Wind preview requires the native host');
  if(method==='studio.nereidFlow')return {surfaces:[],computed:[]};
  if(method==='studio.nereidFlowSet')throw Error('NEREID flow editing requires the native host');
  if (method === 'studio.renderLighting') return { version: 1, indirect: 'off', direct: 'legacy', quality: 'high', probes: 8, layers: 4, spacing: 4, samples: 32, distance: 32, cpuBudgetMs: 2 } as StudioResult['studio.renderLighting'];
  if (method === 'studio.renderLightingSet') throw new Error('Open the native Studio to edit lighting');
  if (method === 'studio.lighting') {
    return { lighting: null, lights: [] };
  }
  if (method === 'studio.lightingSet' || method === 'studio.lightAdd' ||
      method === 'studio.lightUpdate' || method === 'studio.lightDelete') {
    throw Error('Editing map lights requires the native AIVERSE host');
  }
  if (method === 'studio.assetByGuid' || method === 'studio.assetMetaPatch' ||
      method === 'studio.assetFolderCreate' || method === 'studio.assetDelete' ||
      method === 'studio.assetHistoryResetReview' || method === 'studio.assetHistoryResetApply' || method === 'studio.assetRecoveryQuota' || method === 'studio.assetTrashBatchReview' || method === 'studio.assetTrashBatchApply' || method === 'studio.assetTrashList' || method === 'studio.assetTrashReview' || method === 'studio.assetTrashApply' ||
      method === 'studio.assetMovePreview' || method === 'studio.assetImportPreview' ||
      method === 'studio.assetTransferCommit' || method === 'studio.spectraPackageChoose') {
    throw Error('Project asset operations require the native AIVERSE host');
  }
  if (method === 'studio.assetDependencyPage') throw new Error('Dependency pages require a native project');
  if (method === 'studio.assetReferences') {
    // Demo cannot inspect an actual project's materials/rules.
    return [];
  }
  if (method === 'studio.buildingSurfacePreview') throw Error('Native procedural texture preview unavailable in mock');
  if (method === 'studio.buildingCatalog') return {styles: []} as StudioResult['studio.buildingCatalog'];
  if (method === 'studio.buildingRecipes')
    return {recipes: []} as StudioResult['studio.buildingRecipes'];
  if (method === 'studio.buildingReadRecipe')
    throw new Error('Opening project building recipes requires native AIVERSE Studio');
  if (method === 'studio.buildingStaleMaterials')
    return {stale: []} as StudioResult['studio.buildingStaleMaterials'];
  if (method === 'studio.buildingPreview' || method === 'studio.bridgePreview' ||
      method === 'studio.buildingPreviewStop' || method === 'studio.buildingPreviewView')
    throw new Error('Interactive building 3D preview requires native AIVERSE Studio');
  if (method === 'studio.buildingRegenerate')
    throw new Error('Regenerating building assets requires native AIVERSE Studio');
  if (method === 'studio.buildingGraphOverlay') throw Error('Native graph overlay unavailable in mock');
  if (method === 'studio.buildingTextureProvenance') throw Error('Native texture provenance unavailable in mock');
  if (method === 'studio.buildingInspect' || method === 'studio.buildingGenerate' || method === 'studio.bridgeGenerate')
    throw new Error('Generated building meshes require native AIVERSE Studio');
  if (method === 'studio.assets') {
    // Empty DEMO catalog: never imply that mock file names exist in the user project.
    return { files: [], folders: [], root: 'content' };
  }
  if (method === 'studio.viewportRect' || method === 'studio.viewportInput') {
    return { ok: true }; // Browser preview has no native surface.
  }
  if (method === 'studio.planetForest') return {available:false,mapPath:'',revision:'0',moduleEnabled:false,physicsRequested:false,override:false,forest:null,catalog:null,markers:[]};
  if (method === 'studio.planetSceneBody') throw new Error('Native Scene required');
  if (method === 'studio.physisNature') {
    if ((params as StudioParams['studio.physisNature']).action === 'view') return {active:false};
    throw new Error('Open desktop Studio to simulate the current map.');
  }
  if (method === 'studio.physisRemoteFields') return {available:false,status:'Offline',message:'Open the map in desktop Studio to use a project connection.',canRefresh:false,canRetry:false,connectionVersion:'',mapRevision:'',remoteRevision:'',requestId:''};
  if (method === 'studio.physisFieldEdit') return {available:false,status:'Offline',message:'Open the map in desktop Studio to apply fields.'};
  if (method === 'studio.physisLive') return {active:false};
  if (method === 'studio.planetForestLive') return {active:false};
  if (method === 'studio.planetForestArm' || method === 'studio.planetForestPlant' || method === 'studio.planetForestMove') throw new Error('Scene planting requires native Studio');
  if (method === 'studio.planetForestSet') throw new Error('Open the native Studio to edit a planetary forest');
  if (method === 'studio.rules') return { acquireOrder: 'nearest', types: { soldier: { name: 'Soldier', health: { max: 60 }, move: { speed: 2.5 }, sight: 7, cost: { gold: 50, time: 10 }, weapons: [{ id: 'sword', damage: 6, range: 1, cooldown: 1 }] } },
    resolved: { soldier: { name: 'Soldier', health: { max: 60 }, move: { speed: 2.5, radius: 0.4 }, sight: 7, cost: { gold: 50, time: 10 }, weapons: [{ id: 'sword', damage: 6, range: 1, cooldown: 1 }] } },
    resources: ['gold'], summary: [], dirty: false } as StudioResult['studio.rules'];
  if (method === 'studio.rulesDocument' || method === 'studio.rulesDocumentSave' || method === 'studio.rulesSet') throw new Error('Open the native Studio to edit rules');
  // The browser preview has a single window: panels stay docked.
  if (method === 'studio.windowOpen') return { opened: false } as StudioResult['studio.windowOpen'];
  if (method === 'studio.windowClose') return { closed: false } as StudioResult['studio.windowClose'];
  if (method === 'studio.windowBroadcast') return { ok: true } as StudioResult['studio.windowBroadcast'];
  if (method === 'studio.windowTitle') return { ok: true } as StudioResult['studio.windowTitle'];
  if (method === 'studio.buildInfo' || method === 'studio.buildLog' || method === 'studio.buildToolchain' || method === 'studio.buildEstimate')
    return mockBuildPanel(method, snapshot.project.path) as StudioResult[typeof method];
  if (method.startsWith('studio.build')) throw new Error('Builds run in the native Studio');
  if (method === 'studio.assetThumbnail') return { none: true } as StudioResult['studio.assetThumbnail'];
  if (method === 'studio.assetUsage') return { unused: [], mentions: [] } as StudioResult['studio.assetUsage'];
  if (method === 'studio.wizardDictation') return { supported: false, phase: 'idle' };
  if (method.startsWith('studio.wizard')) throw new Error('Open the desktop Studio to use the installed game templates');
  if (method === 'studio.hubForget') return {};
  if (method === 'studio.hub') return { recent: [], templates: [{ id: 'empty', name: 'Empty', description: '', genre: '', maps: 1 }], defaultLocation: '~/AiverseProjects' } as StudioResult['studio.hub'];
  if (method === 'studio.hubTemplates') return { templates: [
    { id: 'pkg:skirmish', name: 'Iron and Gold', description: 'Classic base building in the style of Warcraft and Red Alert: base, army, towers.', genre: 'game', maps: 4, source: 'catalog', official: true, version: '1.0.0', size: 1400000 },
    { id: 'pkg:community-arena', name: 'Community Arena', description: 'A template from the catalog community.', genre: 'game', maps: 1, source: 'catalog', official: false, version: '0.2.0', size: 2600000 },
  ] } as StudioResult['studio.hubTemplates'];
  if (method === 'studio.animationRuntime') return [];
  if (method === 'studio.hubOpen' || method === 'studio.hubCreate') throw new Error('Open the native Studio');
  if (method === 'studio.ops') return { panel: String((params as { panel?: string })?.panel ?? ''), ops: [] } as StudioResult['studio.ops'];
  if (method === 'studio.op' && String((params as { op?: string })?.op ?? '').startsWith('cloud_build_')) return mockCloudBuildOp(params as StudioParams['studio.op']) as StudioResult['studio.op'];
  if (method === 'studio.op' && String((params as { op?: string })?.op ?? '').match(/^(package_|pack_)/)) return mockPackageOp(params as StudioParams['studio.op']) as StudioResult['studio.op'];
  if (method === 'studio.op' || method === 'studio.inputConflicts' || method === 'studio.inputGet' || method === 'studio.inputSet' || method === 'studio.assetAudit' ||
    method === 'studio.agentInfo' || method === 'studio.agentHistoryStep' || method === 'studio.agentUndoAll' || method === 'studio.agentBatchPreview' || method === 'studio.agentBatchApply' || method === 'studio.sceneBrush' || method === 'studio.splineEdit' || method === 'studio.stats' || method === 'studio.gpuStats' || method === 'studio.keepPlayChanges' || method === 'studio.extensions' || method === 'studio.extensionAction' || method === 'studio.extensionCreate' || method === 'studio.attachmentsGet' || method === 'studio.attachmentsSet' || method === 'studio.agentStart' || method === 'studio.agentStop' || method === 'studio.agentReset')
    throw new Error('Open the native Studio');
  if (method === 'studio.history') return { steps: [], position: 0 } as StudioResult['studio.history'];
  if (method === 'studio.projectHistory') return { scope:'project', steps:[], position:0, version:'', strokeActive:false, canUndo:false, canRedo:false, bytes:0, maxBytes:16777216, maxSteps:64, blockedReason:'Project history requires the native Studio' };
  if (method === 'studio.assetHistory') return { scope:'assets', steps:[], position:0, version:'', strokeActive:false, canUndo:false, canRedo:false, bytes:0, maxBytes:16777216, maxSteps:64, blockedReason:'Asset history requires the native Studio' };
  if (method === 'studio.assetHistoryStep' || method === 'studio.projectHistoryStep' || method === 'studio.historyJump' || method === 'studio.entitiesAlign') throw new Error('Open the native Studio');
  if (method === 'studio.componentCatalog') return [
    { id: 'MeshRenderer', title: 'Mesh Renderer', group: 'Rendering', hint: 'Model and material slots', action: 'native', available: false, reason: 'Already on this entity' },
    { id: 'Light', title: 'Point Light', group: 'Rendering', hint: 'Adds a light entity at this position', action: 'light', available: true },
  ] as StudioResult['studio.componentCatalog'];
  if (method === 'studio.componentAdd' || method === 'studio.componentRemove' || method === 'studio.setProperties')
    throw new Error('Open the native Studio to change components');
  if (method === 'studio.inspect') {
    return demoInspector((params as StudioParams['studio.inspect']).entityId);
  }
  if (method === 'studio.propertiesFor') {
    const id = (params as StudioParams['studio.propertiesFor']).entityId;
    return structuredClone(fieldsFor(id));
  }
  if (method === 'studio.select') {
    const select = params as StudioParams['studio.select'];
    if ('previewRef' in select) throw Error('Unknown preview reference');
    const id = select.ids?.length ? select.ids[select.ids.length - 1] : select.id ?? null;
    if (id !== null && !snapshot.scene.entities.some(entity => entity.id === id)) throw Error('Unknown entity: ' + id);
    snapshot.selectedIds = id === null ? [] : select.ids?.length ? [...select.ids] : [id];
    snapshot.selectedId = id;
  } else if (method === 'studio.openProject') {
    throw Error('Opening projects requires the native AIVERSE host');
  } else if (method === 'studio.save') {
    throw Error('Saving a project requires the native AIVERSE host');
  } else if (method === 'studio.undo') {
    if (!undoStack.length) throw Error('Nothing to undo');
    redoStack.push(checkpoint());
    ({snapshot,entityFields} = undoStack.pop()!);
  } else if (method === 'studio.redo') {
    if (!redoStack.length) throw Error('Nothing to redo');
    undoStack.push(checkpoint());
    ({snapshot,entityFields} = redoStack.pop()!);
  } else if (method === 'studio.setProperty') {
    const { entityId, key, value } = params as StudioParams['studio.setProperty'];
    const target = fieldsFor(entityId);
    const property = target.find(p => p.key === key);
    if (!property) throw Error('Unknown property: ' + key);
    if (typeof value !== property.type.replace('text', 'string').replace('number', 'number').replace('boolean', 'boolean')) {
      throw Error('Property type mismatch');
    }
    undoStack.push(checkpoint());
    redoStack.length = 0;
    property.value = value;
    if (key === 'name') {
      const entity = snapshot.scene.entities.find(e => e.id === entityId);
      if (entity) entity.name = String(value);
    }
    snapshot.project.dirty = true;
  } else if (method === 'studio.entityMove') {
    const { entityId, targetId, placement } = params as StudioParams['studio.entityMove'];
    const list = snapshot.scene.entities;
    const from = list.findIndex(e => e.id === entityId);
    if (from < 0) throw Error('Unknown entity: ' + entityId);
    undoStack.push(checkpoint()); redoStack.length = 0;
    const [moved] = list.splice(from, 1);
    let to = targetId ? list.findIndex(e => e.id === targetId) : list.length;
    if (to < 0) to = list.length; else if (targetId && placement === 'after') to += 1;
    list.splice(to, 0, moved);
    snapshot.selectedId = entityId;
  } else if (method !== 'studio.snapshot') {
    throw Error('Unsupported operation');
  }
  const result = structuredClone(snapshot);
  result.history = {canUndo:undoStack.length>0, canRedo:redoStack.length>0};
  if (result.selectedId) {
    result.properties = structuredClone(fieldsFor(result.selectedId));
    result.inspector = demoInspector(result.selectedId);
  }
  return result;
}

// The published VIVID actors pack (AIVERSE-PACKAGES characters/vivid-actors), installed in the demo project.
const VIVID_ACTORS = {"id": "vivid-actors", "kind": "content", "category": "characters", "title": "VIVID actors", "title-ru": "Актёры VIVID", "latest": "1.0.0", "size": 170408498, "cached": false, "summary": "14 people (7 women, 7 men) as animated full-body actors (MakeHuman CC0 skeleton, expressions, teeth, casual suit and shoes), six hairstyles each, with a ready look per person.", "summary-ru": "14 человек (7 женщин, 7 мужчин): анимируемые актёры в полный рост (скелет, выражения, зубы, костюм и обувь MakeHuman CC0), по шесть причёсок, у каждого готовый облик.", "license": "CC0-1.0", "minEngine": "4.1.0", "install": {"mount": "content/packs/vivid-actors"}, "versions": {"1.0.0": {"size": 170408498}}, "previews": ["https://raw.githubusercontent.com/chromealex/AIVERSE-PACKAGES/main/characters/vivid-actors/preview.jpg", "https://raw.githubusercontent.com/chromealex/AIVERSE-PACKAGES/main/characters/vivid-actors/preview-2.jpg"], "counts": {"looks": 14, "models": 86}, "author": {"github": "chromealex", "name": "AIVERSE", "verified": true}, "provides": {"looks": [{"id": "ama", "title": "Ama", "title-ru": "Ама"}, {"id": "zuri", "title": "Zuri", "title-ru": "Зури"}, {"id": "iris", "title": "Iris", "title-ru": "Ирис"}, {"id": "leila", "title": "Leila", "title-ru": "Лейла"}, {"id": "mira", "title": "Mira", "title-ru": "Мира"}, {"id": "yuna", "title": "Yuna", "title-ru": "Юна"}, {"id": "sol", "title": "Sol", "title-ru": "Соль"}, {"id": "kofi", "title": "Kofi", "title-ru": "Кофи"}, {"id": "dawit", "title": "Dawit", "title-ru": "Давит"}, {"id": "luca", "title": "Luca", "title-ru": "Лука"}, {"id": "omar", "title": "Omar", "title-ru": "Омар"}, {"id": "arjun", "title": "Arjun", "title-ru": "Арджун"}, {"id": "ren", "title": "Ren", "title-ru": "Рэн"}, {"id": "mateo", "title": "Mateo", "title-ru": "Матео"}]}};
const mockPackItems = () => VIVID_ACTORS.provides.looks.map(l => ({ ...l, pack: 'vivid-actors', packVersion: '1.0.0', type: 'looks',
  path: `content/packs/vivid-actors/looks/${l.id}.json`, present: true }));

/** Browser demo of the Catalog panel: two catalog packages, one installed (the native Studio runs aiverse_pkg.py). */
function mockPackageOp({ op, params }: StudioParams['studio.op']): StudioResult['studio.op'] {
  const packs = [
    { id: 'terraweave-trees', kind: 'content', category: 'models', title: 'TerraWeave trees', latest: '1.0.0', size: 8504568, cached: false,
      summary: 'Ten tree species from the TerraWeave Arbor generator, three LODs each.', license: 'MIT', minEngine: '3.1.0',
      install: { mount: 'models/terraweave/trees' }, dependencies: { 'vegetation-pbr': '^1.0' }, versions: { '1.0.0': { size: 8504568 } } },
    { id: 'terrain-pbr', kind: 'content', category: 'materials', title: 'Terrain PBR materials', latest: '1.0.0', size: 82512081, cached: true,
      summary: '14 seamless 1024² terrain PBR materials.', license: 'MIT', minEngine: '2.2.0',
      install: { mount: 'materials/terrain' }, versions: { '1.0.0': { size: 82512081 } } },
    VIVID_ACTORS,
  ];
  let result: unknown;
  if (op === 'package_search') result = packs.filter(p => !params.category || p.category === params.category);
  else if (op === 'package_info') result = packs.find(p => p.id === params.id);
  else if (op === 'package_status') result = { packages: [{ id: 'terrain-pbr', wanted: '^1.0.0', locked: '1.0.0', files: 130, missing: 0, changed: 0 },
    { id: 'vivid-actors', wanted: '^1.0.0', locked: '1.0.0', files: 395, missing: 0, changed: 0 }], mismatch: 0 };
  else if (op === 'pack_assets') result = { packs: [{ id: 'vivid-actors', version: '1.0.0', mount: 'content/packs/vivid-actors', category: 'characters' }],
    items: mockPackItems().filter(i => !params.pack || i.pack === params.pack) };
  else throw new Error('Open the native Studio to install packages');
  return { op, result, changed: false };
}
