export type NatureOpenRequest={epoch:string;source:'map'|'game'};
export type NatureOpenRoute={request:NatureOpenRequest;consume:()=>void};
type Ring={kind:string;x:number;z:number;radius:number};
export type StudioPhysisGrid={requestedMeters:number;shoreSand:number;humidity:number;mapAvailable:boolean;meters:number;width:number;height:number;baseHumidity:number};
export type StudioPhysisFrame={active:true;runtimeEpoch?:string;canShowNature?:boolean;tick:number;width:number;height:number;stride:number;originX:number;originZ:number;available:number;values:(number|null)[];colors:number[];rings:Ring[];presentation?:{fieldOverlay?:boolean;overlayRadius?:number;overlayStride?:number;overlayAlpha?:number;overlayVolumes?:boolean;quality:number;volume:number;igniteOnClick:boolean;forest?:boolean;forestMask?:string;treeGeometry?:string;hierarchical?:boolean;horizon?:boolean;lodScale?:number;grass:boolean;flames:boolean;sound:boolean;tick?:number;patches?:number;particles?:number;voices?:number};previewGrid?:StudioPhysisGrid;previewWind?:{speed:number;direction:number};cell?:StudioPhysisCell};
export type StudioPhysisCell={active:boolean;available:boolean;tick:number;wind:number[];gravity:number[]};
export interface NereidFlowSurface {id:number;kind?:string;shape?:string;flow?:number[];grade?:{automaticCurrent?:boolean;slopeDegrees?:number;downhillHeadingDegrees?:number;responseSeconds?:number;maxSpeed?:number;origin?:number[]}}
export type WindDebugView = 'off'|'parts'|'depth'|'weight'|'skeleton';
export interface WindSettings {enabled:boolean;speed:number;direction:number;gust:number;scale:number;debug:WindDebugView}
export interface WindMask {name:string;index:number;samples:number[]}
export interface WindProfileLevel {mask:string;stiffness:number;flex:number}
export interface WindState {settings:WindSettings;library:{masks:WindMask[];profiles:Array<{name:string;levels:WindProfileLevel[]}>;uniqueMasks:number;warnings:string[]};scene:{riggedInstances?:number;riggedParts?:number;models?:number}}
export interface NereidFlowState {surfaces:NereidFlowSurface[];computed?:Array<{id:number;flow:number[]}>}
export interface NereidFlowInput {id:number;mode:'automatic'|'manual';slopeDegrees:number;downhillHeadingDegrees:number;responseSeconds:number;maxSpeed:number;flow:number[]}
export type { PropertyType } from './propertyLogic';
export type { FacialRigDocument, FacialRigList, FacialRigResult, FacialRigValidation } from './panels/facialRigSchema';

// Native asset GUID and staged facial inputs; NOT a GPU preview result.
export interface StudioFacialPreviewBinding {
  bound: boolean;
  clips?: string[]; // animation clips of the shown model
  baseHeight?: number; // bind-pose height of the shown model, metres
  ruler?: boolean;
  compare?: boolean; tryOn?: boolean;
  guid: string;
  path: string; // content-relative path, resolved by native AssetCatalog
  revision: number; // binding epoch, must match control updates
  values: Record<string,number>;
  vectors: Record<string,[number,number,number]>;
  runtimeReady: boolean; // set only after an actual native Metal Renderer3D frame
  runtimeVerified: false; // GPU pixels/backends have not passed native QA
  rendererChannelCapacity: number;
  reason: string;
}

export type StudioProperty = import('./propertyLogic').FieldDescriptor;
export interface StudioInspectorComponent { scope?: StudioGraphDocumentScope; id: string; title: string; note?: string; properties: StudioProperty[] }
/** Entity header + its document components (Transform, Mesh Renderer, Light…). */
/** Add Component entry: `native` adds via studio.componentAdd; `light`/`water` run an editor action. */
export interface StudioComponentCatalogItem { id: string; title: string; group: string; hint: string; action: 'native' | 'light' | 'water'; available: boolean; reason?: string }
/** Unit types of rules.json: as written (`types`) and with "extends" applied (`resolved`). */
export interface StudioRules { bodies?:Record<string,{radius:number;mass:number}>; acquireOrder: 'nearest' | 'rowMajor'; triggers?:unknown[]; armorTypes?:string[]; damageTable?:Record<string,Record<string,number>>; types: Record<string, unknown>; resolved: Record<string, unknown>; resources: string[]; summary: unknown[]; dirty: boolean }
export interface StudioInspector { id: string; name: string; kind: string; nameEditable?: boolean; enabled?: boolean; components: StudioInspectorComponent[] }
export interface StudioEntity { preview?:{components:string[];health?:number}; id: string; name: string; kind: string; parentId?: string; visible?: boolean; locked?: boolean; owner?: number }
export interface StudioLog { level: 'info' | 'warning' | 'error'; text: string; time: string; source?: string }
export interface AnimationAuthoringRequest {project:string;name:string;tab:'clips'|'graph'}
export interface AnimationAuthoringRoute {request?:AnimationAuthoringRequest;consume?:()=>void}
export interface StudioAsset {
  path: string;
  bytes: number;
  guid?: string;
  importer?: string;
}
export interface StudioAssetList {
  files: StudioAsset[];
  folders?: StudioAsset[];
  root?: 'content';
}
export type StudioTrashAction = 'restore' | 'purge';
export interface StudioTrashEntry {
  id:string; status:'retained'|'invalid'; path?:string; guid?:string;
  kind?:'deleted'|'created'|'replacement'; role?:string; directory?:boolean; bytes?:number; slotBytes?:number; historyProtected?:boolean; error?:string;
}
export interface StudioRecoveryStorage {trashBytes:number;checkpointBytes:number;journalBytes:number;quotaMiB:number;overQuota:boolean;warning:boolean;availableBytes:number}
export interface StudioTrashPage {items:StudioTrashEntry[];total:number;truncated:boolean;recoveryPending:boolean;recoveryReason?:string;historyWarning?:string;storage?:StudioRecoveryStorage;storageError?:string}
export interface StudioAssetHistoryResetReview {token:string;version:string;reason:string;checkpointBytes:number;legacyMarker:boolean}
export interface StudioTrashReview extends StudioTrashEntry {action:StudioTrashAction;token:string;version:string}
export interface StudioTrashBatchReview {items:StudioTrashEntry[];bytes:number;token:string;version:string}
export interface StudioTrashBatchResult {ok:boolean;removed:string[];failedId?:string;error?:string}
export interface StudioAssetTransferItem {
  id: number; name: string; from: string; to: string; directory: boolean;
  conflict: string; guid: string | null; replacementAvailable?: boolean;
}
export interface StudioAssetTransferPlan {
  token: string; source: 'internal' | 'external'; items: StudioAssetTransferItem[];
  references?: Array<{ id: number; document: string; owner: string; field: string;
    from: string; to: string; writable: boolean; validateOnApply?:boolean; preservesDefault?:boolean; repairCandidate?:boolean }>;
}
export type StudioAssetConflictAction =
  'import' | 'skip' | 'keep-both' | 'replace' | 'new-guid';
export interface StudioAssetTransferResult {
  historyRecorded?: boolean;
  files: string[]; issues: Array<{name: string; message: string}>;
  repairedMaterialReferences?: number;
  repairedResourceDocuments?: number;
}
export interface StudioDependencyCoverage {gltf:number;glb:number;obj:number;dae:number;opaqueGlb:number;unsupportedModels:number;symlinks:number;unsupportedUris:number;missingLibraries:number;embedded:number;complete:boolean;note:string}
export interface StudioDependencyPage {items:StudioAssetReference[];token:string;total:number;incoming:number;outgoing:number;unresolved:number;coverage:StudioDependencyCoverage;depth:number;path:string;guid:string}
export interface StudioAssetReference {
  document: string; owner: string; field: string; path: string;
  guid: string; writable: boolean;
  direction?: 'incoming' | 'outgoing'; depth?: number; cycle?: boolean;
}
export interface StudioAssetDetail extends StudioAsset {
  importer: string; guid: string; directory: boolean; settings: Record<string,unknown>;
}
export type StudioPreviewWeather = {time:number;clouds:number;storm:number};
export type StudioLightingState = import('./panels/lightingSchema').LightingState;
export type StudioMaterialLibrary = import('./panels/materialSchema').MaterialLibrary;
export interface StudioShaderGraphList { graphs: string[] }
export interface StudioShaderGraphOp { id:string; inputs:number; domains:string[] }
export interface StudioShaderGraphCatalog { nodes:StudioShaderGraphOp[] }
export interface StudioShaderGraphDocument {
  originalJson?: string;
  graph: { version?: number; domain?: string; minQuality?:string; nodes?: Array<{id:string;op:string;inputs?:string[];position?:number[];value?:number|number[];name?:string;mask?:string;texture?:string;srgb?:boolean}>; parameters?:Record<string,number|number[]>; outputs?:Record<string,string> };
  nodes: number; samples: number;
}
export interface StudioGraphDocumentScope { projectPath:string; mapPath:string; epoch:string; revision:string }
export type StudioCaveGraphCapture =
  | {scope:StudioGraphDocumentScope;status:'unavailable'|'unsupported'|'absent'}
  | {scope:StudioGraphDocumentScope;status:'ready';report:unknown};
export type PlayerStartPosition = [number,number] | {body:string;face:number;x:number;y:number};
export interface MapPlayer {
  name:string; team:number; waves:boolean; faction:string; start?:PlayerStartPosition; resources:Record<string,number>;
}
export type PlayerChanges = Partial<Omit<MapPlayer,'start'>> & {start?:PlayerStartPosition|null};
export interface StudioMapRegions {
  regions:Array<{letter:string;name:string;cells:number}>; coverage:string[]; stride:number; width:number; height:number;
}
export interface StudioMapProperties {
  blockIndexList?:{key:string;entries:string[]}[];
  blockKeys?:string[]; blockText?:string; blockEntries?:string[]; blockIndex?:number;
  roadIndex?:{index:number;name:string}[];
  scenarioIndex?:{kind:"wave"|"trigger";index:number;name:string}[];
  scenarioRecords?:Record<string,unknown>[];
  worldSpace?:{spawns:number;colliders:number};
  areas:Record<string,unknown>;
  bodies?:{id:string;faceSize:number;metadata:Record<string,unknown>}[];
  surfaces:{id:string;size:number}[]; roster:MapPlayer[]; factions:{id:string;name:string}[]; resources:{id:string;name:string;initial:number}[];
  scope:StudioGraphDocumentScope; name:string; width:number; height:number; grid:boolean; maxSize:number;
  entities:number; players:number; roadsOnly:boolean; victory:Record<string,unknown>|null;
  issues?:{error:boolean;text:string;entityId?:string}[];
}
export interface StudioMapChanges {
  renameEntity?:{entityId:string;id:string};
  removeRoad?:number;
  appendScenario?:{group:'waves'|'triggers';value:Record<string,unknown>};
  extraBlock?:{key:string;index?:number} & ({text:string} | {remove:true});scenarioRecord?:{group:"waves"|"triggers";index:number} & ({value:Record<string,unknown>} | {remove:true});name?:string;size?:[number,number];roadsOnly?:boolean;victory?:Record<string,unknown>|null}
export interface ProjectMigrationScope { expectedProject: string; expectedLifetime: string }
export interface ProjectMigrationReport {
  fromFormat: number; toFormat: number; apiVersion: string;
  dryRun: boolean; applied: boolean; ticket?: string;
  changes: {file: string; step: string; what: string}[];
  notices: string[]; errors: string[];
}

export interface StudioSnapshot {
  graphDocument?: StudioGraphDocumentScope;
  project: { name: string; path: string; dirty: boolean; actorSession?:boolean; migrationLifetime?:string; historyVersion?: string; assetHistoryVersion?: string };
  scene: { name: string; mapProperties?:boolean; worldSpace?:boolean; mapRegions?:boolean; groupings?:string[]; owners?:string[]; hierarchyFlags?:(StudioHierarchyGroup & {hidden:boolean;locked:boolean})[]; entities: StudioEntity[] };
  selectedId: string | null;
  /** Whole selection, primary (selectedId) last. */
  selectedIds?: string[];
  selectedPreviewIds?: string[];
  previewInspector?: Pick<StudioRuntimeEntity,'components'|'stats'> & {row:{ref:number;name:string}; rules?:unknown;data?:unknown};
  selectedRoad?: boolean;
  canScaleEvolveRegions?: boolean;
  properties: StudioProperty[];
  entityProperties?: StudioProperty[];
  components?: Array<{ id: string; title: string; properties: StudioProperty[] }>;
  inspector?: StudioInspector;
  logs: StudioLog[];
  mode: 'edit' | 'play';
  previewMaterial?: string | null;
  history: { canUndo: boolean; canRedo: boolean };
}
export interface HybridAoSceneSettings {
  mode: 'off'|'auto'|'software'; alpha: 'opaque'|'cutout'|'transmission';
  certified: boolean; customSourcesCertified: boolean;
  nativeValidation: boolean; nativeAssist: boolean; nativeAssistAdaptive: boolean; nativeValidationGeometryMiB: number; nativeValidationScratchMiB: number;
  nativeValidationBuildMegaWork: number; nativeValidationMegaWork: number;
  temporal: boolean; reactiveTemporal: boolean; deformedTemporal: boolean; historyMiB: number; historyMegaWork: number; historyFrames: number; historyWeight: number;
  secondaryViews: boolean; secondaryMaxViews: number;
  regionalWorld: boolean; regionHalfExtent: number; regionHalfHeight: number;
  planetaryWorld: boolean;
  divisor: number; samples: number; maxVisits: number;
  triangles: number; nodes: number; instances: number;
  geometryMiB: number; scratchMiB: number; targetMiB: number; poseMiB: number;
  traceMegaWork: number; buildMegaWork: number; maxPrimitives: number;
  radius: number; bias: number; epsilon: number; boundsPadding: number;
  distanceError: number; barycentricGuard: number; parallelGuard: number; strength: number;
}
export interface LocalShadowSettings { mode:'auto'|'vsm'|'rayTraced'|'hybrid'|'off'; certified:boolean; faceBudget:number; pageJobs:number; diagnostics?:boolean }
export interface RenderLightingSettings { version: 1; indirect: 'off'|'cpu'|'auto'|'gpu'; direct: 'legacy'|'luma'; quality: 'balanced'|'high'|'ultra'|'exact'; probes: number; layers: number; spacing: number; samples: number; distance: number; cpuBudgetMs: number; hybridAo?: HybridAoSceneSettings; localShadows?: LocalShadowSettings }
/** The native bridge atomically merges a partial AO block; null explicitly resets it. */
export type RenderLightingPatch = Partial<Omit<RenderLightingSettings, 'hybridAo'|'localShadows'>> & { hybridAo?: Partial<HybridAoSceneSettings> | null; localShadows?: Partial<LocalShadowSettings> | null };
export interface StudioEntityCatalog { types: Array<{id: string; name: string}>; mapEntities: boolean }
export type ProjectRuleGroup = 'types'|'resources'|'techs'|'factions';
export interface StudioProjectState { groups?:Record<ProjectRuleGroup,{id:string;name:string}[]>; rulesError?:string; maps: Array<{file: string; title: string}>; currentMap: string; canCreateMap: boolean; maxMapSize: number }
export interface StudioRuntimeOwnership {state:'untracked'|'invalid-tag'|'ledger-unavailable'|'missing-record'|'retired'|'live-record'; stableId?:string; cell?:[number,number,number];revision?:string;dormantMarker:boolean}
export type StudioHierarchyPaths = Record<string,(string|string[])[]>;
export interface StudioRuntimeRow {ref:string; name:string; kind:string; owner:number; parent:string; depth?:number; children?:number; health:number; components:string[];ownership?:StudioRuntimeOwnership}
export interface StudioRuntimePage {active:boolean; epoch:string; tick:number; rows:StudioRuntimeRow[]; total:number; groups?:{name:string; count:number}[]; groupCount?:number}
export interface StudioRuntimeEditField {id:'hp'|'energy';title:string;raw:string;value:number;min:number;max:number}
export interface StudioAiDataset {available:boolean;epoch:string;tick:number;count?:number;capacity?:number;reason?:string;seedModel?:{schema:number;actions:{id:number;weights:number[]}[]};dataset?:{schema:number;samples:{id:string;features:number[];action:number}[]}}
export interface StudioAiTraceEvent {kind:string;id:number;related:number;status:number;facts:string;cost:string}
export interface StudioAiTrace {available:boolean;status:string;breakpointSupported?:boolean;breakpointPaused?:boolean;breakpoint?:{definition:number;definitionHash:string;kind:string;id:number;hit:boolean};entityPacked?:string;tick?:number;revision?:string;definition?:number;definitionHash?:string;catalogHash?:string;plannerKind?:number;facts?:string;goalYes?:string;goalNo?:string;decision?:{status:number;action:number;cost:string;waiting:boolean};truncated?:boolean;events?:StudioAiTraceEvent[]}
export interface StudioRuntimeEntity {aiTrace?:StudioAiTrace;runtimeName?:string;typeName?:string;ref:string; epoch:string; tick:number; components:Record<string,unknown>; stats?:Record<string,unknown>;ownership?:StudioRuntimeOwnership;componentSchemas?:Record<string,unknown>;runtimeEditAvailable?:boolean;runtimeFields?:StudioRuntimeEditField[];runtimeDebugEdited?:boolean;aiDiagnostics?:{available:boolean;nextTick:number;completedTick?:number;scope:string;[key:string]:unknown}}
export interface StudioGameDeviceChrome { corner:number; cutout?:{x:number;y:number;width:number;height:number;radius:number}; insets:{left:number;top:number;right:number;bottom:number} }
export interface StudioGameDevice { id:string; landscape:boolean; safeArea:boolean; width:number; height:number; touch:boolean; chrome?:StudioGameDeviceChrome }
export interface StudioGameDeviceOption { id:string; name:string; group:string; width:number; height:number; scale:number }
export interface EvolveLiveRegion { id:string; minXcm:number; minZcm:number; maxXcm:number; maxZcm:number; fertility:number; pollution:number; succession:number; durability:number }
export interface PlanetLiveProcessSummary {sampleTick:number;truncated:boolean;rejected:number;cells:unknown[]}
export interface PlanetEvolveLiveRegion {id:string;body:string;fertility:number;pollution:number;succession:number;durability:number;chartClipped:boolean;edges:(number[]|null)[][]}
export interface PlanetEvolveLiveState {sampleTick:number;regionCount:number;truncated:boolean;rejected:number;clipped:number;regions:PlanetEvolveLiveRegion[]}
export interface PlanetGravityLiveBody {body:string;minMagnitude:number;maxMagnitude:number;zero:number;inward:number;outward:number;tangent:number;samples:{face:number;x:number;y:number;position:number[];up:number[];acceleration:number[];magnitude:number;radial:number;kind:'zero'|'inward'|'outward'|'tangent'}[]}
export interface PlanetGravityLiveState {available:boolean;fieldCount:number;usesDefaultSettings:boolean;sampleTick:number;truncated:boolean;rejected:number;bodies:PlanetGravityLiveBody[]}
export type AetherLayer = 'off'|'smoke'|'toxin'|'oxygen';
export interface PlanetAetherLiveCell {id:string;body:string;position:number[];mass:number[];sourceRate:number[]}
export interface PlanetAetherLiveDuct {id:string;body:string;from:string;to:string;a:number[];b:number[];oneWay:boolean;cap:number;potentialAvailable:boolean;head?:number[];bias?:number[];potential?:number[]}
export interface PlanetAetherLiveState {available:boolean;sampleTick:number;policy:'unknown'|'diffusion'|'stratified';gravityCapped:boolean;cellCount:number;ductCount:number;fluxCount:number;truncated:boolean;rejected:number;crossBody:number;omittedDucts:number;cells:PlanetAetherLiveCell[];ducts:PlanetAetherLiveDuct[]}
export interface PlanetFractureLiveMember {id:string;body:string;position:number[];anchored:boolean;broken:boolean;detached:boolean;collapse?:{delivery:string;key:string;tick:number};natureFracture?:{delivery:string;key:string;climateTick:string};stress?:{climateTick:string;windLoadN:number;bendingMomentNm:number;normalizedLoad:number;accumulatedDamage:number;fractured:boolean}}
export interface PlanetFractureLiveBond {id:string;body:string;first:string;second:string;a:number[];b:number[];strength:number;damage:number;enabled:boolean;activeSupportEdge:boolean}
export interface PlanetFractureLiveState {available:boolean;sampleTick:number;memberCount:number;bondCount:number;anchored:number;broken:number;detached:number;pending:number;truncated:boolean;rejected:number;crossBody:number;omittedBonds:number;members:PlanetFractureLiveMember[];bonds:PlanetFractureLiveBond[]}
export interface PlanetMorphLiveNode {id:string;enabled:boolean;anchored:boolean;current:number[];rest:number[];displacement:number[];velocity:number[];configuredForce:number[];projected:boolean;body?:string;owner?:string;unitsPerMetre?:number;position?:number[];restPosition?:number[];binding?:{owner:string;unitsPerMetre:number;impulseMilli:number;relative:boolean;enabled:boolean};currentGravityLoad?:number[];pendingImpact?:{tick:number;impulse:number[]}}
export interface PlanetMorphLiveSpring {id:string;first:string;second:string;enabled:boolean;stiffness:number;residual:number[];projected:boolean;body?:string;a?:number[];b?:number[]}
export interface PlanetMorphLiveState {available:boolean;sampleTick:number;nodeCount:number;springCount:number;forceCount:number;gravityInstalled:boolean;gravityCapped:boolean;truncated:boolean;rejected:number;unprojected:number;omittedSprings:number;frameMismatch:number;crossBody:number;nodes:PlanetMorphLiveNode[];springs:PlanetMorphLiveSpring[]}
export interface PlanetEchoLiveLocation {id:string;placed:boolean;body?:string;position?:number[]}
export interface PlanetEchoLiveZone extends PlanetEchoLiveLocation {enabled:boolean}
export interface PlanetEchoLiveEmitter extends PlanetEchoLiveLocation {zone:string;intensity:number;enabled:boolean;active:boolean}
export interface PlanetEchoLiveReceiver extends PlanetEchoLiveLocation {zone:string;threshold:number;enabled:boolean;zoneActive:boolean;hearingAvailable:boolean;valid?:boolean;audible?:boolean;intensity?:number;source?:string;sourcePosition?:number[]}
export interface PlanetEchoLivePortal {id:string;from:string;to:string;enabled:boolean;bidirectional:boolean;loss:number;active:boolean;placed:boolean;body?:string;a?:number[];b?:number[]}
export interface PlanetEchoLiveState {available:boolean;sampleTick:number;zoneCount:number;portalCount:number;emitterCount:number;receiverCount:number;truncated:boolean;rejected:number;unplaced:number;omittedPortals:number;crossBody:number;staleHearing:number;audible:number;zones:PlanetEchoLiveZone[];portals:PlanetEchoLivePortal[];emitters:PlanetEchoLiveEmitter[];receivers:PlanetEchoLiveReceiver[]}
export interface PlanetCrowdLocation {id:string;enabled:boolean;placed:boolean;body?:string;position?:number[];support?:{status:'supported'|'airborne'|'weak'|'outward'|'steep';acceleration:number[];normal:number[];clearance:number;inward:number}}
export interface PlanetCrowdAgent extends PlanetCrowdLocation {eligible?:boolean;allocated?:string;reservationValid?:boolean;reservationPosition?:number[];preferences:string[];orderCount?:number;moving?:boolean;flow?:boolean;velocity?:number[];pathCursor?:number;pathCount?:number;goal?:number[];routeTruncated?:boolean;route?:(number[]|null)[]}
export interface PlanetCrowdSlot extends PlanetCrowdLocation {occupancy:number}
export interface PlanetCrowdLiveState {available:boolean;sampleTick:number;agentCount:number;slotCount:number;preferenceCount:number;gravityEnabled:boolean;gravityCapped:boolean;truncated:boolean;rejected:number;stale:number;unplaced:number;crossBody:number;invalidReservation:number;routePoints:number;agents:PlanetCrowdAgent[];slots:PlanetCrowdSlot[]}
export interface PlanetCircuitLocation {id:string;placed:boolean;body?:string;position?:number[];enabled:boolean}
export interface PlanetCircuitNode extends PlanetCircuitLocation {supply:number;demand:number;drive:boolean;outputAvailable:boolean;powered?:boolean;signal?:boolean}
export interface PlanetCircuitWire {id:string;from:string;to:string;enabled:boolean;bidirectional:boolean;active:boolean;outputsAvailable:boolean;bothPowered?:boolean;placed:boolean;body?:string;a?:number[];b?:number[]}
export interface PlanetCircuitGate extends PlanetCircuitLocation {operation:string;inputA:string;inputB?:string;output:string;inputsValid:boolean;outputAvailable:boolean;outputSignal?:boolean}
export interface PlanetCircuitSwitch extends PlanetCircuitLocation {node:string;closed:boolean;nodeValid:boolean}
export interface PlanetCircuitDevice extends PlanetCircuitLocation {node:string;kind:string;requireSignal:boolean;outputAvailable:boolean;valid?:boolean;active?:boolean;transition?:number;changedTick?:number}
export interface PlanetCircuitLiveState {available:boolean;sampleTick:number;nodeCount:number;wireCount:number;gateCount:number;switchCount:number;deviceCount:number;powered:number;high:number;activeDevices:number;truncated:boolean;rejected:number;unplaced:number;crossBody:number;omittedWires:number;staleOutputs:number;nodes:PlanetCircuitNode[];wires:PlanetCircuitWire[];gates:PlanetCircuitGate[];switches:PlanetCircuitSwitch[];devices:PlanetCircuitDevice[]}
export interface PlanetSocietyLocation {id:string;placed:boolean;body?:string;position?:number[];enabled:boolean}
export interface PlanetSocietyPerson extends PlanetSocietyLocation {credibility:number;acceptance:number;knowledgeAvailable:boolean;knowledge?:string;topicCount?:number}
export interface PlanetSocietyContact {id:string;source:string;target:string;enabled:boolean;trust:number;score:number;threshold:number;eligibleNow:boolean;sourceOnlyTopics?:string;placed:boolean;body?:string;a?:number[];b?:number[]}
export interface PlanetSocietyMessage extends PlanetSocietyLocation {source:string;topics:string;sourceValid:boolean;personPosition?:number[]}
export interface PlanetSocietyTrigger extends PlanetSocietyLocation {person:string;topics:string;actionId:number;mode:string;once:boolean;outputAvailable:boolean;active?:boolean;fired?:boolean;transition?:number;changedTick?:number;personPosition?:number[]}
export interface PlanetSocietyLiveState {available:boolean;sampleTick:number;personCount:number;contactCount:number;messageCount:number;triggerCount:number;eligibleContacts:number;activeTriggers:number;firedTriggers:number;truncated:boolean;rejected:number;unplaced:number;crossBody:number;omittedContacts:number;staleOutputs:number;people:PlanetSocietyPerson[];contacts:PlanetSocietyContact[];messages:PlanetSocietyMessage[];triggers:PlanetSocietyTrigger[]}
export interface EvolveLiveState {forestTerrain?:{active:boolean;tick?:number;grid?:{body:string;faceSize:number;radius:number;step:number;side:number;corners:number[]}};forest?:StudioPlanetForestLive;diagnosticBudget?:{payloadLimitBytes:number;lineLimit:number;sampleLayers:number;trimmedLayers:string[];omittedLayers:string[]};society?:PlanetSocietyLiveState;circuit?:PlanetCircuitLiveState;crowd?:PlanetCrowdLiveState;echo?:PlanetEchoLiveState;morph?:PlanetMorphLiveState;fracture?:PlanetFractureLiveState;aether?:PlanetAetherLiveState;gravity?:PlanetGravityLiveState;evolve?:PlanetEvolveLiveState;topology?:'planet';epoch?:string;imprint?:PlanetLiveProcessSummary;granular?:PlanetLiveProcessSummary & {available:boolean;cellSizeCm:number;fieldCount:number;tiles:number};logs?:{x:number;z:number;ratio:number}[];soil?:{x:number;z:number;units:string}[];absorbedUnits?:string;respiredUnits?:string;active:boolean;tick?:number;regions:EvolveLiveRegion[];plantCount?:number;plants?:{id:string;x:number;z:number;fallen:boolean;dead?:boolean;recruited?:boolean;mature?:boolean;ageTicks?:string;matureTicks?:string;shadeStress?:string;floodStress?:string;droughtStress?:string}[];weather?:{x:number;z:number;size:number;rain:number;temperature:number;wetness:number}[]}
export type WorldProcessDiagnosticLane = {available:false;error:string} | {
  available:true;tick:number;hot:number;warm:number;cold:number;executed:number;deferred:number;
  budget:number;selected:number;pending:number;urgent:number;urgentSelected:number;queued:number;removed:number;
  oldestPendingTicks:number;mode:'serial'|'parallel';
  samples:{id:string;requestedTick:number;sampleTick:number}[];
  waiting:{id:string;requestedTick:number;urgent:boolean}[];
};
export type WorldProcessDiagnostics = {active:false} | {
  active:true;epoch:string;tick:number;observerAvailable:boolean;cellSizeCm:number;
  topology?:'planet';focusSurface?:{body:string;face:number;x:number;y:number;gravityLocal:[number,number,number]}|null;
  config:{enabled:boolean;hotCells:number;warmCells:number;warmTicks:number;coldTicks:number};
  lanes:Record<'evolve'|'crowd'|'society',WorldProcessDiagnosticLane>;
};
export type EvolveLayer = 'combined' | 'fertility' | 'pollution' | 'succession' | 'durability' | 'off';
export interface StudioPlayReview {spawn?:{slot:number;before:number[];after:number[]};token:string;tick:number;moved:number;amounts:number;removed:number;skipped:number}
export interface StudioScriptMessage { tick:number; text:string; error:boolean; source?:'simulation'|'view' }
export interface StaticGeometryReport {
  error?:string;
  enabled:boolean; instances:number; autoStrataSources:number; autoLodSources:number;
  cookedSources:number; cookStaleSources:number; select:string[];
}
export interface StudioPlayerSample {
  tick: number;
  players: { slot: number; name: string; units: number; structures: number; resources: Record<string, number> }[];
}
export interface StudioAssetResidency {
  loadedTypes: number;
  cachedModels: number;
  gpuTextures: number;
  decodedCpuBytes: number;
  residentModelKnownBytes: number;
  retiredModels: number;
  retirementBatches: number;
  retirementPeak: number;
  estimatedRetiredGpuBytes: number;
  unresolvedFailedFences: number;
  publicationBackpressured: boolean;
}
export type StudioMarkupPoint = [number,number];
export type StudioMarkupTool = 'pen'|'rectangle'|'ellipse'|'arrow';
export interface StudioMarkupStroke {tool:StudioMarkupTool;points:StudioMarkupPoint[];note?:string}
export interface StudioMarkupDraft {epoch:string;serial:string;strokes:StudioMarkupStroke[];comment:string;redactions:[StudioMarkupPoint,StudioMarkupPoint][];terms:string}
export interface StudioMarkupScope {expectedProject:string;expectedEpoch:string;lease:string;document?:StudioGraphDocumentScope}
export interface StudioMarkupObjectField {component:string;field:string;kind:'integer'|'number'|'vec3';current:string}
export interface StudioMarkupObjectDraft {state:'draft_only';target:string;payload:string;before:string;proposed:string;epoch:string;serial:string;tick:string}
export interface StudioMarkupObjectTransaction {active:boolean;state?:'preview'|'restoring'|'recovery'|'staged'|'resolving';patchId?:string;refreshFailed?:boolean;acceptAvailable?:boolean;rollbackAvailable?:boolean}
export interface StudioMarkupHistoryEntry {id:string;surface:'game'|'scene'|'invalid';summary:string;comparison?:boolean}
export interface StudioMarkupAgentReference {url:string;kind:'issue'|'pull'|'commit';provenance:'user-confirmed'}
export type StudioMarkupVisualVerdict='pass'|'fail'|'unresolved';
export type StudioMarkupRecheckProvenance='user-confirmed-archive'|'user-confirmed-native-fresh';
export interface StudioMarkupVisualRecheck {captureId:string;verdict:StudioMarkupVisualVerdict;provenance:StudioMarkupRecheckProvenance}
export interface StudioMarkupFreshCapture {captureId:string;frame:string}
export type StudioMarkupRetentionKind='run'|'reference'|'verdict'|'receipt';
export interface StudioMarkupAgentRun {
  id:string;feedbackId?:string;client:'codex'|'claude-code';state:'prepared'|'submitted'|'refused'|'exited';running:boolean;exitCode?:number;references?:StudioMarkupAgentReference[];rechecks?:StudioMarkupVisualRecheck[];freshCaptures?:StudioMarkupFreshCapture[];
}
export interface StudioMarkupHistoryResult {
  history?:StudioMarkupHistoryEntry[];historyId?:string;historySurface?:'game'|'scene';
  text?:string;image?:string;finalImage?:string;message?:string;cancelled?:boolean;
  agentReviewId?:string;agentPrompt?:string;agentSubmitted?:boolean;
  agentRunId?:string;agentRuns?:StudioMarkupAgentRun[];orphanRuns?:StudioMarkupAgentRun[];agentJournalWarning?:string;
  captureId?:string;recheckReviewId?:string;recheckImage?:string;recheckText?:string;recheckProvenance?:StudioMarkupRecheckProvenance;
}
export interface StudioMarkupResult {
  drawingEvents?:StudioPanelInputEvent[];drawingFocused?:false;
  active:boolean;ready:boolean;error?:string;lease?:string;epoch?:string;serial?:string;tick?:string;revision?:string;
  width?:number;height?:number;image?:string;previewId?:string;text?:string;message?:string;
  history?:StudioMarkupHistoryEntry[];historyId?:string;historySurface?:'game'|'scene';
  inspectCandidates?:string[];inspection?:string;livePatchFields?:StudioMarkupObjectField[];objectDraft?:StudioMarkupObjectDraft;refreshAvailable?:boolean;objectReviewId?:string;objectScopeAvailable?:boolean;objectOutcomeAvailable?:boolean;objectOutcomeFrameAvailable?:boolean;outcomeReviewId?:string;finalImage?:string;objectTransaction?:StudioMarkupObjectTransaction;
}
export interface StudioGameState { playerHistory?: { assetResidency?: StudioAssetResidency | null; geometryPool?: { allocatedBytes: number; occupiedBytes: number; pages: number; models: number }; epoch: string; tickRate?: number; units?: number; projectiles?: number; resourceNames?: Record<string,string>; samples: StudioPlayerSample[] }; geometrySource?:"Scene"; geometry?:StaticGeometryReport|null; roleLabel?:string; simulationSpeed?:number; selectedLiveRef?:string; selectedLiveRefs?:string[]; selectedLiveNames?:Record<string,string>; scriptErrors?: StudioScriptMessage[]; device:StudioGameDevice; epoch?:string;canReviewPlayChanges?:boolean;runtimeDebugEdited?:boolean; markupActive?:boolean; paused: boolean; canControl: boolean; canStep: boolean; active: boolean; loading: boolean; progress: number; inMatch: boolean; tick: number; error: string }
export interface RuntimeAnimationRow {
  entityId:string;entity:number;climbing:boolean;attached:boolean;stanceFeet:number;steppingFeet:number;
  footError:number;penetration:number;bodyPosition:number[];surfaceNormal:number[];error:string;
}
export interface StudioPreviewCamera {x:number;y:number;z:number;distance:number;yaw:number;pitch:number;ortho:boolean}
export interface StudioPreviewTouch {phase:'begin'|'move'|'end'|'cancel';id:number;x:number;y:number}
export interface StudioPreviewPad {connected:boolean;axes?:number[];buttons?:number[]}
export interface StudioPreviewInputSample {cancel:boolean;buttons?:number;keys?:string[];dx?:number;dy?:number;wheel?:number;height?:number;seconds?:number;touch?:StudioPreviewTouch;pad?:StudioPreviewPad;nativePad?:boolean;pick?:{ticket:string;generation:string;u:number;v:number}}
export interface StudioPreviewFrame {ready:boolean;pending?:boolean;current?:boolean;ticket?:string;generation?:string;selection?:string;error?:string;width?:number;height?:number;url?:string;imageKey?:string;notModified?:boolean}
export interface StudioPreviewPick {available:boolean;hit:boolean;objectId?:string;entityId?:string;index?:number;map?:string;revision?:string;ticket?:string;generation?:string;extensionStatus?:string;extensionError?:string;focus?:{x:number;y:number;z:number;radius:number};inspector?:{type:string;asset:string;owner:number;x:number;z:number;body?:string;face?:number;components:string[]}}
export interface StudioNavigationDevices {swapMouse:boolean;swapSticks:boolean;swapTriggers:boolean;padButtons:number[]}
export interface StudioSceneCaptureDiagnostics {
  active:boolean;acquired:string;retired:string;accepted:string;rejected:string;ownerConflicts:string;
  stale:string;reordered:string;unavailable:string;malformed:string;overflows:string;recovered:string;
  heartbeats?:string;watchdogExpirations?:string;
}
export interface StudioPreviewInputSettings {bindings:{id:number;label:string;key:string}[];invalidProfile:boolean;devices?:StudioNavigationDevices;captureDiagnostics?:StudioSceneCaptureDiagnostics}
// 2D panel InputFlow (studio.panelInput): normalised samples in, resolved Actions out.
export type StudioPanelInputSample = {cancel:boolean;buttons?:number;x?:number;y?:number;wheel?:number;seconds?:number;keys?:string[];pressure?:number};
export type StudioPanelInputEvent = {kind:'rename'|'focus'|'duplicate'|'select'|'dragStart'|'drag'|'dragEnd'|'dragCancel'|'pan'|'zoom'|'hover'|'rotate'|'delete'|'cancel'|'undo'|'redo'|'voice';
  x:number;y:number;dx?:number;dy?:number;amount?:number;shift?:true;name?:string;slots?:Record<string,string>};
export type StudioPanelVoiceReply = {supported:boolean;phase:'idle'|'starting'|'listening'|'finishing'|'done'|'canceled';
  text?:string;error?:string;matched?:boolean;events:StudioPanelInputEvent[]};
export type StudioPanelInputSettings = {bindings:{id:number;label:string;key:string}[];invalidProfile:boolean};
/** One plugin of the package catalog (the site's list), with its local state. Texts are keyed by language. */
export interface StudioCatalogPlugin {
  id: string; title: string; summary: Record<string, string>; note: Record<string, string>; repository: string;
  /** GitHub account of the plugin's repository, its display name, and whether it is a verified author
   *  (verified-authors.json ships with Studio; a catalog cannot claim it): a valid build signature by one of the
   *  author's keys, or, for an author without keys, a build that downloads from that account. */
  author?: string; authorName?: string; verified?: boolean;
  /** This machine's build carries a valid signature by its verified author (needed for full access once Studio lists keys). */
  signed?: boolean;
  kind: 'panel' | 'native' | 'plugin' | ''; requires: string[];
  installed: string; active: string; latest: string; size: number;
  update: boolean; available: boolean; listed: boolean; restart: boolean; warning: string;
  /** Installed and not disabled in Plugin Manager. */
  enabled: boolean;
  /** Installed from a folder on this computer in Dev mode (reload_local reinstalls it from there). */
  local?: boolean;
  /** `trusted` runs inside Studio with full access; `sandboxed` runs isolated with the listed permissions. */
  trust: 'sandboxed' | 'trusted' | ''; permissions: string[];
  /** Built-in windows the running plugin extends (`modeling`, ...). */
  extends?: string[];
  /** Why an enabled plugin did not load at start. */
  loadError?: string;
  /** Plugin page: long description by language, screenshots and videos (https only), logos for light/dark themes
   *  (a data URL once a refresh has saved them, so the list draws them in its first frame). */
  description?: Record<string, string>; media?: StudioPluginMedia[]; logo?: string; logoDark?: string;
  credit?: string; license?: string; status?: 'released' | 'preview' | 'planned' | '';
  /** Build for this machine: platform label and release page. */
  platform?: string; release?: string;
  /** Installed plugins that require this one. */
  requiredBy?: string[];
}
export interface StudioPluginMedia { type: 'image' | 'video'; url: string; poster: string; caption: Record<string, string> }
/** Download state of the running install or update (Plugin Manager polls it). */
export interface StudioPluginProgress { active: boolean; id?: string; phase?: 'connect' | 'download' | 'install'; received?: number; total?: number }
/** A window an installed plugin adds to the Window menu. `panel` is its dock id. */
export interface StudioPluginWindow {
  panel: `plugin:${string}`; plugin: string; window: string; title: string; titles?: Record<string, string>;
  kind: 'html' | 'extension' | 'plugin'; ready: boolean; reason: string;
}
/** Trusted UI plugins the page may activate (P2). `ready` false keeps a plugin off with `reason`. */
export interface StudioPluginRuntimeInfo {
  safeMode: boolean;
  plugins: { id: string; version: string; title: string; ready: boolean; reason: string; native: boolean;
    trust: 'trusted' | 'sandboxed'; permissions: string[];
    /** JS operations the plugin declares (contributes.ops); MCP reaches them while the plugin runs. */
    ops?: string[];
    /** The native loader admits only compatible minimum declarations. Omitted on older hosts. */
    minApiVersion?: string; engineApiVersion?: string;
    /** Digests and declared minimum API, including Dev mode edits with an unchanged package version. */
    revision?: string;
    /** What activate(studio) did in the Studio page (reported by the page; agent link calls only). */
    page?: { state: string; error: string } }[];
}
export type StudioHierarchyGroup = {owner?:number; type?:string};
export type StudioHierarchyAssignment = {owner:number; type?:never} | {type:string; owner?:never};
export type StudioMethod = 'studio.sceneInput.get' | 'studio.panelInput' | 'studio.panelInput.voice' | 'studio.panelInput.get' | 'studio.panelInput.set' | 'studio.previewInput.get' | 'studio.previewInput.set' | 'studio.previewPackage.openInstalled' | 'studio.previewSession.pick' | 'studio.previewSession.open' | 'studio.previewSession.update' | 'studio.previewSession.input' | 'studio.previewSession.reload' | 'studio.previewSession.submit' | 'studio.previewSession.poll' | 'studio.previewSession.close' | 'studio.textureReadback' | 'studio.panelInventory' | 'studio.uiAutomation' | 'studio.animationRuntime' | 'studio.animationEditorState' | 'studio.importedClipPreview' | 'studio.sourceModelPreview' | 'studio.projectDirectory' | 'studio.placementGhost' | 'studio.gpuEmitterPreview' | 'studio.effectFilePreview' | 'studio.lightBakeJob' | 'studio.lightBakeDisplay' | 'studio.lightBakeAtlas' | 'studio.lightingPreview' | 'studio.cavernsPreview' | 'studio.buildingRecipes' | 'studio.buildingReadRecipe' | 'studio.buildingRegenerate' | 'studio.buildingStaleMaterials' | 'studio.buildingSurfacePreview' | 'studio.buildingPublishMaterial' | 'studio.buildingCatalog' | 'studio.buildingPreview' | 'studio.bridgePreview' | 'studio.buildingPreviewView' | 'studio.buildingPreviewStop' | 'studio.buildingTextureProvenance' | 'studio.buildingGraphOverlay' | 'studio.buildingInspect' | 'studio.buildingGenerate' | 'studio.bridgeGenerate' | 'studio.cavernsGraphInspect' | 'studio.planetSceneBody' | 'studio.planetForestMove' | 'studio.planetForestArm' | 'studio.planetForestPlant' | 'studio.planetForest' | 'studio.planetForestSet' | 'studio.physisNature' | 'studio.physisRemoteFields' | 'studio.physisFieldEdit' | 'studio.physisLive' | 'studio.planetForestLive' | 'studio.worldProcessDiagnostics' | 'studio.evolveState' | 'studio.evolveLayer' | 'studio.worldProcessAreaPreview' | 'studio.worldProcessGroupPivot' | 'studio.worldProcessAreaBatchResize' | 'studio.renderLighting' | 'studio.renderLightingSet' | 'studio.nereidFlow' | 'studio.nereidFlowSet' | 'studio.gameEntities' | 'studio.gameSelectEntity' | 'studio.gameInspect' | 'studio.gameDevices' | 'studio.gameDevice' | 'studio.gameControl' | 'studio.gameMarkup' | 'studio.sceneMarkup' | 'studio.markupHistory' | 'studio.legacyCameraBookmarks' | 'studio.standalonePlay' | 'studio.placeGroup' | 'studio.networkPlay' | 'studio.gameStart' | 'studio.gameStop' | 'studio.scriptWatch' | 'studio.gameScriptLog' | 'studio.gameState' | 'studio.projectRule' | 'studio.project' | 'studio.newMap' | 'studio.openMap' | 'studio.saveAs' | 'studio.playerStartPick' | 'studio.areaPick' | 'studio.roadPick' | 'studio.mapRegions' | 'studio.selectedRoadSet' | 'studio.mapRegionName' | 'studio.mapArea' | 'studio.mapPlayer' | 'studio.mapProperties' | 'studio.mapPropertiesSet' | 'studio.hierarchyGroups' | 'studio.entityCatalog' | 'studio.entityCreate' | 'studio.entityDelete' | 'studio.entityDuplicate' | 'studio.snapshot' | 'studio.propertiesFor' | 'studio.inspect' | 'studio.componentCatalog' | 'studio.componentAdd' | 'studio.componentRemove' | 'studio.setProperties' | 'studio.entitiesDelete' | 'studio.entitiesDuplicate' | 'studio.entityFlags' | 'studio.assetPlace' | 'studio.rules' | 'studio.rulesSet' | 'studio.windowOpen' | 'studio.windowClose' | 'studio.windowBroadcast' | 'studio.windowTitle' | 'studio.buildFileTextureSize' | 'studio.buildFileExclusion' | 'studio.buildFileCompression' | 'studio.buildRemoveFileRule' | 'studio.buildSplitLimit' | 'studio.buildSplitMode' | 'studio.buildCompression' | 'studio.buildGameWindow' | 'studio.buildProtection' | 'studio.buildSize' | 'studio.buildWebGraphics' | 'studio.buildMarkup' | 'studio.buildAtlasEnabled' | 'studio.buildAtlasFixSizes' | 'studio.buildAtlasPage' | 'studio.buildInfo' | 'studio.buildToolchain' | 'studio.openProjectStudio' | 'studio.buildNativeProject' | 'studio.installBuildTools' | 'studio.buildStart' | 'studio.buildLog' | 'studio.buildEstimate' | 'studio.buildCancel' | 'studio.buildReveal' | 'studio.entitiesAlign' | 'studio.history' | 'studio.historyJump' | 'studio.ops' | 'studio.op' | 'studio.agentInfo' | 'studio.sceneBrush' | 'studio.splineEdit' | 'studio.hub' | 'studio.hubTemplates' | 'studio.wizardDictation' | 'studio.wizardFetchArt' | 'studio.wizardArt' | 'studio.wizardCreate' | 'studio.wizardOptions' | 'studio.pluginManager' | 'studio.pluginProgress' | 'studio.pluginWindows' | 'studio.pluginWindow' | 'studio.pluginRuntime' | 'studio.pluginModule' | 'studio.pluginOpClaim' | 'studio.pluginOpReply' | 'studio.pluginRuntimeReport' | 'studio.wizardPlan' | 'studio.hubForget' | 'studio.projectPort' | 'studio.portFolder' | 'studio.openImported' | 'studio.hubOpen' | 'studio.hubCreate' | 'studio.stats' | 'studio.gpuStats' | 'studio.keepPlayChanges' | 'studio.contextMenu' | 'studio.contextAction' | 'studio.extensions' | 'studio.extensionAction' | 'studio.extensionCreate' | 'studio.lensPreview' | 'studio.attachmentsPreview' | 'studio.attachmentsGet' | 'studio.attachmentsSet' | 'studio.agentStart' | 'studio.agentStop' | 'studio.agentReset' | 'studio.inputConflicts' | 'studio.inputGet' | 'studio.inputSet' | 'studio.assetAudit' | 'studio.tileAtlas' | 'studio.assetThumbnail' | 'studio.assetUsage' | 'studio.entityMove' | 'studio.select' | 'studio.setProperty' | 'studio.save' | 'studio.undo' | 'studio.redo' | 'studio.viewportRect' | 'studio.viewportInput' | 'studio.openProject' | 'studio.assets' | 'studio.assetByGuid' | 'studio.assetReferences' | 'studio.assetMetaPatch' | 'studio.assetFolderCreate' | 'studio.assetMovePreview' | 'studio.assetImportPreview' | 'studio.assetTransferCommit' | 'studio.lighting' | 'studio.lightingSet' | 'studio.lightAdd' | 'studio.lightUpdate' | 'studio.lightDelete' | 'studio.materials' | 'studio.materialPatch' | 'studio.materialCreate' | 'studio.materialPreview' | 'studio.shaderGraphs' | 'studio.shaderGraphGet' | 'studio.shaderGraphValidate' | 'studio.shaderGraphSave' | 'studio.shaderGraphCatalog' | 'studio.facialRigList' | 'studio.facialRigGet' | 'studio.facialRigValidate' | 'studio.facialRigSave' | 'studio.facialPreviewBind' | 'studio.facialPreviewControls' | 'studio.facialPreviewInfo' | 'studio.humanAppearanceInfo' | 'studio.humanAppearanceApply' | 'studio.humanAppearanceSave' | 'studio.humanAppearanceLoad' | 'studio.humanAppearanceList' | 'studio.humanAppearanceFromAsset' | 'studio.humanWardrobeFromAsset' | 'studio.humanPreviewAnimation' | 'studio.humanStudioLighting' | 'studio.humanFaceFitScan' | 'studio.humanHeadBodyImport' | 'studio.humanWardrobeInfo' | 'studio.humanCharacterBuild' | 'studio.humanCharacterBuildStatus' | 'studio.wind' | 'studio.windSet' | 'studio.humanAppearanceThumbnails' | 'studio.humanLookCapture' | 'studio.humanCamera' | 'studio.humanCompare' | 'studio.humanRuler' | 'studio.humanClipList' | 'studio.humanClipAdd' | 'studio.humanClipRemove' | 'studio.humanMakeupAlign' | 'studio.humanTryOn' | 'studio.humanPlaceInGame' | 'studio.humanPackageList' | 'studio.humanPackageExport' | 'studio.humanPackageImport' | 'studio.humanFacePick' | 'studio.humanSculpt' | 'studio.humanSculptStroke' | 'studio.humanSculptUndo' | 'studio.humanCreatorInfo' | 'studio.humanCreatorSet' | 'studio.humanCreatorPreset' | 'studio.humanCreatorUndo' | 'studio.humanCreatorRedo' | 'studio.humanCreatorRoute' | 'studio.humanCreatorRig' | 'studio.humanCreatorSkin' | 'studio.humanCreatorNew' | 'studio.humanCreatorSave' | 'studio.humanCreatorLoad' | 'studio.humanCreatorList' | 'studio.humanCreatorPreview' | 'studio.humanMetaHuman' | 'studio.gameProfile' | 'studio.computeProfile' | 'studio.deviceTelemetry' | 'studio.gameAiDataset' | 'studio.gameRegions' | 'studio.gameEdit' | 'studio.projectHistory' | 'studio.projectHistoryStep' | 'studio.assetHistory' | 'studio.assetHistoryStep' | 'studio.agentHistoryStep' | 'studio.agentUndoAll' | 'studio.agentBatchPreview' | 'studio.agentBatchApply' | 'studio.previewPlayChanges' | 'studio.assetDependencyPage' | 'studio.assetDelete' | 'studio.assetRecoveryQuota' | 'studio.assetTrashBatchReview' | 'studio.assetTrashBatchApply' | 'studio.assetHistoryResetReview' | 'studio.assetHistoryResetApply' | 'studio.assetTrashList' | 'studio.assetTrashReview' | 'studio.assetTrashApply' | 'studio.spectraPackageChoose' | 'studio.spectraAssetCheck' | 'studio.spectraPreview' | 'studio.rulesDocument' | 'studio.rulesDocumentSave' | 'studio.materialsToFiles' | 'studio.shaderGraphPreview' | 'studio.materialPublicationRollbackPreview' | 'studio.materialPublicationRollbackEmpty' | 'studio.materialPublicationQuarantine' | 'studio.materialPublicationRestore' | 'studio.materialPublicationRetry' | 'studio.materialPublicationFinalize' | 'studio.materialPublicationRepair' | 'studio.collabStatus' | 'studio.collabHost' | 'studio.collabJoin' | 'studio.collabLeave' | 'studio.collabPresence' | 'studio.collabFollow' | 'studio.collabHistory' | 'studio.collabDiscardRecovery' | 'studio.entitiesAssign' | 'studio.projectMigration' | 'studio.projectMigrationApply';
export interface StudioSceneBrush { armed: boolean; kind: 'terrain' | 'sparse' | 'paint' | 'region' | 'tiles' | 'field' | 'objects' | 'scatter' | 'road' | 'river' | 'caverns';
  sparseMode:'create'|'raise'|'lower'; chunkMetres:number; sparseChunks:number; depthCm:number;
  planet:boolean; layerNames?:string[]; terrainGrid:'auto'|'base'|'detail'; detailScale:number; targetHeight:number; pickHeight:boolean;
  op: 'set' | 'raise' | 'lower' | 'smooth' | 'flatten' | 'noise' | 'erode' | 'stamp'; stamp:'crater'|'mesa'|'dunes'|'rocks'; angle:number; hardness:number; seed:number; radius: number; strength: number; layer: number; tile: string; fixedTile: number; regionLetter: string; regionBorders: boolean; field: string;
  fieldPlayer: number; fieldMode: 'set' | 'add' | 'max' | 'erase'; value: number; type: string; owner: number; count: number; spread: number; roadType: string; width: number; caveMode?: 'carve'|'fill'|'shaft'; caveY?: number; caveDepth?:number; caveSurface?: boolean;
  /** Vegetation & objects brush (terrain_scatter). */
  scatterTypes?: string[]; density?: number; spacing?: number; maxSlope?: number; minHeight?: number; maxHeight?: number; scaleMin?: number; scaleMax?: number; randomYaw?: boolean; scatterErase?: boolean }
export interface StudioStats { map: string; width: number; height: number; entities: number; players: number; roads: number; ruleTypes: number;
  undoSteps: number; dirty: boolean; sceneFrameMs: number; sceneFrames: number;
  types: Array<{ type: string; count: number }>; owners: Array<{ owner: number; name: string; count: number }> }
export interface StudioGpuTexture { id: number; dimension?: string; format: string; width: number; height: number; depth: number; layers: number; mips: number; samples: number; renderTarget: boolean; bytes: number }
export interface StudioCavernsBudgets { perSourceBytes:number; perShardBytes:number; deviceBytes:number; perSourceUploadBytes:number; perShardUploadBytes:number; deviceUploadBytes:number }
export interface StudioCavernsPreview {
  budgets:StudioCavernsBudgets;
  planetaryChart?:boolean; previewResolution?:string; previewSpacingCm?:string;
  globeBody?:string; globeReady?:boolean; globeError?:string;
  chartSlots?:string; exactChartSlots?:string; chartLodFallback?:boolean;
  terrainCutEntrances?:string; terrainRejectedEntrances?:string; terrainTriangles?:string;
  terrainCutDiagnostic?:string; terrainCutSupported?:boolean;
  sparseTerrainResident?:string; sparseTerrainAuthored?:string; sparseTerrainDiagnostic?:string;
  sparseCertifiedEdges?:string; sparsePlannedOpenings?:string;
  rimGroupReady?:boolean; rimGroupPending?:boolean; rimDiagnostic?:string;
  enabled:boolean; isolate:boolean; paging:boolean; visible:boolean; visualOnly:true; error:string;
  sourceRevision?:string; tracked?:string; ready?:string; pendingCpu?:string; retirePending?:string;
  activeShards?:string; stagedShards?:string; retiredScenes?:string;
  activeSourceBytes?:string; stagedSourceBytes?:string; retiredSourceBytes?:string;
  activeStrataArenaBytes?:string; stagedStrataArenaBytes?:string; retiredStrataArenaBytes?:string;
  pageTransfers?:string; pageDeferrals?:string;
}
export interface PrismaViewReport {
  id:string; sequence:string; quality:string; width:number; height:number; hdr:boolean; sceneReady:boolean;
  compositorPasses:number; shaderGraphTextures:number; shaderGraphFallback:boolean;
  autoExposureTextureSlot:number; autoExposureHighlightRejection:number; autoExposureFrozen:boolean;
  autoExposureRegionMetered:boolean; autoExposureBoxMetered:boolean; manualExposureEncoded:boolean; manualExposureEV:number;
  reactiveInputSupplied:boolean; reactiveInputAccepted:boolean; objectVelocityInputAccepted:boolean;
  reactiveWithoutObjectVelocity:boolean; motionBlurReactiveEdgesEnabled:boolean;
  effects:{type:string;requested:boolean;pipelinePrepared:boolean;encoded:boolean;degraded:boolean;reason:string}[];
}
export interface StudioGpuStats { prisma?:Record<string,PrismaViewReport[]>; history: Array<[number, number, number?]>; frames: number; drawCalls?: number; error?: string; gpu?: { textures: StudioGpuTexture[]; totalBytes: number } }
export interface LuaMenuEntry { id?: string; label?: string; scope?: string; element?: string; visible?: boolean; enabled?: boolean; checked?: boolean; shortcut?: string; children?: LuaMenuEntry[] }
export interface StudioExtensionWidget { kind: string; id?: string; label?: string; value?: string | number | boolean; min?: number; max?: number; step?: number; children?: StudioExtensionWidget[]; map?:string; camera?:Partial<StudioPreviewCamera>; cameraRevision?:string|number }
export interface StudioLuaInspectorRequest { scope: StudioGraphDocumentScope; ids: string[]; all: boolean; op?: 'append' | 'remove' | 'save'; value?: unknown; source?: string; exists?: boolean; expected?: string }
export interface StudioExtensions { source?: string; example?: string; controls?: unknown; values?: unknown; path: string; exists: boolean; error?: string; widgets?: StudioExtensionWidget[]; gizmos?: unknown[] }
export interface StudioAttachmentItem { model: string; socket: string; enabled?: boolean; id?: string; animated?: boolean; animationGraph?: string; local?: number[]; childWorld?: number[] }
export interface StudioAttachmentDoc { parent: string; attachments: StudioAttachmentItem[] }
export interface StudioAttachmentsResult { path: string; exists: boolean; error?: string; document: StudioAttachmentDoc }
/** A project template: an installed sample game (catalog package), or a catalog package ("pkg:<id>", source "catalog"). */
export interface StudioTemplate { id: string; name: string; description: string; genre: string; maps: number;
  source?: 'engine' | 'catalog'; official?: boolean; version?: string; size?: number; preview?: string }
export interface WizardPlanInput {
  artDir: string; verifyLevels: boolean;
  studio: string; version: string; languages: string[]; platforms: string[]; seed: number;
  mapSize: string; difficultyCurve: string; bossEvery: number; keepTemplateMaps: boolean; startResourcesPercent: number;
  tutorialForced: boolean; tutorialSkippable: boolean; tutorialDim: boolean; hints: boolean;
  metaIdea: string; currencies: string[]; upgrades: boolean; shop: boolean; daily: boolean; profileScreen: boolean;
  xpPerLevel: number; ads: boolean; interstitialEvery: number; purchases: boolean; stores: string[];
  paletteFromArt: boolean; brandingFromArt: boolean;
  title: string; idea: string; genre: string; features: string[]; orientation: string; tutorial: string; mapPreset: string; levels: number;
}
export interface StudioHub { recent: Array<{ dir: string; name: string; lastOpened: number; exists: boolean }>;
  templates: StudioTemplate[]; defaultLocation: string }
export interface StudioAgentChange { op: string; args: string; ok: boolean; undoable: boolean; position: number; error?: string;
  scope?:'map'|'project'|'assets'|'untracked'; historyId?:string; historyVersion?:string; applied?:boolean; canUndo?:boolean; canRedo?:boolean }
export interface StudioAgentBatch {direction:'undo'|'redo';available:boolean;reason?:string;token?:string;steps?:Array<{scope:'map'|'project'|'assets';historyId:string}>}
export interface StudioAgentInfo { hasWizardBrief?: boolean; wizardBrief?: string; hasWizardReport?: boolean; wizardReport?: string; lines: string[]; total: number; running: boolean; port: number; clients: number; changes: StudioAgentChange[];
  startPosition: number; historyVersion?:string; batchUndo?:StudioAgentBatch; batchRedo?:StudioAgentBatch; cli: string; codexCli?: string; runClient?: string; mcp: boolean; conversation: boolean; result?: string }
// World maintenance uses decimal strings for uint64 values, never JS numbers.
export interface StudioWorldRegion {cell:[number,number,number];live:number;materialized:number}
export interface StudioWorldStatus {
  handoff?:{worldId:string;seed:string;minimumTick:number};
  mode:'offline';tick:number;sequence:string;generation:string;revision:string;
  historyFloor:string;retiredFloor:string;nextIdentity:string;
  live:number;tombstones:number;capacity:number;materialized:number;
  ledgerArchiveBytes:string;checkpointBytes:string;regionCount:number;
  regionsTruncated:boolean;regions:StudioWorldRegion[];error?:string;
}
/** Read-only snapshot of the hosted Game ECS, never a finalized disk save. */
export type StudioGameProfile =
  {available:false;epoch:string;reason:string} |
  {available:true;epoch:string;active:boolean;paused:boolean;target:number;tick:number;tickRate:number;
    historyMs:number[];totalMs:number;systemsMs:number;systemCount:number;
    /** Systems with a SystemAccess declaration (ECS-only rule); the rest are counted as debt. */
    declaredSystems?:number;
    rows:Array<{index:number;name:string;totalMs:number;declared?:boolean;stage?:string;reads?:number;writes?:number;structural?:boolean}>};
export type StudioComputePath='cpu'|'gpu';
export type StudioComputeMode='auto'|'cpu'|'gpu';
export interface StudioComputeStats {cpuCalls:number;gpuCalls:number;cpuMs:number;gpuHostMs:number;gpuMs:number;gpuTimed:number;uploadBytes:number;readbackBytes:number}
export interface StudioComputeTwin {
  id:string;area:string;check:'bit-exact'|'tolerance'|'conservative'|'exempt';cpu:string;gpu:string;switchableLive:boolean;
  live?:boolean;mode?:StudioComputeMode;path?:StudioComputePath;gpuAvailable?:boolean;elements?:number;
  cpuMsPerElement?:number;gpuMsPerElement?:number;avgCpuMs?:number;avgGpuMs?:number;last?:StudioComputeStats;captured?:StudioComputeStats;
}
export interface StudioComputeSwitch {frame:number;twin:string;from:StudioComputePath;to:StudioComputePath;reason:string;cpuMs:number;gpuMs:number}
export type StudioComputeProfile = {epoch:string;controllable:boolean;twins:StudioComputeTwin[]} & (
  {available:false;reason:string} |
  {available:true;device:string|null;frames:number;load:{cpuFrameMs:number;gpuFrameMs:number};
    history:Array<[number,number,number,number]>;capture:{active:boolean;target:number;frames:number;droppedGpuScopes:number};
    switches:StudioComputeSwitch[]});
/** Device Telemetry window (apps/studio-native/StudioTelemetry.h, tools/telemetry/telemetry_server.py). */
export interface StudioTelemetryDevice {platform:string;model:string;gpu:string;os:string[];ramMiB:number;sessions:number;playedMin:number;frames:number;
  p50Ms:number;p95Ms:number;slowShare:number;peakMiB:number;thermalKnown:boolean;hotShare:number|null;throttledShare:number;crashes:number}
export interface StudioTelemetryCrashGroup {signature:string;type:string;name:string;message:string;count:number;sessions:number;devices:string[];
  versions:string[];lastSeen:number;topFrame:string;frames:string[]}
export interface StudioTelemetrySummary {schema:number;generated:number;
  totals:{sessions:number;devices:number;intervals:number;crashes:number;crashFreeSessions:number|null;p50Ms:number;p95Ms:number;throttledSessions:number};
  devices:StudioTelemetryDevice[];crashGroups:StudioTelemetryCrashGroup[];versions:Array<{version:string;sessions:number;crashes:number;p95Ms:number}>}
export interface StudioTelemetryCrash {signature:string;type:string;name:string;message:string;count:number;sessions:number;frames:string[];
  versions:string[];builds:string[];os:string[];devices:Array<{device:string;count:number}>;uptimeSec:number[];lastSeen:number}
/** Collaborative session (docs/collab.md): MapCollabSession::status(). Peers are other participants. */
export interface StudioCollabPeerState {selection?:string[];camera?:{pos:number[];target:number[];fov?:number};
  cursor?:{x:number;y:number;z:number};lease?:string[];panel?:string;field?:string;status?:string;agent?:{name:string;status?:string}}
export interface StudioCollabPeer {actor:number;name:string;color:string;kind:'human'|'agent'|string;online:boolean;state:StudioCollabPeerState}
export interface StudioCollabChange {seq:number;actor:number;by?:string;label:string}
export interface StudioCollabStatus {active:boolean;hosting?:boolean;invite?:string;address?:string;online?:number;
  relay?:{url:string;registered:boolean;error?:string};
  link?:'joined'|'connecting'|'offline';actor?:number;seq?:number;pending?:number;canUndo?:boolean;canRedo?:boolean;undoLabel?:string;
  agentCanUndo?:boolean;agentCanRedo?:boolean;recent?:StudioCollabChange[];peers?:StudioCollabPeer[];error?:string;
  files?:{shared:number;written:number;backedUp:number;backupFolder?:string;error?:string};
  recovery?:{map?:string;changes?:number;startedMs?:number;lastMs?:number;error?:string}}
export interface StudioCollabHistoryEntry {seq:number;time?:number;actor:number;name:string;by?:string;label:string}
export interface StudioCollabIdentity {name?:string;color?:string;kind?:'human'|'agent'}
export interface StudioDeviceTelemetry {configured:boolean;server:string;token:boolean;fetching:boolean;error:string;fetchedAt:number;
  summary:StudioTelemetrySummary|null;crash:StudioTelemetryCrash|null;hint?:string}
export type StudioSimulationLodDiagnostics =
  {available:false} | {available:true;tick:number;hot:number;warm:number;cold:number;executed:number;deferred:number};
export type StudioLiveWorldRegions =
  {active:boolean;available:false;epoch:string;tick:number;reason:string} |
  (Pick<StudioWorldStatus,'revision'|'historyFloor'|'retiredFloor'|'nextIdentity'|'live'|'tombstones'|'capacity'|'materialized'|'ledgerArchiveBytes'|'regionCount'|'regionsTruncated'|'regions'> &
  {active:true;available:true;epoch:string;tick:number;durabilityKnown:false;simulationLod:StudioSimulationLodDiagnostics});
export interface StudioWorldBackup {
  generation:string;active:boolean;status:string;sequence?:string;revision?:string;
}
export interface StudioWorldRetention {
  valid:boolean;overBudget:boolean;retainedBytes:string;removeGenerations:string[];
}
export interface StudioWorldCleanup extends StudioWorldRetention {
  ok:boolean;removed:string[];failedGeneration:string;
}
export interface StudioWorldPage {
  revision:string;historyFloor:string;bootstrap:boolean;resetRequired:boolean;more:boolean;next:string;
  records:Array<{id:string;revision:string;cell:[number,number,number];live:boolean}>;
}
export interface StudioWorldJob {
  state:'idle'|'running'|'succeeded'|'failed'|'cancelled';
  id?:string;project?:string;operation?:string;phase?:string;
  cancelRequested?:boolean;cancelAllowed?:boolean;error?:string;result?:unknown;
  progress?:{checkpointBytes?:string;checkpointTotal?:string;walBytes?:string;frames?:string;sequence?:string;assetsRead?:string;assetsTotal?:string};
}
export interface StudioSimulationLodConfig {
  enabled:boolean;hotCells:number;warmCells:number;warmTicks:number;coldTicks:number;
}
export interface StudioSimulationLodSettings extends StudioSimulationLodConfig {
  authored:boolean;requiresRestart:boolean;
}
export interface StudioRegionResidencyConfig {
  enabled:boolean;radius:number;maxTransitionsPerTick:number;
}
export interface StudioRegionResidencySettings extends StudioRegionResidencyConfig {
  ownership:boolean;requiresRestart:boolean;
}
export interface AuthorityPair {
  id:string;world:string;stopping:boolean;done:boolean;
  workers:{port:number;pid:number;state:string;tick:number;starts:number;reason:string}[];
}
export interface StudioWorldOps {
  world_save_pool_status:{params:Record<string,never>;result:{available:boolean;pools:AuthorityPair[]}};
  world_save_pool_start:{params:{world:string;seed:string;minimumTick:number;primary:number;standby:number};result:AuthorityPair};
  world_save_pool_stop:{params:{id:string};result:AuthorityPair};
  world_save_pool_restart:{params:{id:string;port:number};result:AuthorityPair};
  world_save_list:{params:Record<string,never>;result:{worlds:string[]}};
  world_save_create:{params:{world:string;seed:string};result:StudioWorldStatus};
  world_save_status:{params:{world:string;seed:string};result:StudioWorldStatus};
  world_save_checkpoint:{params:{world:string;seed:string;retainRevisions:string};result:StudioWorldStatus};
  world_save_backups:{params:{world:string;seed:string;verify:boolean};result:{complete:boolean;backups:StudioWorldBackup[]}};
  world_save_retention_preview:{params:{world:string;seed:string;keepPrevious:string;maxBytes:string};result:StudioWorldRetention};
  world_save_retention_apply:{params:{world:string;seed:string;keepPrevious:string;maxBytes:string;expectedGenerations:string[]};result:StudioWorldCleanup};
  world_save_fork:{params:{world:string;seed:string;generation:string;newWorld:string};result:{ok:boolean;world:string}};
  world_save_page:{params:{world:string;seed:string;after:string;limit:string;bootstrap:boolean;expectedRevision:string};result:StudioWorldPage};
}

export interface StudioToolOp { name: string; description: string; schema: unknown; readOnly: boolean }
export interface StudioInputControl { device: string; code: string | number; deviceIndex?: number }
export interface StudioInputModifier {
  type: 'scale' | 'negate' | 'deadzone' | 'swizzle' | 'normalize';
  x?: number; y?: number; z?: number; threshold?: number; order?: number[];
}
export interface StudioInputTrigger {
  type: 'down' | 'pressed' | 'released' | 'hold' | 'tap' | 'doubleTap' | 'holdAndRelease' | 'pulse' | 'chord' | 'notChord';
  seconds?: number;
  action?: string;
}
export interface StudioInputAsset {
  version: 1;
  actions: Array<{ name: string; type: 'bool' | 'axis1D' | 'axis2D' | 'axis3D'; modifiers?: StudioInputModifier[]; triggers?: StudioInputTrigger[] }>;
  contexts: Array<{ name: string; priority?: number; active?: boolean;
    mappings: Array<{ id?: number; action: string; control: StudioInputControl; modifiers?: StudioInputModifier[]; triggers?: StudioInputTrigger[]; consume?: boolean }> }>;
}
export interface StudioInputInfo { presets?: { fps: StudioInputAsset; rts: StudioInputAsset; xr?: StudioInputAsset }; asset: StudioInputAsset; exists: boolean; path: string; error?: string; keys: string[]; padButtons: string[]; padAxes: string[]; xrButtons?: string[]; xrAxes?: string[]; devices: string[] }
export type HumanCreatorFieldKind = 'number' | 'integer' | 'string' | 'color' | 'bone' | 'bones';
export interface HumanCreatorField { key:string; label:string; kind:HumanCreatorFieldKind; min?:number; max?:number; step?:number }
export interface HumanCreatorSection { id:string; title:string; hint:string; fields:HumanCreatorField[] }
export interface HumanCreatorRoute { channel:string; target:string; gain:number }
export interface HumanCreatorDocument { version:1; dna:Record<string,any>; rigCorrections:{version:1;offsets:{node:string;translation:[number,number,number]}[]}; skinWeights:{version:1;edits:{vertex:number;joint:string;weight:number}[]}|null; routes:HumanCreatorRoute[] }
export interface HumanCreatorInfo { revision?:number; schema?:HumanCreatorSection[]; document:HumanCreatorDocument|{dna:Record<string,any>}; presets?:string[];
  canUndo?:boolean; canRedo?:boolean; rigCanUndo?:boolean; rigCanRedo?:boolean; skinCanUndo?:boolean; skinCanRedo?:boolean; dirty?:boolean;
  catalog?:{nodes:string[];targets:string[];channels:string[];vertices:number;error:string};
  preview?:StudioFacialPreviewBinding & {creator?:boolean} }
export interface HumanSculptState { armed:boolean; radius:number; strength:number; mode:'push'|'pull'; symmetry:boolean; strokes:number; preview:StudioFacialPreviewBinding }
export type HumanCreatorUndoTarget = 'dna' | 'rig' | 'skin';
export interface HumanLook { version: 1; hairstyle?: string; values: Record<string,number>; materials: Record<string,string> }
export interface HumanLookField { key:string; label:string; min:number; max:number; initial:number }
export interface HumanPreviewAnimationSettings {pose:string;playing:boolean;faceIdle:boolean;speed:number;automaticLod?:boolean;expression?:string;clip?:string}
export interface HumanStudioLightingSettings {preset:string;rotation:number;gain:number;backdrop:boolean}
export interface HumanStudioLightingInfo {settings:HumanStudioLightingSettings;presets:{id:string;label:string;sources:number}[]}
export interface HumanBodyMeasurements { sourceCm:number; heightCm:number; kneeCm:number; hipCm:number }
export interface HumanPreset { name: string; look: HumanLook; modelGuid?: string; face?: HumanFaceShape | null }
export interface HumanFaceShape {version:1;identities?:Record<string,number>;meshes:string[];values:Record<string,number>;landmarks:{from:[number,number,number];to:[number,number,number];radius:number;weight:number}[]}
export interface HumanLookInfo {face:HumanFaceShape|null;faceSchema:{key:string;label:string;min:number;max:number}[];schema:HumanLookField[];look:HumanLook;preview:StudioFacialPreviewBinding}
export interface StudioBuildingFunction { id: string; name: string; width: number; height: number; depth: number }
export type StudioBuildingRoofProfile = 'flat'|'gable'|'shed'|'barrel'|'hip'|'dome'|'terrace'|'pagoda';
export interface StudioBuildingStyle { id: string; name: string; setting: string; functions: StudioBuildingFunction[]; materials?: string[]; recommendedRoof?:StudioBuildingRoofProfile; surfaces?: Record<string,{pattern:string;seed:number;resolution?:number}> }
export interface StudioBridgeOption { id: string; name: string }
export interface StudioBuildingCatalog { styles: StudioBuildingStyle[]; bridgeSchemes?: StudioBridgeOption[]; bridgeMaterials?: StudioBridgeOption[] }
export interface StudioBuildingSurfacePreview { style:string; slot:string; resolution:number; maps:Array<{channel:string;label:string;url:string}> }
export type StudioBuildingFeatureKind = 'large-gate' | 'small-gate' | 'personnel-door' | 'sliding-roof' | 'window' | 'stairs' | 'elevator' | 'fire-escape' | 'ladder';
export type StudioBuildingStairKind = 'switchback' | 'public-u' | 'straight' | 'spiral';
export type StudioBuildingStairMaterial = 'rc' | 'steel' | 'timber' | 'stone';
export type StudioBuildingElevatorShaft = 'open' | 'concrete' | 'steel-frame' | 'glass';
export type StudioBuildingFeatureSide = 'front' | 'back' | 'left' | 'right';
export interface StudioBuildingFeature {
  kind: StudioBuildingFeatureKind;
  side: StudioBuildingFeatureSide;
  wallLine?:number; // -1 outer envelope; otherwise zero-based facade grid line
  balconyDepth?:number;
  balconySupport?:'cantilever'|'columns';
  stairKind?:StudioBuildingStairKind;
  stairMaterial?:StudioBuildingStairMaterial;
  shaftKind?:StudioBuildingElevatorShaft;
  safetyCage?:boolean;
  roofAccess?:boolean;
  operable?:boolean; // windows only: runtime double-hung sash
  landingDepth?:number;
  count: number;
  width: number;
  height: number;
  depth: number;
  open: number;
  position: number; // <0 auto; wall axis or roof X in metres
  positionZ: number; // roof Z; <0 auto
  spacing: number; // minimum clear gap between grouped openings, metres
  floor: number; // zero-indexed storey for windows
  sill: number; // window sill above its storey's floor
}
export type StudioBuildingRoomUse='lounge'|'bedroom'|'kitchen'|'office'|'meeting'|'workshop'|'storage'|'retail'|'circulation'|'empty';
export interface StudioBuildingDamageZone {kind:'wall'|'window'|'roof';minimum:[number,number,number];maximum:[number,number,number]}
export type StudioBuildingWindowLighting = 'day' | 'evening' | 'all';
export interface StudioBuildingRequest {
  setting: string; style: string; function: string;
  width: number; height: number; depth: number; seed: number;
  floors?: number; roomsX?: number; roomsZ?: number;
  footprint?:string[];
  floorFootprints?:string[][];
  walkableSetbacks?:boolean;
  cornerChamfers?:[number,number,number,number];
  damageZones?:StudioBuildingDamageZone[];
  interiorProfile?:'none'|'residential'|'office'|'industrial'|'commercial'|'mixed';
  furnitureDensity?:number;
  interiorLighting?:boolean; interiorDecor?:boolean;
  roomUses?:Array<{floor:number;x:number;z:number;use?:StudioBuildingRoomUse;furnitureDensity?:number;lighting?:boolean;decor?:boolean}>;
  mode?: 'features' | 'preset';
  features?: StudioBuildingFeature[];
  materialBindings?: Record<string,string>; // authored style slot -> project materials.json name
  textureResolution?:128|256|512;
  uniqueAtlas?:boolean;
  generateVisualLods?:boolean;
  detailMode?:'standard'|'strata';
  targetTriangles?:number;
  footingDepth?:number;
  windowLighting?:StudioBuildingWindowLighting;
  facadeSign?:string;
  roofParapet?:boolean;
  pgsExterior?:boolean;
  roofProfile?:StudioBuildingRoofProfile; roofRise?:number;
}
export type StudioBridgeScheme =
  | 'beam' | 'continuous-beam' | 'cantilever' | 'frame' | 'frame-suspended'
  | 'arch-under' | 'arch-through' | 'truss-deck' | 'truss-through'
  | 'cable-stayed' | 'suspension' | 'combined'
  | 'movable-bascule' | 'movable-lift' | 'movable-swing' | 'pontoon';
export type StudioBridgeMaterial = 'steel' | 'rc-prestressed' | 'rc-precast' | 'stone' | 'timber';
export interface StudioBridgeRequest {
  style: string;
  scheme: StudioBridgeScheme;
  material: StudioBridgeMaterial;
  length: number;
  width: number;
  deckHeight: number;
  waterLevel: number;
  footingDepth: number;
  spans: number;
  openFraction?: number;
  liftClearance?: number;
  sidewalks: boolean;
  streetLamps: boolean;
  seed: number;
  detailMode?: 'standard' | 'strata';
  targetTriangles?: number;
  generateVisualLods?: boolean;
  textureResolution?: 128 | 256 | 512;
}
export interface StudioBridgeGenerated {
  path: string; guid: string; bytes: number; triangles: number;
  scheme: string; material: string;
  mainSpan: number; girderDepth: number; deckTopY: number;
  clearNavigationHeight: number; trafficPassable: boolean;
  piers: number; pontoons: number; visualLods: number;
}
export interface StudioBuildingPreview {
  seed: number; triangles: number; vertices: number; materials: number;
  width: number; height: number; depth: number;
  solids?:number; connections?:number; floors?:number; roomsX?:number; roomsZ?:number; footprint?:string[]; floorFootprints?:string[][];
  footprintPolygon?:Array<[number,number]>;
  removedDamage?:Array<StudioBuildingDamageZone & {zone:number}>;
  visualLods?:Array<{detailLevel:number;maxPixels:number;triangles:number;vertices:number}>;
  visualGroups?:Array<{id:string;triangles:number}>;
  roomUses?:Array<{roomId:string;use:StudioBuildingRoomUse}>;
  interiorLights?:Array<{id:string;roomId:string;floor:number;x:number;y?:number;z:number;intensity:number;range:number}>;
  interiorDecor?:Array<{id:string;roomId:string;floor:number;x:number;z:number}>;
  furnitureSockets?:Array<{id:string;furnitureId:string;roomId:string;floor:number;action:string;x:number;y:number;z:number}>;
  furniture?:Array<{id:string;roomId:string;floor:number;kind:string;x0:number;y0?:number;z0:number;x1:number;y1?:number;z1:number}>;
  roofSections?:Array<{x0:number;z0:number;x1:number;z1:number;base:number;rise:number;ridgeAlongX:boolean}>;
  terraces?:Array<{floor:number;x:number;z:number;height:number}>;
  terraceAccess?:Array<{socketId:string;roomId:string;floor:number;x:number;z:number}>;
  balconies?:Array<{socketId:string;floor:number;x:number;z:number;x0:number;z0:number;x1:number;z1:number;height:number;support:'cantilever'|'columns'}>;
  geometry?:import('./graphs/buildingGeometryGraph').BuildingGeometryReport;
  route?:import('./graphs/buildingRoomTopology').BuildingRouteResult;
  topology?: {exteriorApertures?:import('./graphs/buildingRoomTopology').TopologyExteriorAperture[];version:1;rooms:import('./graphs/buildingRoomTopology').TopologyRoom[];connections:import('./graphs/buildingRoomTopology').TopologyConnection[];components:number;withoutElevatorsComponents:number};
  sockets?:Array<{socketId:string;kind:StudioBuildingFeatureKind;
    side:string;featureIndex:number;width:number;height:number;floor?:number;
    open:number;outside:[number,number,number]}>;
}
export interface StudioBuildingGenerated { path: string; recipePath?: string; guid: string; bytes: number; triangles: number }
export interface StudioSpectraCameraSnapshot {
  yaw:number;pitch:number;distance:number;targetX:number;targetY:number;targetZ:number;ortho:boolean;
}
export interface StudioSpectraPreviewState {
  dispatch?:{sequence:number;action:string;elapsedMs:number;failed:number};
  ready:boolean;playing:boolean;gpu:boolean;backend:string;
  tick:number;targetTick:number;timeSeconds:number;
  generation:number;alive:number;error:string;
  gpuOwnedAllocationRequested?:boolean;gpuOwnedAllocation?:boolean;aliveEstimated?:boolean;
  gpuAllocatedCapacity?:number;gpuBytes?:number;gpuLiveCompactions?:number;gpuAllocationBudgetDenied?:number;
  volume?:boolean;hybrid?:boolean;volumeRendered?:boolean;volumeDimension?:number;volumeBytes?:number;volumeImpulse?:boolean;
  functionalVolume?:boolean;functionalParts?:number;functionalActiveParts?:number;functionalMasks?:number;functionalLevel?:number;functionalPrimaryCap?:number;functionalShadowCap?:number;
  speed:number;loop:boolean;
  bursts:number;queuedBursts:number;clearing:boolean;
  checkpoints?:Array<{id:number;tick:number}>;
  checkpointPending?:boolean;
  transferId?:number;
  fileChunk?:string;fileSize?:number;
  checkpointWaitFrames?:number;
  gpuSeedPending?:boolean;
  gpuSeedFailed?:boolean;
  gpuSeedRetries?:number;
  replayReady?:boolean;
  replayPending?:boolean;
  replayAttemptGeneration?:number;
  replayOutcome?:'pending'|'committed'|'failed'|'cancelled'|'';
  replayError?:string;
  capture?:{
    pending:boolean;ready:boolean;captureId?:number;cancelled?:boolean;
    width?:number;height?:number;mime?:'image/jpeg';
    image?:string;error?:string;
    provenance?:{tick?:number;generation?:number;backend?:string;camera?:StudioSpectraCameraSnapshot;background?:string;gpu?:boolean;sampling?:string;replayReady?:boolean;
      frameSerialAtRequest?:number;completedFrameSerialAtRequest?:number;
      submissionFenceAtRequest?:number;completedFenceAtRequest?:number;frameExact?:boolean};
  };
  background:'dark'|'neutral'|'light'|'black';
  grid:boolean;axes:boolean;
  camera?:StudioSpectraCameraSnapshot;
}
export interface StudioParams {
  'studio.sceneInput.get': Record<string,never>;
  'studio.panelInput': {panel:string;viewport:string;widgetSelection?:boolean;samples:StudioPanelInputSample[]};
  'studio.panelInput.voice': {panel:string;viewport:string;action:'grammar'|'start'|'poll'|'stop'|'cancel';
    commands?:{id:number;name:string;patterns:string[]}[];language?:string};
  'studio.panelInput.get': Record<string,never>;
  'studio.panelInput.set': {keys:string[]};
  'studio.previewInput.get': Record<string,never>;
  'studio.previewInput.set': {keys:string[];devices?:StudioNavigationDevices};
  'studio.previewPackage.openInstalled': {package:string;expectedProject:string;maps:string[];picking:boolean};
  'studio.previewSession.open': {map?:string;camera:StudioPreviewCamera;extensionWidget?:string};
  'studio.previewSession.update': {session:string;camera:StudioPreviewCamera};
  'studio.previewSession.input': {session:string;samples:StudioPreviewInputSample[]};
  'studio.previewSession.reload': {session:string};
  'studio.previewSession.submit': {session:string;width:number;height:number};
  'studio.previewSession.poll': {session:string;displayedTicket?:string;knownImage?:string};
  'studio.previewSession.pick': {session:string;ticket:string;generation:string;u:number;v:number};
  'studio.previewSession.close': {session:string};
  'studio.animationRuntime': {project:string;panel:'graph'|'rig'};
  'studio.animationEditorState': {project:string;panel:'graph'|'rig';graph:object|null;dirty:boolean;token:number;error:string};
  'studio.buildingSurfacePreview': {style:string;slot:string;resolution?:128|256|512};
  'studio.buildingPublishMaterial': {style:string;slot:string;name:string;resolution:128|256|512};
  'studio.buildingCatalog': Record<string, never>;
  'studio.buildingStaleMaterials': Record<string, never>;
  'studio.buildingRegenerate': {recipe:string};
  'studio.buildingRecipes': Record<string,never>;
  'studio.buildingReadRecipe': {recipe:string};
  'studio.buildingTextureProvenance': {guid:string};
  'studio.buildingGraphOverlay': {sceneId:string;layers?:number};
  'studio.buildingInspect': StudioBuildingRequest & {routeQuery?:import('./graphs/buildingRoomTopology').BuildingRouteQuery};
  'studio.buildingPreview': StudioBuildingRequest;
  'studio.bridgePreview': StudioBridgeRequest;
  'studio.buildingPreviewView': {token:string;yaw:number;pitch:number;zoom:number;panX:number;panY:number};
  'studio.buildingPreviewStop': {token:string};
  'studio.buildingGenerate': StudioBuildingRequest;
  'studio.bridgeGenerate': StudioBridgeRequest;
  'studio.spectraPreview': {
    expectedProjectPath?:string;
    expectedGeneration?:number;
    action:'status'|'load'|'play'|'pause'|'restart'|'step'|'seek'|'parameter'|'stop'|'cameraReset'|'cameraOrbit'|'cameraZoom'|'stage'|'cameraPreset'|'cameraRestore'|'replayPrepare'|'replayRestore'|'replayCancel'|'checkpointSave'|'checkpointRestore'|'checkpointCancel'|'checkpointFileBegin'|'checkpointFileAppend'|'checkpointFileExport'|'checkpointFileRead'|'checkpointFileImport'|'checkpointFileCancel'|'playback'|'burst'|'clear'|'capture'|'captureStatus'|'captureCancel';
    graph?:Record<string,unknown>;
    tick?:number;
    name?:string;
    value?:number;
    play?:boolean;
    dx?:number;dy?:number;amount?:number;
    background?:'dark'|'neutral'|'light'|'black';
    grid?:boolean;axes?:boolean;
    preset?:'perspective'|'front'|'side'|'top';
    camera?:StudioSpectraCameraSnapshot;
    parameters?:Record<string,number>;
    seed?:number;
    gpuShaderSeed?:number;
    checkpointId?:number;
    offset?:number;chunk?:string;transferId?:number;
    captureId?:number;
    gpuBirthRandom?:boolean;
    gpuOwnedAllocation?:boolean;
    preserveTime?:boolean;
    requireReplayReady?:boolean;
    gpuAllocationSeed?:number;
    speed?:number;loop?:boolean;count?:number;maxSide?:number;
  };
  'studio.worldProcessAreaPreview': {owner:string;revision:number;selectionKey:string;clear?:boolean;scaleNumerator?:number;scaleNumeratorZ?:number;pivot?:'shared'|'individual'|'custom';pivotXcm?:number|null;pivotZcm?:number|null};
  'studio.worldProcessGroupPivot': Record<string,never>;
  'studio.worldProcessAreaBatchResize': {scope?:StudioGraphDocumentScope;entityIds:string[];axis:'x'|'z'|'both';pivot:'shared'|'individual'|'custom';scaleNumerator:number;scaleDenominator:number;scaleNumeratorZ?:number;scaleDenominatorZ?:number;pivotXcm?:number|null;pivotZcm?:number|null};
  'studio.wind':Record<string,never>;
  'studio.collabStatus':Record<string,never>;
  'studio.collabHost':StudioCollabIdentity&{address?:string;port?:number;loopbackOnly?:boolean;recover?:boolean;relay?:string};
  'studio.collabJoin':StudioCollabIdentity&{invite:string;/** Browser participant only: replaces the invite's address (relay+wss:// on HTTPS pages). */address?:string};
  'studio.collabLeave':Record<string,never>;
  'studio.collabPresence':{state:Pick<StudioCollabPeerState,'panel'|'field'|'status'>};
  'studio.collabFollow':{actor:number;mode:'once'|'follow'|'stop'};
  'studio.collabHistory':{limit?:number};
  'studio.collabDiscardRecovery':Record<string,never>;
  'studio.windSet':Partial<WindSettings>;
  'studio.nereidFlow':Record<string,never>;
  'studio.nereidFlowSet':NereidFlowInput;
  'studio.legacyCameraBookmarks': {project:string};
  'studio.standalonePlay': {project:string};
  'studio.placeGroup': {action:'start'}|{action:'start';scene:string;project:string;lifetime:string}|{action:'status';project?:string}|{action:'stop'|'reconnect';generation:string}
    |{action:'simulate';generation:string;profile:PlaceSimulationProfile;client?:1|2};
  'studio.networkPlay': {project:string;mode:'listen'|'connect';address?:string};
  'studio.gameStart': {entry: 'map' | 'menu'; fromScene?: boolean;localSeat?:number;scope?:StudioGraphDocumentScope};
  'studio.gameStop': Record<string,never>;
  'studio.scriptWatch': {restart?:boolean};
  'studio.gameScriptLog': Record<string,never>;
  'studio.markupHistory': {expectedProject:string} & ({action:'historyList'|'historyOrphanRuns'} |
    {action:'historyOpen'|'historyDelete'|'historyCopyText'|'historyExport'|'historyAgentReview'|'historyAgentRuns';historyId:string} |
    {action:'historyAgentStart';historyId:string;agentReviewId:string;client:'codex'|'claude-code'} |
    {action:'historyAgentReference';historyId:string;agentRunId:string;referenceUrl:string} |
    {action:'historyRetention';historyId:string;agentRunId:string;retentionKind:StudioMarkupRetentionKind;target:string} |
    {action:'historyRecheckArm';historyId:string;agentRunId:string} |
    {action:'historyRecheckCancel';historyId:string} |
    {action:'historyRecheckPreview';historyId:string;agentRunId:string;captureId:string} |
    {action:'historyRecheckSave';historyId:string;agentRunId:string;captureId:string;recheckReviewId:string;verdict:StudioMarkupVisualVerdict});
  'studio.gameMarkup': {action:'start';expectedProject:string;expectedEpoch:string}
    | (StudioMarkupScope & {action:'status'|'frame'|'close'})
    | (StudioMarkupScope & {action:'drawingInput';frameEpoch:string;serial:string;samples:StudioPanelInputSample[]})
    | (StudioMarkupScope & {action:'preview';draft:StudioMarkupDraft})
    | (StudioMarkupScope & {action:'historyList'})
    | (StudioMarkupScope & {action:'historyOpen'|'historyDelete';historyId:string})
    | (StudioMarkupScope & {action:'copyText'|'copyImage'|'historySave';previewId:string})
    | (StudioMarkupScope & {action:'inspect';previewId:string;ref:string})
    | (StudioMarkupScope & {action:'objectDraft';previewId:string;ref:string;component:string;field:string;expectedCurrent:string;proposed:string})
    | (StudioMarkupScope & {action:'refresh';serial:string;tick:string})
    | (StudioMarkupScope & {action:'objectPreview';previewId:string;objectReviewId:string})
    | (StudioMarkupScope & {action:'objectAccept';patchId:string;serial:string})
    | (StudioMarkupScope & {action:'objectRollback';patchId:string})
    | (StudioMarkupScope & {action:'historyReviewOutcome';serial:string;redactions:[StudioMarkupPoint,StudioMarkupPoint][]})
    | (StudioMarkupScope & {action:'historySaveOutcome';mode:'metadata'|'comparison';outcomeReviewId?:string});
  'studio.sceneMarkup': {action:'start';expectedProject:string;expectedEpoch:string;document:StudioGraphDocumentScope}
    | (StudioMarkupScope & {action:'status'|'frame'|'close'})
    | (StudioMarkupScope & {action:'drawingInput';frameEpoch:string;serial:string;samples:StudioPanelInputSample[]})
    | (StudioMarkupScope & {action:'preview';draft:StudioMarkupDraft})
    | (StudioMarkupScope & {action:'historyList'})
    | (StudioMarkupScope & {action:'historyOpen'|'historyDelete';historyId:string})
    | (StudioMarkupScope & {action:'copyText'|'copyImage'|'historySave';previewId:string});
  'studio.gameState': { scriptErrors?: boolean; geometryProject?: string; statisticsProject?: string; afterTick?: number; epoch?: string };
  'studio.gameProfile': {expectedProject:string;action:'status'|'start'|'stop';steps?:number};
  'studio.computeProfile': {expectedProject:string;action:'status'|'mode'|'capture'|'stop';twin?:string;mode?:StudioComputeMode;frames?:number};
  'studio.deviceTelemetry': {expectedProject:string;action:'status'|'refresh'|'crash'|'connect';version?:string;platform?:string;days?:number;signature?:string;server?:string;token?:string};
  'studio.gameRegions': {expectedProject:string};
  'studio.gameAiDataset': {expectedProject:string;epoch:string;expectedTick:number};
  'studio.gameEntities': {offset:number;limit:number;query:string;expectedProject?:string;group?:number;path?:string[];collapsed?:string[]};
  'studio.gameSelectEntity': {epoch:string;ref:string;expectedProject:string;focus?:boolean;mode?:"replace"|"add"|"toggle"};
  'studio.gameInspect': {epoch:string;ref:string;expectedProject?:string;traceAction?:'start'|'status'|'stop'|'break'|'continue'|'step';breakDefinition?:number;breakHash?:string;breakKind?:'tree-enter'|'goap-action-queued'|'htn-task'|'htn-method-chosen';breakId?:number};
  'studio.gameEdit': {expectedProject:string;epoch:string;ref:string;expectedTick:number;field:StudioRuntimeEditField['id'];expectedRaw:string;value:string};
  'studio.gameDevices': Record<string,never>;
  'studio.gameDevice': Pick<StudioGameDevice,'id'|'landscape'|'safeArea'>;
  'studio.gameControl': {action:'pause'|'resume'|'step'|'restart'|'checkpointSave'|'checkpointRestore'|'speed1'|'speed2'|'speed5'|'speed10'|'speed25'|'speed50'|'speed100'} | {action:'setSpeed';speed:number};
  'studio.projectRule': {project:string;group:ProjectRuleGroup;id:string;original?:string|null;value?:unknown};
  'studio.project': Record<string, never>;
  'studio.cavernsGraphInspect': {scope:StudioGraphDocumentScope};
  'studio.newMap': {width: number; height: number; name: string};
  'studio.openMap': {file: string};
  'studio.saveAs': Record<string, never>;
  'studio.mapProperties': {scope:StudioGraphDocumentScope;includeBodies?:boolean;listBlocks?:boolean;blockIndexList?:boolean;blockKey?:string;blockIndex?:number;scenarioIndex?:boolean;roadIndex?:boolean;scenarioGroup?:"waves"|"triggers";validate?:boolean};
  'studio.playerStartPick': {token:string;armed:boolean};
  'studio.roadPick': {token:string;armed:boolean;scope?:StudioGraphDocumentScope};
  'studio.areaPick': {token:string;armed:boolean};
  'studio.mapRegions': {scope:StudioGraphDocumentScope;letter:string};
  'studio.selectedRoadSet': {scope:StudioGraphDocumentScope;ids:string[];linked:boolean};
  'studio.mapRegionName': {scope:StudioGraphDocumentScope;letter:string;name:string};
  'studio.mapArea': {scope:StudioGraphDocumentScope;action:'create'|'edit'|'remove';name:string;newName?:string;rect?:number[]};
  'studio.mapPlayer': {scope:StudioGraphDocumentScope;slot:number;action:'edit'|'add'|'remove';changes?:PlayerChanges};
  'studio.mapPropertiesSet': {scope:StudioGraphDocumentScope;changes:StudioMapChanges};
  'studio.hierarchyGroups': {expectedProject:string;scope:StudioGraphDocumentScope;group?:number;refresh?:boolean;showInScene?:boolean};
  'studio.entityCatalog': Record<string, never>;
  'studio.entityCreate': {type: string; x: number; z: number; owner: number};
  'studio.entityDelete': {entityId: string};
  'studio.entityDuplicate': {entityId: string};
  'studio.humanWardrobeFromAsset': {guid:string};
  'studio.humanPreviewAnimation': {settings?:HumanPreviewAnimationSettings};
  'studio.humanStudioLighting': {settings?:HumanStudioLightingSettings};
  'studio.humanFaceFitScan': {guid:string;scanGuid:string;face:HumanFaceShape;distance:number;strength:number};
  'studio.humanHeadBodyImport': {guid:string;headGuid:string;bone:string;hiddenMeshes:string[];name:string};
  'studio.humanWardrobeInfo': {guid:string};
  'studio.humanCharacterBuild': {guid:string;look:HumanLook;wardrobe:HumanWardrobe;name:string;textureSize:number;face?:HumanFaceShape|null};
  'studio.humanCharacterBuildStatus': Record<string,never>;
  'studio.humanAppearanceInfo': Record<string,never>;
  'studio.humanCamera': { view:'face'|'torso'|'full' };
  'studio.humanCompare': { original:boolean };
  'studio.humanRuler': { enabled:boolean };
  'studio.humanMetaHuman': { guid:string };
  'studio.humanMakeupAlign': Record<string,never>;
  'studio.humanClipList': Record<string,never>;
  'studio.humanClipAdd': { file:string; name:string; clip?:string };
  'studio.humanClipRemove': { name:string };
  'studio.humanTryOn': { wardrobe:HumanWardrobe|null };
  'studio.humanPlaceInGame': { type:string; path:string; name?:string };
  'studio.humanPackageList': Record<string,never>;
  'studio.humanPackageExport': { look:string; character?:string };
  'studio.humanPackageImport': { name:string };
  'studio.humanFacePick': { enabled:boolean };
  'studio.humanSculpt': { enabled?:boolean; radius?:number; strength?:number; mode?:'push'|'pull'; symmetry?:boolean };
  'studio.humanSculptStroke': { point:[number,number,number]; normal:[number,number,number] };
  'studio.humanSculptUndo': { all?:boolean };
  'studio.humanCreatorInfo': Record<string,never>;
  'studio.humanCreatorSet': { key:string; value:unknown };
  'studio.humanCreatorPreset': { id:string };
  'studio.humanCreatorUndo': { target:HumanCreatorUndoTarget };
  'studio.humanCreatorRedo': { target:HumanCreatorUndoTarget };
  'studio.humanCreatorRoute': { index:number; channel?:string; target?:string; gain?:number; remove?:boolean };
  'studio.humanCreatorRig': { node:string; translation:[number,number,number] };
  'studio.humanCreatorSkin': { vertex:number; joint?:string; weight?:number; erase?:boolean };
  'studio.humanCreatorNew': Record<string,never>;
  'studio.humanCreatorSave': { name:string };
  'studio.humanCreatorLoad': { name:string };
  'studio.humanCreatorList': Record<string,never>;
  'studio.humanCreatorPreview': { enabled:boolean };
  'studio.humanAppearanceApply': {guid:string;revision:number;look:HumanLook;face?:HumanFaceShape|null;measurements?:HumanBodyMeasurements};
  'studio.humanAppearanceSave': HumanPreset & {measurements?:HumanBodyMeasurements};
  'studio.humanAppearanceLoad': {name:string;sourceCm?:number};
  'studio.humanAppearanceList': Record<string,never>;
  'studio.humanAppearanceThumbnails': Record<string,never>;
  'studio.humanLookCapture': { name:string };
  'studio.humanAppearanceFromAsset': {guid:string};
  'studio.snapshot': Record<string, never>;
  'studio.propertiesFor': { entityId: string };
  'studio.inspect': { entityId: string };
  'studio.entityMove': { entityId: string; targetId?: string | null; placement?: 'before' | 'after' };
  'studio.componentCatalog': { entityId: string };
  'studio.componentAdd': { entityId: string; componentId: string };
  'studio.componentRemove': { entityId: string; componentId: string };
  'studio.setProperties': { scope?: StudioGraphDocumentScope; entityId?: string; entityIds?: string[]; componentId?: string; values: Record<string, string | number | boolean> };
  'studio.entitiesDelete': { entityIds: string[]; scope?:StudioGraphDocumentScope };
  'studio.entitiesDuplicate': { entityIds: string[]; scope?:StudioGraphDocumentScope };
  'studio.entitiesAssign': {entityIds:string[]; scope:StudioGraphDocumentScope} & StudioHierarchyAssignment;
  'studio.entityFlags': ({entityIds:string[];scope?:StudioGraphDocumentScope} | {group:StudioHierarchyGroup;scope:StudioGraphDocumentScope}) & {hidden?:boolean;locked?:boolean};
  'studio.assetPlace': { asset: string; x?: number; z?: number; center?: boolean };
  'studio.rulesDocument': {section:'global'|'document'|'actorSimulation'|'actorMovement'|'actorLoadout'};
  'studio.rulesDocumentSave': {section:'global'|'document'|'actorSimulation'|'actorMovement'|'actorLoadout';projectPath:string;original:string;value:unknown};
  'studio.planetSceneBody': {body?:string;mapPath?:string;expectedRevision?:string};
  'studio.planetForestArm': {armed:boolean;mapPath?:string;expectedRevision?:string;species?:number;key?:number;habit?:'tree'|'shrub'|'grass';action?:'plant'|'pick'|'move'};
  'studio.planetForestMove': {mapPath:string;expectedRevision:string;species:number;key:number;at:{body:string;face:number;x:number;y:number}};
  'studio.planetForestPlant': {mapPath:string;expectedRevision:string;species:number;habit:'tree'|'shrub'|'grass';at:{body:string;face:number;x:number;y:number}};
  'studio.planetForest': Record<string, never>;
  'studio.planetForestSet': {mapPath:string;expectedRevision:string;forest:unknown;catalog:unknown};
  'studio.physisNature': Omit<StudioParams['studio.physisLive'],'action'> & {action:'view'|'reset'|'step'|'step60'|'ignite'|'wind'|'playback'|'grid'|'presentation';quality?:number;volume?:number;igniteOnClick?:boolean;forest?:boolean;forestMask?:string;treeGeometry?:string;hierarchical?:boolean;horizon?:boolean;lodScale?:number;grass?:boolean;flames?:boolean;sound?:boolean;humidity?:number;cellMeters?:number;elapsed?:number;speed?:number;windSpeed?:number;windDirection?:number;expectedDocumentEpoch:string};
  'studio.physisRemoteFields': {action:'status'|'apply'|'refresh'|'retry';expectedProject:string;expectedDocumentEpoch:string;connectionVersion?:string;remoteRevision?:string;mapRevision?:string;requestId?:string};
  'studio.physisFieldEdit': {action:'status'|'apply';expectedProject:string;expectedDocumentEpoch:string;runtimeEpoch?:string;mapRevision?:string;fieldRevision?:string};
  'studio.physisLive': {action?:'view'|'presentation';expectedDocumentEpoch?:string;runtimeEpoch?:string;fieldOverlay?:boolean;overlayRadius?:number;overlayStride?:number;overlayAlpha?:number;overlayVolumes?:boolean;quality?:number;volume?:number;grass?:boolean;flames?:boolean;sound?:boolean;expectedProject:string;layer:number;palette:number;size:number;stride:number;centerX:number;centerZ:number;cellX?:number;cellZ?:number};
  'studio.planetForestLive': Record<string, never>;
  'studio.rules': Record<string, never>;
  'studio.rulesSet': { path: string; value: unknown };
  /** Open (or focus) floating window `window` holding `panels`; ifOutside opens only when the mouse is outside every Studio window. */
  'studio.windowOpen': { window: string; panels?: string[]; title?: string; ifOutside?: boolean; x?: number; y?: number; width?: number; height?: number };
  'studio.windowClose': { window: string };
  /** A floating window names itself (its active tab). */
  'studio.windowTitle': { title: string };
  'studio.buildFileTextureSize': {project:string;target:string;scope:'project'|'target';path:string;original:string;size:number|null};
  'studio.buildFileExclusion': {project:string;target:string;scope:'project'|'target';path:string;original:string;exclude:boolean};
  'studio.buildFileCompression': {project:string;target:string;scope:'project'|'target';path:string;original:string;level:number|null};
  'studio.buildRemoveFileRule': {project:string;target:string;scope:'project'|'target';index:number;original:string};
  'studio.buildSplitLimit': {project:string;target:string;field:'baseSize'|'chunkSize';original:number|string|null;bytes:number|null};
  'studio.buildSplitMode': {project: string; target: string; original: boolean | null; mode: boolean | null};
  'studio.buildCompression': {project: string; original: number; level: number};
  'studio.buildGameWindow': {project:string;scope:string;revision:string;changes?:Record<string,string|number|boolean>;reset?:boolean};
  'studio.buildProtection': {project:string;revision:string;changes:Partial<StudioProtection>};
  'studio.buildSize': {project:string;revision:string;changes:Partial<{optimizeSize:boolean;autoModules:boolean;androidEmulatorAbi:boolean}>};
  'studio.buildWebGraphics': {project:string;revision:string;mode:'auto'|'webgpu'|'webgl2'};
  'studio.buildMarkup': {project:string;revision:string;release:boolean};
  'studio.buildAtlasEnabled': {project: string; original: boolean; enabled: boolean};
  'studio.buildAtlasFixSizes': {project: string; target: string; run: number; token: string};
  'studio.buildAtlasPage': { project: string; original: number | Record<string, number> | null; target: string; size: number | null };
  'studio.buildInfo': Record<string,never>;
  'studio.entitiesAlign': { entityIds: string[]; mode: StudioAlignMode };
  'studio.history': Record<string,never>;
  'studio.projectMigration': ProjectMigrationScope;
  'studio.projectMigrationApply': ProjectMigrationScope & { ticket: string; confirmed: true };
  'studio.projectHistory': Record<string,never>;
  'studio.projectHistoryStep': { direction: 'undo' | 'redo'; expectedVersion: string };
  'studio.assetHistory': Record<string,never>;
  'studio.assetHistoryStep': { direction: 'undo' | 'redo'; expectedVersion: string; modelFolder?: boolean };
  'studio.tileAtlas': {project:string; tileset:string};
  'studio.assetThumbnail': { path: string };
  'studio.assetUsage': { path?: string };
  'studio.historyJump': { position: number; expectedVersion?:string };
  /** Tool panel ops (Terrain, Roads, PostFX, ...) with their JSON schemas. */
  'studio.ops': { panel: string; includeExtension?: boolean; extensionId?:string; expectedProject?:string };
  /** Run one Workspace op of a tool panel (validated, undoable like an agent edit). */
  'studio.op': { op: string; params: Record<string, unknown>; expectedDocumentRevision?:string; expectedProject?: string; expectedMap?: string; expectedDocumentEpoch?: string };
  'studio.inputConflicts': { asset: StudioInputAsset };
  'studio.inputGet': Record<string,never>;
  'studio.inputSet': { asset: StudioInputAsset };
  'studio.assetAudit': Record<string,never>;
  /** Agent panel: transcript lines from `from`, change list, link status. */
  'studio.agentInfo': { from?: number; briefForProject?: string; reportForProject?: string };
  'studio.worldProcessDiagnostics': {budget:number;focus?:string};
  'studio.evolveState': Record<string, never>;
  'studio.evolveLayer': {layer?: EvolveLayer;live?:boolean;granularCellCm?:number;liveGravity?:boolean;aetherLayer?:AetherLayer;liveFracture?:boolean;liveMorph?:boolean;liveEcho?:boolean;liveCrowd?:boolean;liveCircuit?:boolean;liveSociety?:boolean;liveForest?:boolean};
  'studio.agentHistoryStep': { scope:'map'|'project'|'assets';historyId:string;expectedVersion:string;direction:'undo'|'redo' };
  'studio.agentUndoAll': {expectedVersion:string};
  'studio.agentBatchPreview': {direction:'undo'|'redo'};
  'studio.agentBatchApply': {direction:'undo'|'redo';token:string;confirmed:boolean};
  'studio.sceneBrush': Partial<StudioSceneBrush> & { scope?:StudioGraphDocumentScope; expectedProject?: string; expectedMap?: string };
  'studio.splineEdit': { kind: '' | 'road' | 'river' };
  'studio.hub': Record<string,never>;
  'studio.hubTemplates': { all?: boolean; query?: string; refresh?: boolean };
  'studio.wizardDictation': { action: 'available' | 'start' | 'poll' | 'stop' | 'cancel'; owner?: string; language?: string };
  'studio.wizardFetchArt': { url: string };
  'studio.wizardArt': Record<string, never>;
  'studio.wizardCreate': WizardPlanInput;
  'studio.wizardOptions': Record<string, never>;
  /** Dev mode: `devmode_on`/`devmode_off`; `install_local` takes `path`, the plugin folder's full path; `reload_local` takes `id`. */
  'studio.pluginManager': { action: 'status' | 'refresh' | 'install' | 'update' | 'remove' | 'enable' | 'disable'
    | 'devmode_on' | 'devmode_off' | 'install_local' | 'reload_local'; id?: string; path?: string };
  'studio.pluginProgress': Record<string, never>;
  'studio.pluginWindows': Record<string, never>;
  'studio.pluginWindow': { plugin: string; window: string };
  'studio.pluginRuntime': Record<string, never>;
  'studio.pluginModule': { plugin: string };
  'studio.pluginOpClaim': { ticket: string };
  'studio.pluginOpReply': { ticket: string; result?: unknown; error?: string };
  'studio.pluginRuntimeReport': { plugins: { id: string; version: string; state: string; error: string }[] };
  'studio.wizardPlan': WizardPlanInput;
  'studio.hubForget': { dir: string };
  'studio.projectPort': {action:'scan'|'import';path:string;out?:string;mode?:string;scale?:number};
  'studio.portFolder': Record<string,never>;
  'studio.openImported': {dir:string};
  'studio.hubOpen': { dir: string };
  'studio.hubCreate': { template: string; name: string };
  'studio.stats': Record<string,never>;
  'studio.cavernsPreview': { expectedProject:string; expectedMap:string; enabled?:boolean; isolate?:boolean; paging?:boolean; budgets?:StudioCavernsBudgets; globeBody?:string };
  'studio.textureReadback': { project: string; ticket: string; texture: number; mip: number; layer: number; poll?: boolean; fullResolution?: boolean };
  'studio.gpuStats': { capture?: boolean; textures?: boolean; prisma?: boolean; project?: string };
  'studio.previewPlayChanges': {expectedProject:string;positions:boolean;amounts:boolean;removeDead:boolean;actorSpawn?:boolean};
  'studio.keepPlayChanges': {expectedProject:string;token:string};
  'studio.extensions': { inspector?: StudioLuaInspectorRequest };
  'studio.contextMenu': { window: string; element: string };
  'studio.contextAction': { window: string; element: string; id: string; inspector?: StudioLuaInspectorRequest };
  'studio.extensionAction': { id: string; value?: string | number | boolean };
  'studio.extensionCreate': Record<string,never>;
  'studio.lensPreview': {project:string;close?:boolean;copyScene?:boolean;useInScene?:boolean;capture?:boolean;document?:unknown;id?:number};
  'studio.importedClipPreview': {project:string;model?:string;clip?:number;playing?:boolean;time?:number;status?:boolean;close?:boolean};
  'studio.sourceModelPreview': {project:string;model?:string;type?:string;owner?:number;playing?:boolean;yaw?:number;pitch?:number;close?:boolean};
  'studio.attachmentsPreview': {project:string;close?:boolean;status?:boolean;document?:StudioAttachmentDoc;playing?:boolean;time?:number;yaw?:number;pitch?:number};
  'studio.attachmentsGet': { path?: string; project?:string };
  'studio.attachmentsSet': { path?: string; project?:string; expected?:StudioAttachmentDoc|null; document: StudioAttachmentDoc };
  'studio.agentStart': { useWizardBrief?: boolean; prompt?: string; from?: number; client?: 'claude-code'|'codex'; expectedProject?: string };
  'studio.agentStop': { from?: number };
  'studio.agentReset': { from?: number };
  'studio.buildToolchain': { target: string };
  'studio.openProjectStudio': { project: string };
  'studio.buildNativeProject': { project: string };
  'studio.installBuildTools': { project: string; target: string };
  'studio.buildStart': { target: string; config: 'Release' | 'Debug'; audio?: string; installMissing?: boolean; estimate?: boolean; markup?: boolean; install?: boolean };
  'studio.buildLog': { from: number; run?: number; project?: string };
  'studio.buildEstimate': { target: string };
  /** Stop the running build with its whole process tree; the log then ends with === CANCELLED ===. */
  'studio.buildCancel': Record<string, never>;
  /** Show a build folder (or the last build log) in Finder. */
  'studio.buildReveal': { target?: string; log?: boolean; logFolder?:boolean };
  /** UI-only event (name starts with "ui.") delivered to every Studio window. */
  'studio.panelInventory': {windows:{id:string;title:string;group:string;open:boolean}[]};
  'studio.uiAutomation': import('./uiAutomation').UiAutomationReport;
  'studio.windowBroadcast': { event: string; payload: unknown };
  'studio.save': Record<string, never>;
  'studio.undo': Record<string, never>;
  'studio.redo': Record<string, never>;
  'studio.openProject': Record<string, never>;
  'studio.spectraAssetCheck': {guid:string};
  'studio.projectDirectory': {expectedProject:string; folder:string};
  'studio.assets': Record<string, never>;
  'studio.assetByGuid': { guid: string };
  'studio.assetReferences': { path?: string; depth?: number };
  'studio.assetDependencyPage': {expectedProject:string;path:string;depth:number;direction:'all'|'incoming'|'outgoing';offset:number;limit:number;expectedToken?:string};
  'studio.assetMetaPatch': {guid:string;key:string;value:string|number|boolean;expectedProject?:string;expectedDocumentEpoch?:string};
  'studio.assetFolderCreate': { parent: string; name: string };
  'studio.assetDelete': { path:string; guid:string; expectedProject:string; expectedVersion:string; confirmed:boolean };
  'studio.assetRecoveryQuota': { expectedProject:string;expectedMiB:number;quotaMiB:number };
  'studio.assetHistoryResetReview': {expectedProject:string};
  'studio.assetHistoryResetApply': {expectedProject:string;token:string;expectedVersion:string;confirmed:boolean};
  'studio.assetTrashList': { expectedProject:string;offset:number;limit:number };
  'studio.assetTrashBatchReview': {expectedProject:string;ids:string[]};
  'studio.assetTrashBatchApply': {expectedProject:string;ids:string[];token:string;expectedVersion:string;confirmed:boolean};
  'studio.assetTrashReview': { expectedProject:string;id:string;action:StudioTrashAction };
  'studio.assetTrashApply': { expectedProject:string;id:string;action:StudioTrashAction;token:string;expectedVersion:string;confirmed:boolean };
  'studio.assetMovePreview': { paths: string[]; destination: string; newName?: string };
  'studio.spectraPackageChoose': Record<string,never>;
  'studio.assetImportPreview': { destination: string };
  'studio.assetTransferCommit': { token: string; decisions: Array<{id:number;action:StudioAssetConflictAction}> };
  'studio.materialsToFiles': Record<string, never>;
  'studio.materialPublicationRollbackPreview': {name:string;expectedProject:string;expectedDocumentEpoch:string};
  'studio.materialPublicationRollbackEmpty': {name:string;expectedProject:string;expectedDocumentEpoch:string};
  'studio.materialPublicationQuarantine': {id:string;expectedProject:string;expectedDocumentEpoch:string};
  'studio.materialPublicationRestore': {id:string;expectedProject:string;expectedDocumentEpoch:string};
  'studio.materialPublicationRetry': {name:string;expectedProject:string;expectedDocumentEpoch:string};
  'studio.materialPublicationFinalize': {name:string;expectedProject:string;expectedDocumentEpoch:string};
  'studio.materialPublicationRepair': {name:string;filename:string;expectedProject:string;expectedDocumentEpoch:string};
  'studio.materials': Record<string, never>;
  'studio.materialPatch': { name: string; patch: import('./panels/materialSchema').MaterialPatch };
  'studio.materialCreate': { name: string; preset: import('./panels/materialSchema').MaterialPreset; colorGuid?:string; normalGuid?:string; repeatMetres?:number };
  'studio.shaderGraphPreview': {name:string;projectPath:string;graph:StudioShaderGraphDocument['graph']};
  'studio.materialPreview': { name: string };
  'studio.shaderGraphs': Record<string, never>;
  'studio.shaderGraphGet': { name: string };
  'studio.shaderGraphCatalog': Record<string, never>;
  'studio.facialRigList': Record<string, never>;
  'studio.facialRigGet': { name: string };
  'studio.facialRigValidate': { rig: import('./panels/facialRigSchema').FacialRigDocument };
  'studio.facialRigSave': { name: string; rig: import('./panels/facialRigSchema').FacialRigDocument };
  'studio.facialPreviewBind': { guid: string; rig: import('./panels/facialRigSchema').FacialRigDocument } | { guid: '' };
  'studio.facialPreviewControls': { revision: number; values: Record<string,number>; vectors?: Record<string,[number,number,number]> };
  'studio.facialPreviewInfo': Record<string,never>;
  'studio.shaderGraphValidate': { graph: StudioShaderGraphDocument['graph'] };
  'studio.shaderGraphSave': { name: string; graph: StudioShaderGraphDocument['graph']; expected?: string | StudioShaderGraphDocument['graph']; expectedProject?: string; expectedDocumentEpoch?:string };
  'studio.placementGhost': {placeType:string;x?:number;z?:number;expectedDocumentEpoch:string;expectedDocumentRevision:string};
  'studio.gpuEmitterPreview': {project:string;source?:string;restart?:boolean;paused?:boolean;step?:boolean;orbitX?:number;orbitY?:number;zoom?:number;resetCamera?:boolean;close?:boolean};
  'studio.effectFilePreview': {project:string;inputCode?:string;source?:string;speed?:number;loop?:boolean;moving?:boolean;quality?:number;orbitX?:number;orbitY?:number;zoom?:number;resetCamera?:boolean;close?:boolean};
  'studio.lightingPreview': {key:'weather';value:StudioPreviewWeather;expectedDocumentEpoch:string};
  'studio.renderLighting': Record<string, never>;
  'studio.renderLightingSet': { patch: RenderLightingPatch };
  'studio.lighting': Record<string, never>;
  'studio.lightingSet': ({ key: import('./panels/lightingSchema').LightingScalarKey; value: number } | { key:'preset'; value:string } | {key:'sunVsmMode';value:import('./panels/lightingSchema').SunVsmMode} | { key:'remove'; value:true } | { key:'weather'; value:StudioPreviewWeather }) & {expectedDocumentEpoch?:string};
  'studio.lightBakeJob': {action:'start'|'cancel'|'status'; expectedDocumentEpoch:string; force?:boolean};
  'studio.lightBakeDisplay': {enabled?:boolean};
  'studio.lightBakeAtlas': { expectedDocumentEpoch:string; hash:string; page:number; channel:'lightmap'|'mask' };
  'studio.lightAdd': { x?: number; z?: number; atSceneTarget?: boolean; expectedDocumentEpoch?: string };
  'studio.lightUpdate': { index: number; entityId?: string } & ({key: import('./panels/lightingSchema').LightEditableKey; value: string | number | boolean} | {key:'color'; value:number[]});
  'studio.lightDelete': { index: number; entityId?: string };
  'studio.select': { id?: string | null; ids?: string[]; mode?: 'replace' | 'add' | 'toggle' } | {previewRef:string;scope:StudioGraphDocumentScope;historyVersion:string};
  'studio.setProperty': { entityId: string; componentId?: string; key: string; value: string | number | boolean };
  'studio.viewportRect': { id: 'importedClip' | 'sourceModel' | 'scene' | 'game' | 'fx' | 'material' | 'shader' | 'facialRig' | 'character' | 'appearance' | 'animationGraph' | 'animationRig' | 'attachments' | 'lensCamera' | 'lighting' | 'effectFile' | 'gpuEmitter' | 'nature'; liveNature?:boolean; x: number; y: number; width: number; height: number; dpr: number; visible: boolean };
  'studio.viewportInput': ({captureGeneration?:string;captureSequence?:string;captureRecover?:boolean;captureOverflow?:boolean} & ({kind:'placeAsset';projectPath:string;asset:string;x:number;y:number;width:number;height:number} | {kind:'sceneCaptureAcquire'} | {kind:'sceneCaptureHeartbeat'} | {kind:'sceneKey';key:string;down:boolean;repeat:boolean;buttons:number;shift:boolean;ctrl:boolean;alt:boolean;command:boolean} | {kind:'scenePointer';cancel:true} | {kind:'scenePointer';phase:'down'|'move'|'up';button:number;x:number;y:number;dx:number;dy:number;width:number;height:number;shift:boolean;ctrl:boolean;alt:boolean;command:boolean} | {kind:'cameraDevice';cancel:true} | {kind:'cameraDevice';device:'touch';touch:StudioPreviewTouch} | {kind:'cameraDevice';device:'pad';pad:StudioPreviewPad;seconds:number} | {kind:'cameraPhysical';cancel:true} | ({kind:'cameraPhysical';buttons:number;alt:boolean;command:boolean;ctrl:boolean;shift:boolean} & ({device:'pointer';dx:number;dy:number}|{device:'wheel';wheel:number}|{device:'keyboard';keys:string[];elapsedMs:number})) | {kind:'focusRecord';record:{kind:'player'|'road'|'wave'|'block'|'area';index?:number;key?:string};scope:StudioGraphDocumentScope} | {kind:'focusRoad'|'focusGroup';ids:string[];scope:StudioGraphDocumentScope} | ({kind:'erosionHighlight';index?:number} & StudioGraphDocumentScope) | {kind:'focusLight'; entityId:string; expectedDocumentEpoch:string} | {surface:'character'|'appearance';kind:'brushCursor';x:number;y:number;radius:number} | {surface:'character'|'appearance';kind:'reference';image?:string;opacity:number;scale:number;x:number;y:number;mirror:boolean;visible:boolean} | {surface:'character'|'appearance';kind:'pick';x:number;y:number} | {surface:'character'|'appearance';kind:'orbit';dx:number;dy:number} | {surface:'character'|'appearance';kind:'zoom';amount:number} | { kind: 'orbit' | 'pan' | 'look'; dx: number; dy: number } | { kind: 'move'; right: number; up: number; forward: number } | { kind: 'focus' | 'reset' | 'frameAll' } | { kind: 'camera'; set?: { x: number; y: number; z: number; distance: number; yaw: number; pitch: number; ortho?: boolean } } | { kind: 'zoom'; amount: number } | { kind: 'view'; yaw: number; pitch: number } | { kind: 'projection'; ortho: boolean } | { kind: 'hover'; id: string } | { kind: 'tool'; tool?: 'view' | 'move' | 'rotate' | 'scale'; local?: boolean; snap?: boolean; snapMove?: number; snapRotate?: number; snapScale?: number; gizmos?: boolean; natureRadius?:number; natureSpacing?:number; natureWind?:boolean; natureFire?:boolean; worldAxes?:boolean; objectBounds?:boolean; selectionBox?:boolean; surface?: boolean } | { kind:'areaGesture'; token:string; phase:'down'|'drag'|'up'; x:number; y:number; width:number; height:number } | { kind: 'handle'; phase: 'down' | 'drag' | 'up'; x: number; y: number; width: number; height: number; invertSnap?: boolean } | { kind: 'pick'; x: number; y: number; width: number; height: number; roadToken?:string;chain?:boolean }));
}
export type PlaceSimulationProfile = 'off'|'lan'|'wifi'|'4g'|'3g'|'bad';

export interface PlaceNetworkStatus {
  clients?:{
    client:1|2;
    simulation:NonNullable<PlaceNetworkStatus['simulation']>;
    pending:number;
    corrections:number;
    replays:number;
  }[];
  simulation?:{
    profile:PlaceSimulationProfile;
    sent:number;
    dropped:number;
    delivered:number;
    duplicated:number;
  };
  tick:number;
  tickMs:number;
  rpcRateLimited:number;
  peers:{
    slot:number;
    snapshots:number;
    snapshotBytes:number;
    reliableBytes:number;
    starved:number;
    relevant:number;
    bytesPerSecond:number;
  }[];
}

export interface StudioResult {
  'studio.sceneInput.get': StudioPreviewInputSettings;
  'studio.panelInput': {events:StudioPanelInputEvent[];focused?:false;selection?:'replace'|'toggle'|'range'|'extend'};
  'studio.panelInput.voice': StudioPanelVoiceReply;
  'studio.panelInput.get': StudioPanelInputSettings;
  'studio.panelInput.set': StudioPanelInputSettings;
  'studio.previewInput.get': StudioPreviewInputSettings;
  'studio.previewInput.set': StudioPreviewInputSettings;
  'studio.previewPackage.openInstalled': {opened:boolean;package?:string;version?:string};
  'studio.previewSession.open': {session:string;bindings?:StudioPreviewInputSettings['bindings'];devices?:StudioNavigationDevices};
  'studio.previewSession.update': Record<string,never>;
  'studio.previewSession.input': {camera:StudioPreviewCamera;changed:boolean;focus:boolean;pick?:StudioPreviewPick;pickDenied?:boolean};
  'studio.previewSession.reload': Record<string,never>;
  'studio.previewSession.submit': {accepted:boolean;ticket?:string};
  'studio.previewSession.poll': StudioPreviewFrame;
  'studio.previewSession.pick': StudioPreviewPick;
  'studio.previewSession.close': Record<string,never>;
  'studio.animationRuntime': RuntimeAnimationRow[];
  'studio.animationEditorState': Record<string, never>;
  'studio.buildingSurfacePreview': StudioBuildingSurfacePreview;
  'studio.buildingPublishMaterial': {name:string;path:string;assets:Array<{path:string;guid:string;channel:string}>};
  'studio.buildingCatalog': StudioBuildingCatalog;
  'studio.buildingStaleMaterials': {stale:Array<{recipe:string;changes:Array<{guid:string;reason:string}>}>};
  'studio.buildingRegenerate': StudioBuildingGenerated & {sourceRecipe:string;createdNewAsset:boolean};
  'studio.buildingRecipes': {recipes:string[]};
  'studio.buildingReadRecipe': {recipe:string;request:StudioBuildingRequest};
  'studio.buildingTextureProvenance': {guid:string;path:string;manifestFound:boolean;manifestPath?:string;output?:string;graph?:unknown;overrides?:unknown};
  'studio.buildingGraphOverlay': {active:boolean};
  'studio.buildingInspect': StudioBuildingPreview;
  'studio.buildingPreview': {active:boolean;token:string;url:string};
  'studio.bridgePreview': {active:boolean;token:string;url:string};
  'studio.buildingPreviewView': {active:boolean;token:string;url:string};
  'studio.buildingPreviewStop': {active:boolean};
  'studio.buildingGenerate': StudioBuildingGenerated;
  'studio.bridgeGenerate': StudioBridgeGenerated;
  'studio.spectraPreview': StudioSpectraPreviewState;
  'studio.worldProcessAreaPreview': {ok?:boolean;stale?:boolean};
  'studio.worldProcessGroupPivot': {pivotXcm:number;pivotZcm:number;custom:boolean};
  'studio.worldProcessAreaBatchResize': number;
  'studio.wind':WindState;
  'studio.collabStatus':StudioCollabStatus;
  'studio.collabHost':StudioCollabStatus;
  'studio.collabJoin':StudioCollabStatus;
  'studio.collabLeave':StudioCollabStatus;
  'studio.collabPresence':Record<string,never>;
  'studio.collabFollow':{following:number};
  'studio.collabHistory':{entries:StudioCollabHistoryEntry[]};
  'studio.collabDiscardRecovery':StudioCollabStatus;
  'studio.windSet':WindState;
  'studio.nereidFlow':NereidFlowState;
  'studio.nereidFlowSet':NereidFlowState;
  'studio.legacyCameraBookmarks': import('./components/sceneBookmarks').CameraBookmark[];
  'studio.standalonePlay': Record<string,never>;
  'studio.placeGroup': {network?:PlaceNetworkStatus;scenes:string[];scene:string;previousProject:boolean;lifetime:string;generation:string;state:'idle'|'starting'|'ready'|'reconnecting'|'stopping'|'failed';port:number;error:string};
  'studio.networkPlay': Record<string,never>;
  'studio.gameStart': StudioGameState;
  'studio.gameStop': StudioGameState;
  'studio.scriptWatch': {restart:boolean};
  'studio.gameScriptLog': StudioScriptMessage[];
  'studio.gameState': StudioGameState;
  'studio.gameProfile': StudioGameProfile;
  'studio.computeProfile': StudioComputeProfile;
  'studio.deviceTelemetry': StudioDeviceTelemetry;
  'studio.gameRegions': StudioLiveWorldRegions;
  'studio.gameAiDataset': StudioAiDataset;
  'studio.gameEntities': StudioRuntimePage;
  'studio.gameSelectEntity': StudioGameState;
  'studio.gameInspect': StudioRuntimeEntity;
  'studio.gameEdit': {field:StudioRuntimeEditField;runtimeDebugEdited:true};
  'studio.gameDevices': StudioGameDeviceOption[];
  'studio.gameDevice': StudioGameState;
  'studio.gameControl': StudioGameState;
  'studio.markupHistory': StudioMarkupHistoryResult;
  'studio.gameMarkup': StudioMarkupResult;
  'studio.sceneMarkup': StudioMarkupResult;
  'studio.projectRule': {text:string};
  'studio.project': StudioProjectState;
  'studio.cavernsGraphInspect': StudioCaveGraphCapture;
  'studio.newMap': StudioSnapshot;
  'studio.openMap': StudioSnapshot;
  'studio.saveAs': StudioSnapshot;
  'studio.mapProperties': StudioMapProperties;
  'studio.playerStartPick': Record<string,never>;
  'studio.roadPick': Record<string,never>;
  'studio.areaPick': Record<string,never>;
  'studio.mapRegions': StudioMapRegions;
  'studio.selectedRoadSet': StudioSnapshot;
  'studio.mapRegionName': StudioSnapshot;
  'studio.mapArea': StudioSnapshot;
  'studio.mapPlayer': StudioSnapshot;
  'studio.mapPropertiesSet': StudioSnapshot;
  'studio.hierarchyGroups': {pending:boolean;preview?:StudioEntity[];paths?:StudioHierarchyPaths;parents?:Record<string,string>};
  'studio.entityCatalog': StudioEntityCatalog;
  'studio.entityCreate': StudioSnapshot;
  'studio.entityDelete': StudioSnapshot;
  'studio.entityDuplicate': StudioSnapshot;
  'studio.humanWardrobeFromAsset': HumanWardrobe;
  'studio.humanWardrobeInfo': {meshes:string[];bones:string[];materials:string[]};
  'studio.humanPreviewAnimation': HumanPreviewAnimationSettings;
  'studio.humanStudioLighting': HumanStudioLightingInfo;
  'studio.humanFaceFitScan': HumanBuildStatus;
  'studio.humanHeadBodyImport': HumanBuildStatus;
  'studio.humanCharacterBuild': HumanBuildStatus;
  'studio.humanCharacterBuildStatus': HumanBuildStatus;
  'studio.humanAppearanceInfo': HumanLookInfo;
  'studio.humanCamera': { view:string };
  'studio.humanCompare': StudioFacialPreviewBinding;
  'studio.humanClipList': { external:{name:string;file:string}[] };
  'studio.humanClipAdd': { external:{name:string;file:string}[] };
  'studio.humanClipRemove': { external:{name:string;file:string}[] };
  'studio.humanMetaHuman': MetaHumanReport;
  'studio.humanMakeupAlign': { values: Record<string,number> };
  'studio.humanRuler': { enabled:boolean };
  'studio.humanTryOn': StudioFacialPreviewBinding;
  'studio.humanPlaceInGame': { type:string; model:string; placed:boolean };
  'studio.humanPackageList': { packages:string[] };
  'studio.humanPackageExport': { path:string; bytes:number };
  'studio.humanPackageImport': { look:string; character?:string };
  'studio.humanFacePick': { enabled:boolean };
  'studio.humanSculpt': HumanSculptState;
  'studio.humanSculptStroke': HumanSculptState;
  'studio.humanSculptUndo': HumanSculptState;
  'studio.humanCreatorInfo': Required<HumanCreatorInfo>;
  'studio.humanCreatorSet': Required<HumanCreatorInfo>;
  'studio.humanCreatorPreset': Required<HumanCreatorInfo>;
  'studio.humanCreatorUndo': Required<HumanCreatorInfo>;
  'studio.humanCreatorRedo': Required<HumanCreatorInfo>;
  'studio.humanCreatorRoute': Required<HumanCreatorInfo>;
  'studio.humanCreatorRig': Required<HumanCreatorInfo>;
  'studio.humanCreatorSkin': Required<HumanCreatorInfo>;
  'studio.humanCreatorNew': Required<HumanCreatorInfo>;
  'studio.humanCreatorSave': Required<HumanCreatorInfo>;
  'studio.humanCreatorLoad': Required<HumanCreatorInfo>;
  'studio.humanCreatorList': { humans:string[] };
  'studio.humanCreatorPreview': Required<HumanCreatorInfo>;
  'studio.humanAppearanceApply': HumanLookInfo;
  'studio.humanAppearanceSave': HumanPreset;
  'studio.humanAppearanceLoad': HumanPreset & {measurements?:HumanBodyMeasurements};
  'studio.humanAppearanceList': {looks:string[]};
  'studio.humanAppearanceThumbnails': Record<string,string>;
  'studio.humanLookCapture': {ok:boolean};
  'studio.humanAppearanceFromAsset': {name:string;look:HumanLook};
  'studio.snapshot': StudioSnapshot;
  'studio.propertiesFor': StudioProperty[];
  'studio.inspect': StudioInspector;
  'studio.entityMove': StudioSnapshot;
  'studio.componentCatalog': StudioComponentCatalogItem[];
  'studio.componentAdd': StudioSnapshot;
  'studio.componentRemove': StudioSnapshot;
  'studio.setProperties': StudioSnapshot;
  'studio.entitiesDelete': StudioSnapshot;
  'studio.entitiesDuplicate': StudioSnapshot;
  'studio.entitiesAssign': StudioSnapshot;
  'studio.entityFlags': StudioSnapshot;
  'studio.assetPlace': StudioSnapshot;
  'studio.rulesDocument': {text:string};
  'studio.rulesDocumentSave': {text:string};
  'studio.planetSceneBody': {override:string;activeBody:string};
  'studio.planetForestArm': {armed:boolean};
  'studio.planetForestPlant': StudioPlanetForestDocument;
  'studio.planetForestMove': StudioPlanetForestDocument;
  'studio.planetForest': StudioPlanetForestDocument;
  'studio.planetForestSet': StudioPlanetForestDocument;
  'studio.physisNature': StudioPhysisFrame|{active:false};
  'studio.physisRemoteFields': {available:boolean;status:string;message:string;canRefresh:boolean;canRetry:boolean;connectionVersion:string;mapRevision:string;remoteRevision:string;requestId:string;receipt?:string};
  'studio.physisFieldEdit': {available:boolean;status:string;message:string;runtimeEpoch?:string;mapRevision?:string;fieldRevision?:string;tick?:number;scheduledTick?:number};
  'studio.physisLive': StudioPhysisFrame|{active:false};
  'studio.planetForestLive': StudioPlanetForestLive;
  'studio.rules': StudioRules;
  'studio.rulesSet': StudioRules;
  'studio.windowOpen': { opened: boolean };
  'studio.windowClose': { closed: boolean };
  'studio.panelInventory': {ok:boolean};
  'studio.uiAutomation': {ok:boolean};
  'studio.windowBroadcast': { ok: boolean };
  'studio.windowTitle': { ok: boolean };
  'studio.buildFileTextureSize': StudioSnapshot;
  'studio.buildFileExclusion': StudioSnapshot;
  'studio.buildFileCompression': StudioSnapshot;
  'studio.buildRemoveFileRule': StudioSnapshot;
  'studio.buildSplitLimit': StudioSnapshot;
  'studio.buildSplitMode': StudioSnapshot;
  'studio.buildCompression': StudioSnapshot;
  'studio.buildGameWindow': StudioSnapshot;
  'studio.buildProtection': StudioSnapshot;
  'studio.buildSize': StudioSnapshot;
  'studio.buildWebGraphics': StudioSnapshot;
  'studio.buildMarkup': StudioSnapshot;
  'studio.buildAtlasEnabled': StudioSnapshot;
  'studio.buildAtlasFixSizes': StudioSnapshot;
  'studio.buildAtlasPage': StudioSnapshot;
  'studio.buildInfo': StudioBuildInfo;
  'studio.entitiesAlign': StudioSnapshot;
  'studio.history': StudioHistory;
  'studio.projectMigration': ProjectMigrationReport;
  'studio.projectMigrationApply': { snapshot?: StudioSnapshot | null; cancelled?: boolean };
  'studio.projectHistory': StudioProjectHistory;
  'studio.projectHistoryStep': StudioProjectHistory & { snapshot: StudioSnapshot };
  'studio.assetHistory': StudioAssetHistory;
  'studio.assetHistoryStep': StudioAssetHistory & { snapshot: StudioSnapshot };
  'studio.tileAtlas': {width:number; height:number; tileWidth:number; tileHeight:number; columns:number; url:string};
  'studio.assetThumbnail': { url?: string; pending?: boolean; none?: boolean };
  'studio.assetUsage': { path?: string; mentions?: Array<{ file: string; line: number; text: string }>; unused?: string[]; scannedFiles?: number };
  'studio.historyJump': StudioHistory & { snapshot: StudioSnapshot };
  'studio.ops': { panel: string; ops: StudioToolOp[]; extension?: {script:string;style:string} };
  'studio.op': { op: string; result: unknown; changed: boolean };
  'studio.inputConflicts': { total: number; rows: { higher: string; lower: string; shadowed: boolean }[] };
  'studio.inputGet': StudioInputInfo;
  'studio.inputSet': StudioInputInfo;
  'studio.agentInfo': StudioAgentInfo;
  'studio.worldProcessDiagnostics': WorldProcessDiagnostics;
  'studio.evolveState': EvolveLiveState;
  'studio.evolveLayer': {layer: EvolveLayer;live:boolean;granularCellCm?:number;liveGravity?:boolean;aetherLayer?:AetherLayer;liveFracture?:boolean;liveMorph?:boolean;liveEcho?:boolean;liveCrowd?:boolean;liveCircuit?:boolean;liveSociety?:boolean;liveForest?:boolean};
  'studio.agentHistoryStep': StudioSnapshot;
  'studio.agentUndoAll': StudioSnapshot;
  'studio.agentBatchPreview': StudioAgentBatch;
  'studio.agentBatchApply': StudioSnapshot;
  'studio.sceneBrush': StudioSceneBrush;
  'studio.hub': StudioHub;
  'studio.hubTemplates': { templates: StudioTemplate[]; error?: string };
  'studio.wizardDictation': { supported: boolean; phase: 'idle' | 'starting' | 'listening' | 'finishing' | 'done'; text?: string; error?: string };
  'studio.wizardFetchArt': { dir: string };
  'studio.wizardArt': { dir: string };
  'studio.wizardCreate': { snapshot?: StudioSnapshot; cancelled?: boolean };
  'studio.wizardOptions': { agentClients?: ('codex'|'claude-code')[]; templates: { id: string; name: string }[]; features: { id: string; description: string }[]; tutorialModes: string[]; mapPresets: string[]; mapSizes: string[]; languages: string[]; platforms: string[]; stores: string[]; defaults: WizardPlanInput };
  'studio.pluginManager': {
    target: string; source: string; warning: string;
    /** `signing`: this Studio lists author keys, so full-access plugins install only with their author's signature. */
    signing?: boolean;
    /** Dev mode is on: plugins install from a folder on this computer, full-access ones included. */
    devMode?: boolean;
    plugins: StudioCatalogPlugin[];
    windows: StudioPluginWindow[];
  };
  'studio.pluginProgress': StudioPluginProgress;
  'studio.pluginWindows': StudioPluginWindow[];
  'studio.pluginWindow': { html: string; version: string };
  'studio.pluginRuntime': StudioPluginRuntimeInfo;
  'studio.pluginModule': { version: string; revision?: string; script: string; style: string };
  'studio.pluginOpClaim': { granted: boolean };
  'studio.pluginOpReply': { ok: boolean };
  'studio.pluginRuntimeReport': { ok: boolean };
  'studio.wizardPlan': { template: string; templateName: string; reason: string; levelPreset: string; orientation: string; tutorialArchetype: string; levels: number; meta: string[] };
  'studio.hubForget': Record<string, never>;
  'studio.projectPort': {ok?:boolean;engine?:string;version?:string;counts?:Record<string,number>;summary?:Record<string,number>;errors?:string[];error?:string;destination?:string};
  'studio.portFolder': string;
  'studio.openImported': {snapshot?:StudioSnapshot|null;cancelled?:boolean};
  'studio.hubOpen': { snapshot?: StudioSnapshot | null; cancelled?: boolean };
  'studio.hubCreate': { snapshot?: StudioSnapshot | null; cancelled?: boolean };
  'studio.splineEdit': { kind: string; handles: Array<{ id: string; x: number; z: number }>; segments: number[][] };
  'studio.stats': StudioStats;
  'studio.cavernsPreview': StudioCavernsPreview;
  'studio.textureReadback': { width?: number; height?: number; pixels?: number[]; url?: string };
  'studio.gpuStats': StudioGpuStats;
  'studio.extensions': StudioExtensions;
  'studio.contextMenu': { items: LuaMenuEntry[] };
  'studio.contextAction': { changed?: boolean; command: Record<string, unknown> | null };
  'studio.extensionAction': { command: Record<string, unknown> | null };
  'studio.extensionCreate': StudioExtensions;
  'studio.lensPreview': {position?:number[];rotation?:number[];camera?:{projection:string;fov:number;near:number;far:number;orthographicHalfHeight:number}};
  'studio.importedClipPreview': {clips?:{name:string;duration:number}[];time?:number};
  'studio.sourceModelPreview': {duration?:number;time?:number};
  'studio.attachmentsPreview': {time?:number;children?:number;duration?:number;sockets?:string[]};
  'studio.attachmentsGet': StudioAttachmentsResult;
  'studio.attachmentsSet': StudioAttachmentsResult;
  'studio.previewPlayChanges': StudioPlayReview;
  'studio.keepPlayChanges': { moved: number; amounts: number; removed: number; skipped: number; snapshot: StudioSnapshot };
  'studio.agentStart': StudioAgentInfo;
  'studio.agentStop': StudioAgentInfo;
  'studio.agentReset': StudioAgentInfo;
  'studio.assetAudit': { missing: Array<{ source: string; reference: string }>; scanned: number; truncated: boolean };
  'studio.buildToolchain': StudioToolchain;
  'studio.openProjectStudio': { ok: boolean };
  'studio.buildNativeProject': { started: boolean };
  'studio.installBuildTools': { started: boolean };
  'studio.buildStart': { started: boolean };
  'studio.buildLog': StudioBuildLog;
  'studio.buildEstimate': StudioBuildEstimate;
  'studio.buildCancel': { cancelled: boolean };
  'studio.buildReveal': { ok: boolean };
  'studio.save': StudioSnapshot;
  'studio.undo': StudioSnapshot;
  'studio.redo': StudioSnapshot;
  'studio.openProject': { cancelled: boolean; snapshot: StudioSnapshot | null };
  'studio.spectraAssetCheck': {guid:string;ok:boolean;detail:string;code:string;gpuVerified:false};
  'studio.projectDirectory': {absolute:string; entries:{name:string; directory:boolean}[]};
  'studio.assets': StudioAssetList;
  'studio.assetByGuid': StudioAssetDetail;
  'studio.assetReferences': StudioAssetReference[];
  'studio.assetDependencyPage': StudioDependencyPage;
  'studio.assetMetaPatch': StudioAssetDetail;
  'studio.assetFolderCreate': { path: string };
  'studio.assetDelete': { path:string; backup:string; historyRecorded:boolean };
  'studio.assetRecoveryQuota': StudioRecoveryStorage;
  'studio.assetHistoryResetReview': StudioAssetHistoryResetReview;
  'studio.assetHistoryResetApply': {ok:boolean};
  'studio.assetTrashList': StudioTrashPage;
  'studio.assetTrashBatchReview': StudioTrashBatchReview;
  'studio.assetTrashBatchApply': StudioTrashBatchResult;
  'studio.assetTrashReview': StudioTrashReview;
  'studio.assetTrashApply': {ok:boolean};
  'studio.assetMovePreview': StudioAssetTransferPlan;
  'studio.spectraPackageChoose': {name:string;projectPath:string;path:string}|{cancelled:true};
  'studio.assetImportPreview': StudioAssetTransferPlan | { cancelled: true };
  'studio.assetTransferCommit': StudioAssetTransferResult;
  'studio.materialsToFiles': StudioMaterialLibrary;
  'studio.materialPublicationRollbackPreview': {name:string;blockers:{kind:string;owner:string}[];journalOnlyRollbackAllowed:boolean;contentRollbackAllowed:boolean;coverage:{visited:number;scanned:number;skipped:number;truncated:boolean;dynamicReferencesVerified:boolean}};
  'studio.materialPublicationRollbackEmpty': {rolledBack:boolean;pendingPublications:import('./panels/materialSchema').MaterialPublication[]};
  'studio.materialPublicationQuarantine': {ok:boolean};
  'studio.materialPublicationRestore': {ok:boolean};
  'studio.materialPublicationRetry': {name:string;path:string;assets:Array<{path:string;guid:string;channel:string}>};
  'studio.materialPublicationFinalize': {finalized:boolean;pendingPublications:import('./panels/materialSchema').MaterialPublication[]};
  'studio.materialPublicationRepair': {restored:boolean;pendingPublications:import('./panels/materialSchema').MaterialPublication[]};
  'studio.materials': StudioMaterialLibrary;
  'studio.materialPatch': StudioMaterialLibrary;
  'studio.materialCreate': StudioMaterialLibrary;
  'studio.shaderGraphPreview': {name:string};
  'studio.materialPreview': { active: boolean; name: string };
  'studio.shaderGraphs': StudioShaderGraphList;
  'studio.shaderGraphGet': StudioShaderGraphDocument;
  'studio.shaderGraphCatalog': StudioShaderGraphCatalog;
  'studio.facialRigList': import('./panels/facialRigSchema').FacialRigList;
  'studio.facialRigGet': import('./panels/facialRigSchema').FacialRigResult;
  'studio.facialRigValidate': import('./panels/facialRigSchema').FacialRigValidation;
  'studio.facialRigSave': import('./panels/facialRigSchema').FacialRigResult;
  'studio.facialPreviewBind': StudioFacialPreviewBinding;
  'studio.facialPreviewControls': StudioFacialPreviewBinding;
  'studio.facialPreviewInfo': StudioFacialPreviewBinding;
  'studio.shaderGraphValidate': StudioShaderGraphDocument;
  'studio.shaderGraphSave': StudioShaderGraphDocument;
  'studio.placementGhost': {url:string};
  'studio.gpuEmitterPreview': {paused:boolean;time:number;error:string;gpu?:number;cpu?:number;yaw:number;pitch:number;distance:number};
  'studio.effectFilePreview': {particles:number;drawCalls:number;time:number;yaw:number;pitch:number;distance:number};
  'studio.lightingPreview': Record<string,never>;
  'studio.renderLighting': RenderLightingSettings;
  'studio.renderLightingSet': RenderLightingSettings;
  'studio.lighting': StudioLightingState;
  'studio.lightingSet': StudioLightingState;
  'studio.lightBakeJob': {running:boolean; stage:string; fraction:number; message:string};
  'studio.lightBakeDisplay': {enabled:boolean; loaded?:boolean; lightmapped?:number; probed?:number; message?:string};
  'studio.lightBakeAtlas': {png:string};
  'studio.lightAdd': StudioLightingState;
  'studio.lightUpdate': StudioLightingState;
  'studio.lightDelete': StudioLightingState;
  'studio.select': StudioSnapshot;
  'studio.setProperty': StudioSnapshot;
  'studio.viewportRect': { ok: boolean };
  'studio.viewportInput': { ok?: boolean; hit?: boolean; zones?:string[]; highlight?:number;flySpeed?:number;speedChanged?:boolean;handled?:boolean;captureGeneration?:string;captureRejected?:boolean;captureCanRecover?:boolean;captureRecoveryGeneration?:string };
}

export interface HumanSocket {name:string;bone:string;translation:number[];rotation:number[];scale:number[]}
export interface HumanWardrobeItem {independentRig?:boolean;attachmentRule?:'keep_world'|'snap';socket?:string;id:string;asset:string;slot:string;enabled:boolean;bone:string;translation:number[];rotation:number[];scale:number[];finish:'cloth'|'source';hideMeshes:string[];masks:{material:string;texture:string}[];tint?:number[]}
export interface HumanWardrobe {sockets?:HumanSocket[];version:1;hiddenMeshes:string[];items:HumanWardrobeItem[]}
export interface HumanBuildStatus {face?:HumanFaceShape;running:boolean;error?:string;path?:string;guid?:string;vertices?:number;meshes?:number;materials?:number;bytes?:number;lodTriangles?:number[];textureSize?:number}

/** Publish / Build panel (aiversebuild through the Workspace build runner). */
export interface StudioBuildFileRule { original:string;rule:{match:string;exclude?:boolean;level?:number;maxSize?:number;scale?:number} }
export interface StudioBuildTarget { rules?:StudioBuildFileRule[]; id: string; name: string; built: boolean; baseSize?: string|number|null; chunkSize?: string|number|null; split?: boolean | null }
/** game.json "protection" (docs/protected-build.md), edited by the Build panel's Protection card. */
export type StudioProtection = {
  encryptAssets: boolean; stripSymbols: boolean; keySource: 'derived' | 'server';
  keyServer: string; offlineAfterActivation: boolean; antiDebug: boolean; obfuscateCode: boolean;
};
export interface StudioBuildInfo {
  gameWindow?:Record<string,unknown>|null; windowRevision?:string;
  protection?:Partial<StudioProtection>|null; protectionRevision?:string;
  /** Shipped build size card (docs/build-size.md). */
  size?:{optimizeSize?:boolean;engineModules?:'all'|'auto'|'custom';androidAbis?:string[]|null}|null; sizeRevision?:string;
  webGraphics?:{mode?:'auto'|'webgpu'|'webgl2';webgpu?:boolean;pack?:boolean;packPath?:string;packBytes?:number;summary?:string}|null; webGraphicsRevision?:string;
  markup?:{release?:boolean}|null; markupRevision?:string;
  nativeModules?: { required: string[]; missing: string[]; built: boolean; ready: boolean; why?: string; launch: string };
  rules?:StudioBuildFileRule[];
  project?: string; baseSize?: string|number|null; chunkSize?: string|number|null; splitDefault?: boolean; compression?: number; atlasEnabled?: boolean; atlasPages?: number | Record<string, number> | null;
  targets: StudioBuildTarget[]; toolFound: boolean; outDir: string; running: boolean; label: string; exitCode: number; runs: number;
  dirty: boolean; identity: { name: string; id: string; version: string; build: number; orientation: string };
}
export interface StudioToolchainRequirement { id: string; name: string; required: boolean; found: boolean; autoInstall: boolean;
  path?: string; version?: string; detail?: string; install?: string; size?: string; manual?: string }
export interface StudioToolchain { target: string; host: string; hostSupported: boolean; hostNote?: string; ok: boolean; missing: string[];
  requirements: StudioToolchainRequirement[] }
export interface StudioBuildLog { run:number; from: number; next: number; text: string; size: number; running: boolean; label: string; exitCode: number; cancelled: boolean; runs: number; logFile: string }
export interface StudioBuildEstimate { fixRun?: number; fixToken?: string; target: string; pack: Record<string, unknown>; atlas?: { enabled?: boolean; atlased?: number; pages?: number; occupancyPercent?: number; bytesSaved?: number;
    gpuBytesBefore?: number; gpuBytesAfter?: number; textureBindsBefore?: number; textureBindsAfter?: number;
    excluded?: { path: string; reason: string; fixMaxSize?: number }[] } | null; split?: { baseBytes: number; totalBytes: number; chunkSize: number; chunks: { file: string; bytes: number; files: number }[] };
  fileRules?: Array<{path: string; what: string; before?: number; after?: number}>;
  files?: Array<{ path:string; rawBytes:number; storedBytes:number; codec:string }>;
  heaviest: Array<{ path?: string; file?: string; bytes?: number; storedBytes?: number }> }

export interface MetaHumanReport { pending?:boolean; detected:boolean; score:number; headBone:string; faceMeshes:string[]; hiddenMaterials:string[]; materialRoles:Record<string,string>;
  channelsFound:number; channelsMissing:string[]; facialJoints:number; correctiveJoints:number; skins:number; lodLevels:number; notes:string[]; look:HumanLook; face:HumanFaceShape;
  rig?: { halfJoints:number; twistJoints:number; jawJoint:boolean; eyeJoints:boolean } }
export type StudioAlignMode = 'minX' | 'centerX' | 'maxX' | 'minZ' | 'centerZ' | 'maxZ' | 'distributeX' | 'distributeZ' | 'ground';
/** Undo history: applied steps first (oldest → newest), then the redo branch; position = applied count. */
export interface StudioHistory { steps: Array<{ label: string; done: boolean }>; position: number; version?:string; scope?:'map'; strokeActive?:boolean; persistent?:boolean; persistenceWarning?:string }
export interface StudioProjectHistory { scope:'project'; steps: StudioHistory['steps']; position:number; version:string; strokeActive:boolean; canUndo:boolean; canRedo:boolean; bytes:number; maxBytes:number; maxSteps:number; blockedReason?:string; persistent?:boolean; persistenceWarning?:string }

export type StudioAssetHistory = Omit<StudioProjectHistory,'scope'> & {scope:'assets'; undoModelFolder?:boolean; redoModelFolder?:boolean};

export interface StudioPlanetForestMarker {id:string;type:string;placement:{body:string;face:number;x:number;y:number}}
export interface StudioPlanetForestDocument {available:boolean;mapPath:string;revision:string;moduleEnabled:boolean;physicsRequested:boolean;override:boolean;forest:unknown;catalog:unknown;markers:StudioPlanetForestMarker[];presets?:string[];bodies?:string[]}
export interface StudioPlanetForestPlant {viewPriority?:number;species:number;key:string;body:string;cell:number;ageTicks:string;matureTicks?:string;generation?:number;parentKey?:string;established?:boolean;maturityFactor?:number;waterFactor?:number;supportPermille:number;dead:boolean;fallen:boolean;harvested:boolean;spent:boolean;physical:boolean;remainingUnits:string|null;initialUnits:string|null;pending?:boolean;motionTick?:number|null;awake?:boolean;position?:number[];up?:number[];rootRadiusCm?:number;rootDepthCm?:number;east?:number[];habit?:'tree'|'shrub'|'grass';sizePermille?:number;foliagePermille?:number;exposedCm?:number;visibleRoots?:boolean;windLocal?:number[];stormWindLocal?:number[];mappedWeather?:boolean;seasonPermille?:number;climateTick?:string;capsule?:{center:number[];axis:number[];right?:number[];radius:number;halfHeight:number}}
export interface StudioPlanetForestLive {active:boolean;focusBody?:string;focusPlantCount?:number;cameraPrioritized?:boolean;viewCandidates?:number;tick?:number;plantCount?:number;deadCount?:number;fallenCount?:number;spentCount?:number;physicalCount?:number;pendingCount?:number;rejected?:number;truncated?:boolean;windZonesCapped?:boolean;stormsCapped?:boolean;plants?:StudioPlanetForestPlant[]}

/** Native time_series_preview projection. Raw Q16 integers remain exact in transit. */
export interface StudioTimeSeries {
  recording: string;
  timeUs: number[];
  channels: Array<{
    id: string;
    source: string;
    unit: string;
    readings: Array<{ raw: string; recorded: boolean } | null>;
  }>;
}

// Read-only PULSE reports returned by the existing studio.op Workspace bridge.
export type PulseOp = 'pulse_summary' | 'pulse_frame' | 'pulse_compare';
export interface PulseMetrics {
  frames: number; overBudget: number; lostMs: number; worstFrame: number;
  p50Ms: number; p95Ms: number; p99Ms: number; peakMs: number;
  gpuSamples: number; gpuP95Ms: number | null;
}
export interface PulseProjectMap {
  status:'ready'; epoch:string; revision:string; captureSha256:string;
  mapIdentity:string; projectIdentity:string; mapRegion:string;
  width:number; height:number; stride:number; terrain:number[];
  objects:[number,number][]; roads:[number,number][]; partial:boolean;
}
export interface PulseLocation extends PulseMetrics {
  worstEye?:[number,number,number]|null;
  region: string | null; cell: [number, number, number] | null; yawDeg: number | null;
}
export interface PulseSituation extends PulseMetrics { events: string[]; match: 'exact' | 'contains' }
export interface PulseInterval {
  firstFrame:number; lastFrame:number; frames:number; worstFrame:number; ms:number; overBudget:number;
  gpuMs:number|null; gpuSamples:number; memorySamples:number; memoryBytes:number|null; memoryMetric:string|null;
}
export interface PulseMemory {
  samples:number; firstBytes:number; lastBytes:number; peakBytes:number; peakFrame:number; deltaBytes:number|null;
}
export interface PulseResource {
  kind:string; id:string; frames:number; overBudget:number; lostMs:number; peakMs:number|null;
  msSamples:number; worstFrame:number; confidence:'association';
}
export interface PulseFrame {
  f: number; ms: number; body?: number; outsideBodyMs?: number | null; trigger?: string;
  ctx: { region?: string; events?: string[]; eye?: [number, number, number]; yaw?: number; tick?: number;
    pacing?: {endFrameMs:number; nextFrameMs:number};
    streaming?: Record<string,number>; memory?: Record<string,number>;
    resources?: {kind:string; id:string; count?:number; ms?:number}[];
  };
  s: Record<string, number>; scopeCount: number; diagnostics?:Record<string,number>;
  gpu: {ms: number; p: Record<string, number>; passCount: number} | null;
}
export interface PulseContrast {
  inBudgetPeers: number;
  outsideBody?: {ms: number; referenceP50Ms: number; samples: number; deltaMs: number} | null;
  increases: {domain: 'host' | 'gpu'; label: string; referenceP50Ms: number; samples: number; deltaMs: number}[];
}
interface PulseReport {
  schema: 1; snapshotOnly: true; captureSha256: string; budgetMs: number; cellSize: number; summary: PulseMetrics;
  coverage: { positionedFrames: number; eventContextFrames: number; triggerFrames: number[] };
}
export interface PulseSummary extends PulseReport {
  mapIdentity?:string|null; projectIdentity?:string|null; mapRegion?:string|null;
  projectMap?:PulseProjectMap|{status:'unverified'|'mismatch'|'dirty'|'unsupported'};
  view: 'summary'; hotspots: PulseLocation[]; situations: PulseSituation[];
  coverage: PulseReport['coverage'] & { locationGroups: number; situationGroups: number; resourceGroups?:number };
  worst: PulseFrame; contrast: PulseContrast;
  timeline?:PulseInterval[]; memory?:Record<string,PulseMemory>; resources?:PulseResource[];
  streaming?: {samples:number; peaks:Record<string,number|null>; stallSamples:number; stallDelta:number|null}|null;
  endurance?: {elapsedSeconds:number|null; earlyP95Ms:number|null; lateP95Ms:number|null; deltaP95Ms:number|null;
    windowFrames:number; sameObservedMix:boolean|null}|null;
  memoryHistory?: (PulseMemory & {metric:string; firstTime:number; lastTime:number; firstFrame:number; lastFrame:number})|null;
  frameHistory?: {frames:number; windowFrames:number; firstP95Ms:number; lastP95Ms:number; deltaP95Ms:number;
    firstTime:number; lastTime:number; firstFrame:number; lastFrame:number}|null;
}
export interface PulseDetail extends PulseReport { view: 'frame'; frame: PulseFrame; contrast: PulseContrast }
export interface PulseComparison extends PulseReport {
  view: 'compare'; baselineSha256: string;
  compare: {baseline: PulseMetrics; deltaP95Ms: number; deltaPeakMs: number; deltaGpuP95Ms: number | null;
    sameObservedMix: boolean; sameObservedRoute?: boolean | null};
}
export type PulseSnapshotOp = 'pulse_survey_report' | 'pulse_experiment_report' | 'pulse_reproduction_report';
interface PulseSnapshot {
  schema:1; snapshotOnly:true; reportSha256:string;
}
export interface PulseSurvey extends PulseSnapshot {
  view:'survey'; summary:{rows:number; frames:number; overBudget:number; fps:number};
  lanes:{row:number; startX:number; endX:number; z:number; frames:number; p95Ms:number; peakMs:number;
    worstFrame:number; overBudget:number; lostMs:number; captureSha256:string}[];
}
export interface PulseExperiment extends PulseSnapshot {
  view:'experiment';
  summary:{order:'ABBA'; visual?:{pairRatios:number[];controlRatios:number[]}; setting:string; a:string; b:string; confidence:'descriptive'; sameObservedRoute:true;
    pairs:{baseline:number; candidate:number; deltaP95Ms:number; deltaGpuP95Ms:number|null}[];
    control:{aDeltaP95Ms:number; bDeltaP95Ms:number}};
  runs:{variant:'A'|'B'; summary:Pick<PulseMetrics,'frames'|'p95Ms'|'gpuSamples'|'gpuP95Ms'>}[];
}

export interface PulseReproduction extends PulseSnapshot {
  view:'reproduction'; clientSha256:string; candidateSha256:string; captureSha256:string; replaySha256:string|null;
  summary:{row:number; frame:number; tick:number; ms:number; frames:number; budgetMs:number; sameBuild:boolean;
    sameObservedRoute:true; mode:'matchAndCamera'|'camera'; confidence:'descriptive'; maxControlDeltaMs:number;
    status:'withinBudget'|'notReproduced'|'unstable'|'reproduced'|'improved'|'regressed'|'unchanged'};
  runs:{variant:'A'|'B'; frame:number; captureSha256:string; ms:number; p95Ms:number; peakMs:number}[];
  pairs:{baseline:number; candidate:number; deltaMs:number; deltaP95Ms:number}[];
}
