import { useLuaMenu } from './panels/useLuaMenu';
import { extensionWindowFor } from './panels/agentLogic';
import { useCallback, useEffect, useMemo, useRef, useState } from 'react';
import {AssetShelf,useBottomShelf} from './components/AssetShelf';
import {windowPanelGroups} from './windowGroups';
import { ReferenceProvider } from './components/ReferenceProvider';
import { revealProjectAsset } from './assetNavigation';
import { keyLabels, menuShortcut, shortcutKey } from './keyboard';
import { ChevronDown, Search, Settings2 } from 'lucide-react';
import { invoke, nativeConnected, nativeWindowAction, nativeWindowResize, onNativeEvent } from './bridge';
import { parseUiAutomation, runUiAutomation } from './uiAutomation';
import {
  STUDIO_PANEL_TITLES, STUDIO_PANEL_HOME, isStudioPanel, availableStudioPanels, gatedPanels, setPanelAvailable, pluginPanels, DOCK_PRESET_EVENT, closeTab, dockStacks, panelStack, reopenTab
} from './nestedDock';
import {
  WORKSPACES, WORKSPACE_INFO, readActiveWorkspace, readWorkspaceDock, saveActiveWorkspace,
  saveWorkspaceDock, workspaceDockTree, type StudioWorkspace
} from './workspaces';
import type { CommandEntry } from './commandSearch';
import { StudioDialog } from './ui';
import CommandPalette from './components/CommandPalette';
import PanelErrorBoundary from './components/PanelErrorBoundary';
import { ProjectLoadingDialog, SceneLoadingStrip, sceneLoadingText, useProjectLoading } from './components/ProjectLoading';
import StudioStatusBar from './components/StudioStatusBar';
import WorkspaceTabs from './components/WorkspaceTabs';
import type { StudioPanel } from './nestedDock';
import type { StudioAsset, StudioEntity, StudioInspector, StudioSnapshot } from './types';
import HeaderGameControls, {useStudioGameState} from './components/HeaderGameControls';
import LayoutMenu from './components/LayoutMenu';
import engineLogo from '../../../engine/assets/branding/mark.png';
import NestedDockWorkspace from './components/NestedDockWorkspace';
import StudioMenuBar, { type StudioMenu } from './components/StudioMenuBar';
import WelcomeTour, { tourSeen } from './components/WelcomeTour';
import ProjectHub from './components/ProjectHub';
import ProjectMigration from './components/ProjectMigration';
import ProjectSplash from './components/ProjectSplash';
import { renderStudioPanel } from './panels/StudioPanelRenderer';
import { resetLive } from './panels/livePlay';
import {
  floatOwner, floatingPanels, floatingParams, forgetFloatTree, newFloatKey, readFloatTree, readFloating, releasePanel,
  removeFloatWindow, saveFloatTree, saveFloating, setFloatPanels, treePanels, updateFloatingFrame, validFloatKey,
  type FloatingWindow
} from './floating';
import './components/FloatingShell.css';

/** Menu shortcut glyph. Windows shows Ctrl; macOS keeps the command mark. */
const windowsHost = typeof navigator !== 'undefined' && /Win/i.test(navigator.platform + navigator.userAgent);


/** Set when this WebView is a floating window (`?window=…&panels=…`), null in the main window. */
const FLOAT = floatingParams();
const WINDOW_KEY = FLOAT?.key ?? 'main';
const field = (payload: unknown, key: string): unknown =>
  payload && typeof payload === 'object' && key in payload ? (payload as Record<string, unknown>)[key] : undefined;
const broadcast = (event: string, payload: unknown) =>
  void invoke('studio.windowBroadcast', { event, payload }).catch(console.warn);
/** Tell every other Studio window that this one now shows `panel`. */
const announceTaken = (panel: StudioPanel) => broadcast('ui.panelTaken', { panel, by: WINDOW_KEY });
const knownPanel = (value: unknown): value is StudioPanel => isStudioPanel(value);
const showPanelEvent = (panel: StudioPanel) =>
  window.dispatchEvent(new CustomEvent('studio:show-panel', { detail: panel }));

function hierarchyRows(nodes: StudioEntity[], parentId?: string, depth = 0):
  Array<{ node: StudioEntity; depth: number }> {
  return nodes.filter(node => node.parentId === parentId)
    .flatMap(node => [{ node, depth }, ...hierarchyRows(nodes, node.id, depth + 1)]);
}

import { STUDIO_LOCALES, saveLocale, tr, useLocale, type StudioLocale } from './locale';
import { setPluginWindowLocale, usePluginWindows } from './panels/pluginWindows';
import { startPluginRuntime } from './pluginHost';
import type { StudioMenuItem } from './ui';
import { applyMenuContributions } from './contributions';
import { useContributionRevision } from './components/ExtensionSlot';

/** Menu labels in the Studio language; labels without a translation stay in English. */
function localizeMenus(menus: StudioMenu[], locale: StudioLocale): StudioMenu[] {
  const item = (entry: StudioMenuItem): StudioMenuItem =>
    ({ ...entry, label: tr(locale, entry.label), children: entry.children?.map(item) });
  return menus.map(menu => ({ ...menu, label: tr(locale, menu.label), items: () => menu.items().map(item) }));
}

import { modes, accents, readAppearance, applyAppearance, saveAppearance, observeAppearance, type Appearance } from './theme/appearance';

export default function App() {
  const [snapshot, setSnapshot] = useState<StudioSnapshot | null>(null);
  const [search, setSearch] = useState('');
  const [error, setError] = useState('');
  const [busy, setBusy] = useState(false);
  const [appearance, setAppearance] = useState(readAppearance);
  const locale = useLocale();
  // Menus and the palette rebuild when a plugin adds, changes or removes a contribution.
  const contributions = useContributionRevision();
  const pluginWindows = usePluginWindows();
  useEffect(() => { document.documentElement.lang = locale; setPluginWindowLocale(locale); }, [locale]);
  // Trusted plugins run in every Studio page (activate(studio)); see pluginHost.ts.
  useEffect(() => { startPluginRuntime(); }, []);
  const changeAppearance = (patch: Partial<Appearance>) => {
    const next = {...readAppearance(), ...patch};
    saveAppearance(next);
    setAppearance(next);
  };
  useEffect(() => observeAppearance(setAppearance), []);
  useEffect(() => applyAppearance(appearance), [appearance]);
  useEffect(() => onNativeEvent((event, payload) => {
    if (event !== 'appearance.command' || FLOAT) return;
    const mode = modes.find(value => value === field(payload, 'mode'));
    const accent = accents.find(value => value === field(payload, 'accent'));
    changeAppearance({...mode && {mode}, ...accent && {accent}});
  }), []);
  const [workspace, setWorkspace] = useState<StudioWorkspace>(readActiveWorkspace);
  const [dock, setDock] = useState(() => FLOAT ? readFloatTree(FLOAT.key, FLOAT.panels) : readWorkspaceDock(readActiveWorkspace()));
  const shelf=useBottomShelf(dock,workspace);
  // A move can only be reverted while its result is still the current layout.
  // Never apply it to another workspace, or after a close, resize or float.
  const [dockUndo,setDockUndo]=useState<{previous:typeof dock;next:typeof dock}|null>(null);
  const [assetHost,setAssetHost]=useState<HTMLDivElement|null>(null);
  const [floating, setFloating] = useState<FloatingWindow[]>(() => FLOAT ? [] : readFloating());
  const [palette, setPalette] = useState<string | null>(null); // null = closed, else initial query
  const [paletteAssets, setPaletteAssets] = useState<StudioAsset[]>([]);
  type GraphPanel='anim_graph'|'anim_rig';
  type OpenGraph=import('./panels/AnimationGraphPanel').GraphOpenRequest;
  const [graphRequests,setGraphRequests]=useState<Partial<Record<GraphPanel,OpenGraph>>>({});
  const [natureRequest,setNatureRequest]=useState<import('./types').NatureOpenRequest>();
  const [animationRequest,setAnimationRequest]=useState<import('./types').AnimationAuthoringRequest>();
  useEffect(()=>onNativeEvent((event,payload)=>{
    if(event==='game.open'){if(!FLOAT)showPanelEvent('game');return;}
    if(event==='nature.command'){
      const source=field(payload,'openSource'),epoch=field(payload,'epoch');
      if((source!=='map'&&source!=='game')||epoch!==snapshot?.graphDocument?.epoch||typeof epoch!=='string')return;
      if(FLOAT?panelStack(dock,'physis')!==null:!floatOwner(floating,'physis'))setNatureRequest({source,epoch});
      if(!FLOAT)showPanelEvent('physis');
      return;
    }
    if(event==='animation.graphOpen'){
      const panel=field(payload,'panel'),project=field(payload,'project'),name=field(payload,'name'),graph=field(payload,'graph');
      if((panel!=='anim_graph'&&panel!=='anim_rig')||typeof name!=='string'||typeof project!=='string'||!Array.isArray(field(graph,'nodes')))return;
      if(FLOAT?panelStack(dock,panel)!==null:!floatOwner(floating,panel)){
        const request={name,project,graph:graph as OpenGraph['graph'],revision:String(field(payload,'revision')??''),inline:field(payload,'inline')===true};
        setGraphRequests(current=>({...current,[panel]:request}));
      }
      if(!FLOAT)showPanelEvent(panel);
      return;
    }
    if(event!=='animation.authoringOpen')return;
    const name=field(payload,'name'),project=field(payload,'project'),tab=field(payload,'tab');
    if(typeof name!=='string'||typeof project!=='string'||(tab!=='clips'&&tab!=='graph'))return;
    const panel=tab==='clips'?'animation':'modeling';
    if(FLOAT?panelStack(dock,panel)!==null:!floatOwner(floating,panel))setAnimationRequest({name,project,tab});
    if(!FLOAT)showPanelEvent(panel);
  }),[dock,floating,snapshot?.graphDocument?.epoch]);
  const [scriptLocation,setScriptLocation] = useState<{project:string; path:string; line:number} | null>(null);
  const [connected] = useState(nativeConnected);
  // Panels whose operations depend on a build option appear once the host reports those operations.
  const [panelGate,setPanelGate] = useState(0);
  const projectPath = snapshot?.project.path ?? '';
  useEffect(() => {
    if (!connected) return;
    let live = true;
    void Promise.all(gatedPanels().map(panel => invoke('studio.ops', { panel })
      .then(r => setPanelAvailable(panel, (r.ops ?? []).length > 0)).catch(() => setPanelAvailable(panel, false))))
      .then(() => { if (live) setPanelGate(n => n + 1); });
    return () => { live = false; };
  }, [connected, projectPath]);
  useEffect(() => {
    if (!connected || FLOAT) return;
    const windows=availableStudioPanels().map(id=>{
      const group=WORKSPACES.find(key=>{
        const {left,center,right,bottom}=WORKSPACE_INFO[key];
        return [...left,...center,...right,...bottom].includes(id);
      })??'service';
      return {id,title:STUDIO_PANEL_TITLES[id],group,open:!!(panelStack(dock,id)||floatOwner(floating,id))};
    });
    void invoke('studio.panelInventory',{windows}).catch(console.warn);
  },[connected,dock,floating,panelGate]);
  const panelIds = useMemo(() => treePanels(dock), [dock]);
  const watchPlay = !FLOAT || panelIds.some(id => ['hierarchy','inspector','scripts','console'].includes(id));
  const [game,setGame] = useStudioGameState(connected && !!snapshot?.project.path && watchPlay,
    !FLOAT || panelIds.includes('console'), snapshot?.project.path);
  const [sceneAction, setSceneAction] = useState('');
  const [hoverId, setHoverId] = useState('');
  const [dockHover, setDockHover] = useState(false); // a floating window is dragged over the main window
  const [loading, clearLoading] = useProjectLoading();
  // Requests answered while the native side opens a project are expected, not errors.
  useEffect(() => { if (error === 'Project is loading') setError(''); }, [error]);
  useEffect(() => { resetLive(); }, [game?.active,game?.epoch]); // live refs belong to one session
  const [settingsOpen, setSettingsOpen] = useState(false);
  const settingsRef = useRef<HTMLElement>(null);
  const settingsToggleRef = useRef<HTMLButtonElement>(null);
  // Close the settings popover like other Studio popovers: Escape or a pointer down outside it.
  useEffect(() => {
    if (!settingsOpen) return;
    const outside = (event: PointerEvent) => {
      const target = event.target as Node;
      if (settingsRef.current?.contains(target) || settingsToggleRef.current?.contains(target)) return;
      setSettingsOpen(false);
    };
    const escape = (event: KeyboardEvent) => {
      if (event.key !== 'Escape') return;
      event.preventDefault();
      if (settingsRef.current?.contains(document.activeElement)) settingsToggleRef.current?.focus();
      setSettingsOpen(false);
    };
    window.addEventListener('pointerdown', outside);
    window.addEventListener('keydown', escape);
    return () => {
      window.removeEventListener('pointerdown', outside);
      window.removeEventListener('keydown', escape);
    };
  }, [settingsOpen]);
  const [tourOpen, setTourOpen] = useState(() => !tourSeen());
  const [hubOpen, setHubOpen] = useState(false);
  const migrationLifetime = snapshot?.project.migrationLifetime;
  const [migrationDismissed, setMigrationDismissed] = useState('');
  const [uiScale, setUiScale] = useState<number>(() => {
    const stored = Number(window.localStorage.getItem('aiverse.studio.uiScale'));
    return Number.isFinite(stored) && stored >= 0.75 && stored <= 2 ? stored : 1;
  });
  const [projectRecord,setProjectRecord]=useState<{group:import("./types").ProjectRuleGroup;key:string}|null>(null);
  const [inspectorRecord,setInspectorRecord]=useState<import('./panels/StudioPanelRenderer').InspectorRecord|null>(null);
  const [inspectorPin, setInspectorPin] = useState<{
    entity: StudioEntity; inspector: StudioInspector | null;
  } | null>(null);
  useEffect(() => {
    // Scale type, not the page. CSS zoom grew the layout past the monitor and
    // moved the native scene view, which is placed from unzoomed CSS pixels.
    document.documentElement.style.zoom = '';
    document.documentElement.style.setProperty('--au-ui-scale', String(uiScale));
    window.localStorage.setItem('aiverse.studio.uiScale', String(uiScale));
    return () => { document.documentElement.style.removeProperty('--au-ui-scale'); };
  }, [uiScale]);

  // The web view covers the frame, so Windows never sees the edges. The outer pixels start the system resize.
  useEffect(() => {
    if (!windowsHost || FLOAT) return;
    const border = 8;
    type ResizeEdge = 'left' | 'right' | 'top' | 'bottom' | 'top-left' | 'top-right' | 'bottom-left' | 'bottom-right';
    const edgeAt = (x: number, y: number): ResizeEdge | '' => {
      const left = x <= border;
      const right = x >= window.innerWidth - border;
      const top = y <= border;
      const bottom = y >= window.innerHeight - border;
      if (top && left) return 'top-left';
      if (top && right) return 'top-right';
      if (bottom && left) return 'bottom-left';
      if (bottom && right) return 'bottom-right';
      if (left) return 'left';
      if (right) return 'right';
      if (top) return 'top';
      if (bottom) return 'bottom';
      return '';
    };
    const cursorClass = (edge: ResizeEdge) => edge === 'left' || edge === 'right' ? 'studio-edge-ew'
      : edge === 'top' || edge === 'bottom' ? 'studio-edge-ns'
      : edge === 'top-left' || edge === 'bottom-right' ? 'studio-edge-nwse' : 'studio-edge-nesw';
    const paint = (edge: ResizeEdge | '') => {
      const root = document.documentElement;
      root.classList.remove('studio-edge-ew', 'studio-edge-ns', 'studio-edge-nwse', 'studio-edge-nesw');
      if (edge) root.classList.add(cursorClass(edge));
    };
    const move = (event: PointerEvent) => { if (event.buttons === 0) paint(edgeAt(event.clientX, event.clientY)); };
    const down = (event: PointerEvent) => {
      if (event.button !== 0) return;
      const edge = edgeAt(event.clientX, event.clientY);
      if (!edge) return;
      const target = event.target instanceof Element ? event.target : null;
      if (target?.closest('button,a,input,select,textarea')) return;
      event.preventDefault();
      nativeWindowResize(edge);
    };
    window.addEventListener('pointermove', move);
    window.addEventListener('pointerdown', down, true);
    return () => {
      window.removeEventListener('pointermove', move);
      window.removeEventListener('pointerdown', down, true);
      paint('');
    };
  }, []);

  // Store browser-only layout (not engine state) with bounded write frequency.
  useEffect(() => {
    if (FLOAT) return; // a floating window never owns the main dock layout
    const handle = window.setTimeout(() => saveWorkspaceDock(workspace, dock), 180);
    return () => window.clearTimeout(handle);
  }, [dock, workspace]);
  // Each workspace keeps its own arrangement; switching never loses the current one.
  const switchWorkspace = useCallback((next: StudioWorkspace) => {
    if (next === workspace) return;
    saveWorkspaceDock(workspace, dock);
    saveActiveWorkspace(next);
    setWorkspace(next);
    setDock(readWorkspaceDock(next));
  }, [workspace, dock]);
  // Character Creator "studio layout" button: open the Character workspace.
  useEffect(() => {
    const preset = (event: Event) => {
      if ((event as CustomEvent<string>).detail !== 'character') return;
      // The layout button restores the default Character arrangement.
      switchWorkspace('character'); setDock(workspaceDockTree('character'));
    };
    window.addEventListener(DOCK_PRESET_EVENT, preset);
    return () => window.removeEventListener(DOCK_PRESET_EVENT, preset);
  }, [switchWorkspace]);

  const refresh = useCallback(async () => {
    try {
      setSnapshot(await invoke('studio.snapshot', {}));
      setError('');
    } catch (e) { setError(e instanceof Error ? e.message : String(e)); }
  }, []);
  useEffect(() => {
    void refresh();
    return onNativeEvent((event,payload) => {
      if(event==='spectrafx.packageStaged'){
        showPanelEvent('fx_graph');
      } else if (event === 'material.preview') {
        void refresh();
      } else if (event === 'viewport.hover') {
        setHoverId(payload && typeof payload === 'object' && 'message' in payload ? String(payload.message) : '');
      } else if (event === 'viewport.action') {
        setSceneAction(payload && typeof payload === 'object' && 'message' in payload ? String(payload.message) : '');
      } else if (event === 'ui.panelTaken') {
        // Another window now shows this panel (a tab dragged across windows).
        const panel = field(payload, 'panel');
        if (knownPanel(panel) && field(payload, 'by') !== WINDOW_KEY) {
          setDock(t => panelStack(t, panel) !== null ? closeTab(t, panel) : t);
          if (!FLOAT && validFloatKey(field(payload, 'by'))) setFloating(list => setFloatPanels(list, String(field(payload, 'by')),
            [...(list.find(item => item.key === field(payload, 'by'))?.panels ?? []), panel]));
        }
      } else if (FLOAT && event === 'ui.activatePanel') {
        const panel = field(payload, 'panel');
        if (knownPanel(panel)) setDock(t => panelStack(t, panel) !== null ? reopenTab(t, panel) : t);
      } else if (!FLOAT && event === 'window.floatClosed') {
        const key = field(payload, 'message');
        if (validFloatKey(key)) window.dispatchEvent(new CustomEvent('studio:float-closed', { detail: key }));
      } else if (!FLOAT && event === 'window.dockHover') {
        setDockHover(field(payload, 'over') === true);
      } else if (!FLOAT && event === 'window.floatFrame') {
        setFloating(list => updateFloatingFrame(list, payload));
      } else if (!FLOAT && event === 'ui.floatPanels') {
        const key = field(payload, 'window');
        if (validFloatKey(key)) setFloating(list => setFloatPanels(list, key, field(payload, 'panels')));
      } else if (!FLOAT && (event === 'ui.showPanel' || event === 'ui.dockPanel')) {
        const panel = field(payload, 'panel');
        if (knownPanel(panel)) window.dispatchEvent(new CustomEvent(event === 'ui.dockPanel' ? 'studio:dock-panel' : 'studio:show-panel', { detail: panel }));
      } else if (!FLOAT && event === 'ui.reviewMigration') {
        setMigrationDismissed(current => current === field(payload, 'lifetime') ? '' : current);
      } else if (event === 'project.selection') {
        const group=field(payload,'group'),key=field(payload,'key');
        if ((group==='types'||group==='resources'||group==='techs'||group==='factions') && typeof key==='string') setProjectRecord({group,key});
      } else if (event === 'inspector.selection') {
        const slot=field(payload,'index');
        const kind=field(payload,'kind'),key=field(payload,'key');
        if((kind==='area' || kind==='region' || kind==='body') && typeof key==='string')setInspectorRecord({kind,key});
        else if(kind==='block' && typeof key==='string')setInspectorRecord({kind,key,index:typeof slot==='number'?slot:undefined});
        else if((kind==='wave'||kind==='trigger') && typeof slot==='number')setInspectorRecord({kind,index:slot});
        else if(kind==='player' && typeof slot==='number')setInspectorRecord({kind,slot});
        else setInspectorRecord(null);
        setInspectorPin(null);
      } else if (event === 'workspace.changed' || event === 'selection.changed' ||
                 event === 'document.changed') void refresh();
    });
  }, [refresh]);

  const historyAction = useCallback(async (method: 'studio.save' | 'studio.undo' | 'studio.redo') => {
    if (method !== 'studio.save') setInspectorPin(null); // positional entity IDs may be reassigned by history
    setBusy(true);
    try { setSnapshot(await invoke(method, {})); setError(''); }
    catch (e) { setError(e instanceof Error ? e.message : String(e)); }
    finally { setBusy(false); }
  }, []);

  const openProject = async () => {
    if (!connected || busy) return;
    setBusy(true);
    try {
      const result = await invoke('studio.openProject', {});
      if (result.snapshot) { setInspectorPin(null); setSnapshot(result.snapshot); }
      setError('');
    } catch (e) { setError(e instanceof Error ? e.message : String(e)); }
    finally { setBusy(false); }
  };

  useEffect(() => {
    // Editor chrome: no browser context menu (Reload/Inspect…) except in text fields.
    const menu = (event: MouseEvent) => {
      if (!(event.target instanceof HTMLElement && event.target.closest('input,textarea,[contenteditable="true"]')))
        event.preventDefault();
    };
    window.addEventListener('contextmenu', menu);
    return () => window.removeEventListener('contextmenu', menu);
  }, []);
  useEffect(() => {
    const shortcut = (event: KeyboardEvent) => {
      if (event.defaultPrevented || !(event.metaKey || event.ctrlKey)) return;
      const key = shortcutKey(event);
      // Scene owns duplicate through native InputFlow regardless of the
      // registration order of window-level keyboard listeners.
      if(key==='d'&&event.target instanceof HTMLElement&&event.target.closest('[data-scene-input="true"]')&&
         !event.target.closest('input,textarea,select,[contenteditable="true"]'))return;
      // Global navigation works even while a request is in flight.
      if (key === 'k' && !event.altKey && !event.shiftKey) { event.preventDefault(); setPalette(current => current === null ? '' : null); return; }
      if (key === 'p') {
        event.preventDefault();
        window.dispatchEvent(new CustomEvent('studio:play-control', { detail: event.altKey ? 'step' : event.shiftKey ? 'pause' : 'toggle' }));
        return;
      }
      const ws = FLOAT ? undefined : WORKSPACES.find(id => WORKSPACE_INFO[id].key === key);
      if (ws && !event.altKey && !event.shiftKey) { event.preventDefault(); switchWorkspace(ws); return; }
      if (event.altKey || busy) return;
      const target = event.target;
      const editable = target instanceof HTMLElement &&
        !!target.closest('input,textarea,[contenteditable="true"]');
      if (key === 'o' && connected) { event.preventDefault(); void openProject(); }
      else if (key === 's' && event.shiftKey && connected && snapshot?.project.path) {
        event.preventDefault();
        void invoke('studio.saveAs', {}).then(setSnapshot).catch(e => setError(e instanceof Error ? e.message : String(e)));
      } else if (key === 's' && connected && snapshot?.project.path) {
        event.preventDefault();
        if (snapshot.project.dirty) void historyAction('studio.save');
      } else if (key === 'd' && !editable && !event.shiftKey) {
        event.preventDefault();
        window.dispatchEvent(new CustomEvent('studio:entity-action', { detail: 'duplicate' }));
      } else if (key === 'z' && !editable && !event.shiftKey && snapshot?.history.canUndo) {
        event.preventDefault();
        void historyAction('studio.undo');
      } else if (((key === 'z' && event.shiftKey) || key === 'y') &&
                 !editable && snapshot?.history.canRedo) {
        event.preventDefault();
        void historyAction('studio.redo');
      }
    };
    window.addEventListener('keydown', shortcut);
    return () => window.removeEventListener('keydown', shortcut);
  }, [busy, connected, snapshot, historyAction, switchWorkspace]);

  // Selection is cheap and must not flash every control as disabled (no global busy).
  const select = async (id: string | null, mode: 'replace' | 'add' | 'toggle' = 'replace') => {
    try { setSnapshot(await invoke('studio.select', { id, mode })); setError(''); }
    catch (e) { setError(e instanceof Error ? e.message : String(e)); }
  };
  const selectIds = async (ids: string[], mode: 'replace' | 'add' | 'toggle' = 'replace') => {
    try { setSnapshot(await invoke('studio.select', { ids, mode })); setError(''); }
    catch (e) { setError(e instanceof Error ? e.message : String(e)); }
  };
  const changeProperty = async (key: string, value: string | number | boolean, componentId?: string) => {
    const entityId = inspectorPin?.entity.id ?? snapshot?.selectedId;
    if (!entityId) return;
    setBusy(true);
    try {
      // The pinned Inspector re-reads its entity after every snapshot change.
      setSnapshot(await invoke('studio.setProperty', { entityId, componentId, key, value }));
      setError('');
    } catch (e) { setError(e instanceof Error ? e.message : String(e)); }
    finally { setBusy(false); }
  };
  // Refresh the pinned object from native by ID without changing global selection.
  // This also reflects undo/redo and edits made from other panels.
  useEffect(() => {
    const entityId = inspectorPin?.entity.id;
    if (!entityId || !snapshot?.project.path) return;
    let active = true;
    void invoke('studio.inspect', {entityId}).then(inspector => {
      if (active) setInspectorPin(current => current?.entity.id === entityId
        ? {...current, inspector} : current);
    }).catch(() => {
      // The pinned object may have been removed by undo or another editor.
      if (active) setInspectorPin(current => current?.entity.id === entityId ? null : current);
    });
    return () => { active = false; };
  }, [inspectorPin?.entity.id, snapshot]);

  // Pins are project-local; never retain a target after switching projects.
  useEffect(() => { setInspectorPin(null); }, [snapshot?.project.path]);
  const rows = useMemo(() => hierarchyRows(snapshot?.scene.entities ?? []), [snapshot]);
  const selected = inspectorPin?.entity ??
    snapshot?.scene.entities.find(entity => entity.id === snapshot.selectedId);
  const inspector = inspectorPin ? inspectorPin.inspector : snapshot?.inspector ?? null;
  useEffect(()=>setProjectRecord(null),[snapshot?.project.path]);
  useEffect(()=>setInspectorRecord(null),[snapshot?.graphDocument?.epoch]);
  const toggleInspectorPin = () => setInspectorPin(current => current ? null :
    selected ? {entity: {...selected}, inspector: snapshot?.inspector ? structuredClone(snapshot.inspector) : null} : null);
  const renderPanel = (panel: StudioPanel) => <PanelErrorBoundary key={panel} name={STUDIO_PANEL_TITLES[panel]}>{renderStudioPanel(panel, {
    snapshot, busy, connected, search, setSearch, rows, selected,
    inspector, projectRecord, inspectorRecord, inspectorPinned: !!inspectorPin, toggleInspectorPin,
    select, selectIds, hoverId, changeProperty, openProject, updateSnapshot: value => {
      setInspectorPin(null); // create/delete/duplicate or map replacement invalidates positional pins
      setSnapshot(value);
    }, setBusy, commitSnapshot: setSnapshot, showPanel: panel => showPanel(panel), reportError: setError,
    graphRoute: key=>({request:graphRequests[key]?.project===snapshot?.project.path?graphRequests[key]:undefined,
      consume:()=>setGraphRequests(current=>current[key]===graphRequests[key]?{...current,[key]:undefined}:current)}),
    natureRoute:natureRequest&&natureRequest.epoch===snapshot?.graphDocument?.epoch?{request:natureRequest,
      consume:()=>setNatureRequest(current=>current===natureRequest?undefined:current)}:undefined,
    animationRoute: {request:animationRequest?.project===snapshot?.project.path?animationRequest:undefined,
      consume:()=>setAnimationRequest(current=>current===animationRequest?undefined:current)},
    scriptLocation: scriptLocation?.project === snapshot?.project.path ? scriptLocation : null,
    openScript: (path,line) => { setScriptLocation({project:snapshot?.project.path ?? '',path,line}); showPanel('scripts'); },
    consumeScriptLocation: () => setScriptLocation(null),
    liveSelection: game?.epoch && game.selectedLiveRef ? {epoch:game.epoch,ref:game.selectedLiveRef,refs:game.selectedLiveRefs,names:game.selectedLiveNames} : null,
    onLiveSelection: setGame, scriptErrors: game?.scriptErrors, playing: !!game?.active
  })}{panel==='inspector'&&!FLOAT&&!inspectorPin&&!game?.active&&<div className="asset-inspector-slot" ref={setAssetHost}/>}</PanelErrorBoundary>;

  const project = connected && !!snapshot?.project.path;
  const selectedEntity = snapshot?.selectedId ?? null;
  const selection = (snapshot?.selectedIds?.length ? snapshot.selectedIds : selectedEntity ? [selectedEntity] : [])
    .filter(id => id.startsWith('entity:'));
  const entityAction = (method: 'studio.entityDuplicate' | 'studio.entityDelete') => {
    if (!selection.length || busy) return;
    setBusy(true);
    void invoke(method === 'studio.entityDelete' ? 'studio.entitiesDelete' : 'studio.entitiesDuplicate', { entityIds: selection })
      .then(next => { setInspectorPin(null); setSnapshot(next); setError(''); })
      .catch(e => setError(e instanceof Error ? e.message : String(e))).finally(() => setBusy(false));
  };
  useEffect(() => {
    const run = (event: Event) => entityAction((event as CustomEvent<string>).detail === 'delete' ? 'studio.entityDelete' : 'studio.entityDuplicate');
    window.addEventListener('studio:entity-action', run);
    return () => window.removeEventListener('studio:entity-action', run);
  });
  // Floating windows: remembered by the main window, reopened on launch; a panel
  // shown by a floating window is never also in the main dock (any workspace).
  useEffect(() => { if (!FLOAT) saveFloating(floating); }, [floating]);
  useEffect(() => {
    if (FLOAT) return;
    const docked = floatingPanels(floating).filter(panel => panelStack(dock, panel) !== null);
    if (docked.length) setDock(t => docked.reduce((tree, panel) => closeTab(tree, panel), t));
  }, [dock, floating]);
  // A floating window saves its own dock, reports its panels and names itself.
  useEffect(() => {
    if (!FLOAT || !connected) return;
    saveFloatTree(FLOAT.key, dock);
    const panels = treePanels(dock);
    broadcast('ui.floatPanels', { window: FLOAT.key, panels });
    if (!panels.length) { void invoke('studio.windowClose', { window: FLOAT.key }).catch(console.warn); return; }
    const active = dockStacks(dock).map(stack => stack.active).filter((panel): panel is StudioPanel => !!panel);
    void invoke('studio.windowTitle', { title: active.map(panel => STUDIO_PANEL_TITLES[panel]).join(' · ').slice(0, 64) })
      .catch(console.warn);
  }, [dock, connected]);
  /** Main window: show `panel` in its own dock, taking it from any floating window. */
  const dockHere = (panel: StudioPanel) => {
    setFloating(list => releasePanel(list, panel));
    setDock(t => reopenTab(t, panel, STUDIO_PANEL_HOME[panel]));
    announceTaken(panel);
  };
  const adopt = (panel: StudioPanel) => {
    if (!FLOAT) setFloating(list => releasePanel(list, panel));
    announceTaken(panel);
  };
  useEffect(() => {
    if (FLOAT || !connected) return;
    for (const item of readFloating()) {
      const restore = () => {
        setFloating(list => removeFloatWindow(list, item.key));
        setDock(t => item.panels.reduce((tree, panel) => reopenTab(tree, panel, STUDIO_PANEL_HOME[panel]), t));
      };
      void invoke('studio.windowOpen', { window: item.key, panels: item.panels,
        title: item.panels.map(panel => STUDIO_PANEL_TITLES[panel]).join(' · ').slice(0, 64),
        x: item.x, y: item.y, width: item.width, height: item.height })
        .then(result => { if (!result.opened) restore(); }).catch(restore);
    }
    // once per launch
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [connected]);
  useEffect(() => { // a closed floating window gives its panels back to the main dock
    const run = (event: Event) => {
      const key = String((event as CustomEvent<unknown>).detail);
      const panels = floating.find(item => item.key === key)?.panels ?? [];
      setFloating(list => removeFloatWindow(list, key));
      setDock(t => panels.reduce((tree, panel) => reopenTab(tree, panel, STUDIO_PANEL_HOME[panel]), t));
      forgetFloatTree(key);
    };
    const dockPanel = (event: Event) => { const panel = (event as CustomEvent<unknown>).detail; if (knownPanel(panel)) dockHere(panel); };
    window.addEventListener('studio:float-closed', run);
    window.addEventListener('studio:dock-panel', dockPanel);
    return () => { window.removeEventListener('studio:float-closed', run); window.removeEventListener('studio:dock-panel', dockPanel); };
  });
  const floatOut = (panel: StudioPanel, ifOutside: boolean) => {
    if (!connected) return;
    const key = newFloatKey();
    void invoke('studio.windowOpen', { window: key, panels: [panel], title: STUDIO_PANEL_TITLES[panel], ifOutside }).then(result => {
      if (!result.opened) return;
      if (!FLOAT) setFloating(list => setFloatPanels(list, key, [panel]));
      setDock(t => closeTab(t, panel));
    }).catch(e => setError(e instanceof Error ? e.message : String(e)));
  };
  const showMaps=()=>{
    showPanel('project');
    // New panels open on Maps. Existing panels retain the unsaved draft guard.
    window.dispatchEvent(new Event('studio:project-maps'));
  };
  const showPanel = (panel: StudioPanel) => {
    if (FLOAT) {
      if (panelStack(dock, panel) !== null) setDock(t => reopenTab(t, panel));
      else broadcast('ui.showPanel', { panel }); // the main window owns everything else
      return;
    }
    if(panel==='assets'&&shelf.bottom&&shelf.mode==='closed')shelf.setMode('temporary');
    const owner = floatOwner(floating, panel);
    if (owner) { // bring its window forward instead of docking a copy
      void invoke('studio.windowOpen', { window: owner }).catch(console.warn);
      broadcast('ui.activatePanel', { panel });
      return;
    }
    setDock(t => reopenTab(t, panel, STUDIO_PANEL_HOME[panel]));
  };
  useEffect(() => {
    const run = (event: Event) => { const panel = (event as CustomEvent<unknown>).detail; if (knownPanel(panel)) { setTourOpen(false); showPanel(panel); } };
    window.addEventListener('studio:show-panel', run);
    return () => window.removeEventListener('studio:show-panel', run);
  });
  // MCP editor_ui: the window that holds the panel opens it, applies view/dropdown choices and reports back.
  const uiOwner = useRef({ dock, floating, showPanel });
  uiOwner.current = { dock, floating, showPanel };
  useEffect(() => onNativeEvent((event, payload) => {
    if (event !== 'ui.automation') return;
    const req = parseUiAutomation(payload);
    if (!req) return;
    const showOwned = (panel: string): boolean => {
      const { dock: tree, floating: floats, showPanel: show } = uiOwner.current;
      if (!knownPanel(panel)) return !FLOAT; // the main window reports an unknown panel
      if (FLOAT) {
        if (panelStack(tree, panel) === null) return false;
        setDock(t => reopenTab(t, panel));
        return true;
      }
      if (floatOwner(floats, panel)) { broadcast('ui.activatePanel', { panel }); return false; }
      setTourOpen(false);
      show(panel);
      return true;
    };
    if (!req.panel && FLOAT) return;
    if (req.panel && !knownPanel(req.panel) && !FLOAT) {
      void invoke('studio.uiAutomation', { request: req.request, ok: false, error: 'Unknown panel ' + req.panel + ' (see editor_windows)',
        window: WINDOW_KEY, panel: req.panel, applied: [], controls: [] }).catch(console.warn);
      return;
    }
    void runUiAutomation(req, { window: WINDOW_KEY, showPanel: showOwned }).then(report => {
      if (report) return invoke('studio.uiAutomation', report);
    }).catch(console.warn);
  }), []);
  useEffect(() => onNativeEvent((event, payload) => {
    if (event === 'ui.closePanel' && FLOAT) {
      const panel = field(payload, 'panel');
      if (knownPanel(panel)) setDock(tree => panelStack(tree, panel) !== null ? closeTab(tree, panel) : tree);
      return;
    }
    if (FLOAT || event !== 'layout.command') return;
    if (field(payload, 'resetLayout') === true) {
      setDock(workspaceDockTree(workspace));
      return;
    }
    const next = WORKSPACES.find(id => id === field(payload, 'workspace'));
    if (next) { switchWorkspace(next); return; }
    const panel = field(payload, 'id');
    if (!knownPanel(panel)) return;
    if (field(payload, 'open') !== false) showPanelEvent(panel);
    else if (floatOwner(floating, panel)) broadcast('ui.closePanel', { panel });
    else setDock(tree => panelStack(tree, panel) !== null ? closeTab(tree, panel) : tree);
  }), [workspace, switchWorkspace, floating]);
  const menus: StudioMenu[] = localizeMenus(applyMenuContributions([
    { id: 'file', label: 'File', items: () => [
      { id: 'hub', label: 'Project Hub…', disabled: !connected || busy, onSelect: () => setHubOpen(true) },
      { id: 'open', label: 'Open Project…', shortcut: menuShortcut('O'), disabled: !connected || busy, onSelect: () => void openProject() },
      ...(migrationLifetime && !FLOAT ? [{ id: 'migrate', label: 'Migrate Project…', disabled: !connected || busy,
        onSelect: () => setMigrationDismissed('') }] : []),
      { id: 'maps', label: 'New / Open Map…', separator: true, disabled: !project, onSelect: showMaps },
      { id: 'save', label: 'Save', shortcut: menuShortcut('S'), disabled: !project || busy || !snapshot?.project.dirty,
        onSelect: () => void historyAction('studio.save') },
      { id: 'saveas', label: 'Save As…', shortcut: menuShortcut('S', true), disabled: !project || busy,
        onSelect: () => { setBusy(true); void invoke('studio.saveAs', {}).then(next => { if (next && 'project' in next) setSnapshot(next); })
          .catch(e => setError(e instanceof Error ? e.message : String(e))).finally(() => setBusy(false)); } },
    ] },
    { id: 'edit', label: 'Edit', items: () => [
      { id: 'undo', label: 'Undo', shortcut: menuShortcut('Z'), disabled: busy || !snapshot?.history.canUndo, onSelect: () => void historyAction('studio.undo') },
      { id: 'redo', label: 'Redo', shortcut: menuShortcut('Z', true), disabled: busy || !snapshot?.history.canRedo, onSelect: () => void historyAction('studio.redo') },
      { id: 'dup', label: selection.length > 1 ? 'Duplicate ' + selection.length + ' Objects' : 'Duplicate', shortcut: menuShortcut('D'), separator: true, disabled: busy || !selection.length,
        onSelect: () => entityAction('studio.entityDuplicate') },
      { id: 'del', label: selection.length > 1 ? 'Delete ' + selection.length + ' Objects' : 'Delete', shortcut: '⌫', danger: true, disabled: busy || !selection.length,
        onSelect: () => entityAction('studio.entityDelete') },
      { id: 'frame', label: 'Frame Selected', shortcut: 'F', disabled: !selectedEntity || !connected,
        onSelect: () => void invoke('studio.viewportInput', { kind: 'focus' }).catch(console.warn) },
      { id: 'frameAll', label: 'Frame All', shortcut: keyLabels('⇧F'), disabled: !connected || !project,
        onSelect: () => void invoke('studio.viewportInput', { kind: 'frameAll' }).catch(console.warn) },
      { id: 'align', label: 'Align', caption: true, separator: true, onSelect: () => {} },
      ...([['minX', 'Align Left (min X)', 2], ['centerX', 'Align Centre X', 2], ['maxX', 'Align Right (max X)', 2],
           ['minZ', 'Align Back (min Z)', 2], ['centerZ', 'Align Centre Z', 2], ['maxZ', 'Align Front (max Z)', 2],
           ['distributeX', 'Distribute Along X', 3], ['distributeZ', 'Distribute Along Z', 3], ['ground', 'Drop to Ground', 1]] as const)
        .map(([mode, label, min]) => ({ id: 'align-' + mode, label, disabled: busy || selection.length < min,
          onSelect: () => void invoke('studio.entitiesAlign', { entityIds: selection, mode })
            .then(next => { setInspectorPin(null); setSnapshot(next); setError(''); })
            .catch(e => setError(e instanceof Error ? e.message : String(e))) })),
      { id: 'prefs', label: 'Preferences…', separator: true, onSelect: () => setSettingsOpen(true) },
    ] },
    { id: 'window', label: 'Window', items: () => {
      const isOpen = (panel: StudioPanel) => panelStack(dock, panel) !== null || !!floatOwner(floating, panel);
      const available=new Set(availableStudioPanels());
      const entry=(panel:StudioPanel)=>({id:'panel-'+panel,label:STUDIO_PANEL_TITLES[panel],
        checked:isOpen(panel)&&!(panel==='assets'&&shelf.enabled&&shelf.mode==='closed'),onSelect:()=>showPanel(panel)});
      return [
      { id: 'find-window', label: 'Find Window…', onSelect: () => setPalette('/ ') },
      ...(['hierarchy','inspector','assets','console','agent'] as const).map(entry),
      { id:'maps', label:'Maps', onSelect:showMaps },
      ...windowPanelGroups().map(group=>({id:'group-'+group.id,label:group.title,separator:group.id==='scene',
        onSelect:()=>{},children:group.panels.filter(id=>available.has(id)).map(entry)})).filter(item=>item.children.length),
      { id: 'panel-plugin_manager', label: STUDIO_PANEL_TITLES.plugin_manager, onSelect: () => showPanel('plugin_manager') },
      // Every window of every installed plugin, open or not: installing a plugin is how it reaches this menu.
      ...(pluginPanels().length ? [{ id: 'plugins-caption', label: 'Plugins', caption: true, separator: true, onSelect: () => {} },
        ...pluginPanels().map(panel => {
          const info = pluginWindows?.find(w => w.panel === panel);
          return { id: 'panel-' + panel, label: STUDIO_PANEL_TITLES[panel], checked: isOpen(panel),
            disabled: !!info && !info.ready, onSelect: () => showPanel(panel) };
        })] : []),
      { id: 'appearance', label: 'Appearance', onSelect: () => {}, children: [
        ...modes.map(mode => ({id: mode, label: mode === 'graphite' ? 'Graphite' : mode === 'light' ? 'Light theme' : 'Dark theme',
          checked: appearance.mode === mode, onSelect: () => changeAppearance({mode})})),
        ...accents.map((accent, i) => ({id: accent, label: accent[0].toUpperCase() + accent.slice(1) + ' accent',
          separator: i === 0, checked: appearance.accent === accent, onSelect: () => changeAppearance({accent})})),
      ] },
      { id: 'ws', label: 'Workspaces', separator: true, onSelect: () => {}, children:
        WORKSPACES.map(id => ({ id: 'ws-' + id, label: WORKSPACE_INFO[id].title, shortcut: menuShortcut(WORKSPACE_INFO[id].key),
          checked: workspace === id, onSelect: () => switchWorkspace(id) })) },
      { id: 'reset', label: 'Reset ' + WORKSPACE_INFO[workspace].title + ' Layout', onSelect: () => setDock(workspaceDockTree(workspace)) },
      ...(!FLOAT && floating.length ? [{ id: 'dock-floating', label: 'Dock All Floating Windows (' + floating.length + ')',
        onSelect: () => { for (const item of floating) void invoke('studio.windowClose', { window: item.key }).catch(console.warn); } }] : []),
      { id: 'palette', label: 'Command Palette…', shortcut: menuShortcut('K'), onSelect: () => setPalette('') },
      { id: 'tour', label: 'Welcome Tour…', onSelect: () => setTourOpen(true) },
      { id: 'language', label: 'Language', separator: true, onSelect: () => {}, children:
        STUDIO_LOCALES.map(({ id, label }) => ({ id: 'lang-' + id, label, checked: locale === id, onSelect: () => saveLocale(id) })) },
    ]; } },
  ]), locale);

  useEffect(() => {
    if (palette === null || !project) return;
    let live = true;
    void invoke('studio.assets', {}).then(list => { if (live) setPaletteAssets(list.files); }).catch(() => {});
    return () => { live = false; };
  }, [palette === null, project]);
  const paletteEntries = useMemo<CommandEntry[]>(() => {
    const out: CommandEntry[] = [];
    for (const menu of menus) for (const item of menu.items()) {
      if (item.children || item.caption || item.id.startsWith('legacy-') || item.id.startsWith('panel-') || item.id.startsWith('ws-') || item.id === 'palette') continue;
      out.push({ id: 'menu:' + menu.id + ':' + item.id, kind: 'command', title: item.label, hint: menu.label,
        shortcut: item.shortcut, disabled: item.disabled, destructive: item.danger, run: item.onSelect });
    }
    out.push({ id: 'cmd:refresh', kind: 'command', title: 'Refresh from engine', hint: 'Re-read the native document', run: () => void refresh() });
    out.push({ id: 'cmd:console', kind: 'command', title: 'Show Console', run: () => showPanel('console') });
    for (const id of WORKSPACES) out.push({ id: 'ws:' + id, kind: 'workspace', title: WORKSPACE_INFO[id].title + ' workspace',
      hint: WORKSPACE_INFO[id].purpose, shortcut: menuShortcut(WORKSPACE_INFO[id].key), run: () => switchWorkspace(id) });
    // Same order as the Window menu (by title): an empty palette query keeps entry order for ties.
    for (const panel of [...availableStudioPanels(), ...pluginPanels()].sort((x, y) => STUDIO_PANEL_TITLES[x].localeCompare(STUDIO_PANEL_TITLES[y]))) out.push({ id: 'panel:' + panel, kind: 'window', title: STUDIO_PANEL_TITLES[panel],
      hint: floatOwner(floating, panel) ? 'Floating window · focus' : panelStack(dock, panel) ? 'Open · focus' : 'Open in ' + WORKSPACE_INFO[workspace].title, run: () => showPanel(panel) });
    if (connected) for (const stack of dockStacks(dock)) if (stack.active) {
      const panel = stack.active;
      out.push({ id: 'float:' + panel, kind: 'window', title: 'Open ' + STUDIO_PANEL_TITLES[panel] + ' in New Window',
        hint: 'Undock into its own window (second monitor)', run: () => floatOut(panel, false) });
    }
    for (const entity of snapshot?.scene.entities ?? []) out.push({ id: 'entity:' + entity.id, kind: 'entity', title: entity.name,
      hint: entity.kind + ' · select and frame (F)', run: () => { void select(entity.id).then(() => invoke('studio.viewportInput', { kind: 'focus' })).catch(console.warn); } });
    for (const asset of paletteAssets) out.push({ id: 'asset:' + asset.path, kind: 'asset', title: asset.path.split('/').pop() ?? asset.path,
      hint: asset.path, keywords: asset.path, run: () => {
        revealProjectAsset(snapshot?.project.path ?? '', asset.path);
        showPanel('assets');
      } });
    return out;
    // menus are rebuilt each render from the same state listed here
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [snapshot, paletteAssets, dock, floating, workspace, busy, connected, switchWorkspace, locale, pluginWindows, contributions, panelGate]);

  const [projectMenuStatus,setProjectMenuStatus]=useState('');
  const projectMenu=useLuaMenu(setSnapshot,showPanel,setProjectMenuStatus,setError);
  const openProjectMenu=(event:React.MouseEvent)=>{
    if (!project || event.defaultPrevented || !(event.target instanceof Element)) return;
    if (event.target.closest('input,textarea,select,[contenteditable="true"],[role=menu],canvas')) return;
    const panel=event.target.closest<HTMLElement>('[role=tabpanel][data-panel]')?.dataset.panel;
    if (panel && Object.hasOwn(STUDIO_PANEL_TITLES,panel) && panel!=='scene' && panel!=='hierarchy') void projectMenu.open(event,extensionWindowFor(panel as StudioPanel),'');
  };
  const projectMenuFeedback=<>{projectMenu.popup}{projectMenuStatus && <div className="demo-banner" role="status">
    {projectMenuStatus} <button type="button" aria-label="Dismiss status" onClick={()=>setProjectMenuStatus('')}>×</button>
  </div>}</>;

  // Floating window: its own small dock, no header, menus or workspaces.
  if (FLOAT) return <div onContextMenu={openProjectMenu} className={'studio compact-shell floating-shell'+(connected?' compact-shell--native':'')}>
    {projectMenuFeedback}
    {error && <div role="alert" className="error-banner">{error}
      <button onClick={() => setError('')} aria-label="Dismiss">×</button></div>}
    <NestedDockWorkspace compact tree={dock} setTree={setDock} renderPanel={renderPanel}
      onFloat={connected ? floatOut : undefined} onAdopt={adopt}
      onDockBack={panel => broadcast('ui.dockPanel', { panel })}/>
    {palette !== null && <CommandPalette entries={paletteEntries} initial={palette} onClose={() => setPalette(null)}/>}
  </div>;

  return <div onContextMenu={openProjectMenu} className={'studio compact-shell'+(windowsHost?' compact-shell--windows':connected?' compact-shell--native':'')+(game?.active?' is-playing':'')}>
    <header className="titlebar"
      onMouseDown={event => {
        // Empty title-bar areas move the native window. The outer pixels resize it instead.
        const target = event.target instanceof Element ? event.target : (event.target as Node).parentElement;
        if (event.button !== 0 || !target || target.closest('button,input,select,textarea,a,[role=button],[role=menu]')) return;
        if (windowsHost && (event.clientY <= 8 || event.clientX <= 8 || event.clientX >= window.innerWidth - 8)) return;
        if (event.detail === 2) nativeWindowAction('studio.windowZoom');
        else nativeWindowAction('studio.windowDrag');
      }}>
      <div className="titlebar__side titlebar__side--left">
      <div className="wordmark"><img className="engine-mark" src={engineLogo} alt=""/>
        <strong>AIVERSE</strong></div>
      <StudioMenuBar menus={menus}/>
      <button className="project-breadcrumb tool-button" onClick={() => void openProject()}
        disabled={!connected || busy} title={snapshot?.project.dirty ? 'Open project · unsaved changes' : 'Open project'}>
        <b>{snapshot?.project.name ?? 'Loading…'}</b>{snapshot?.project.dirty && <span className="dirty-dot active" aria-label="Unsaved changes"/>}<ChevronDown size={13}/>
      </button>
      <div className="header-drag-space"/>
      </div>
      <HeaderGameControls enabled={connected && !!snapshot?.project.path} state={game} setState={setGame}
        onPlay={()=>showPanel('game')} onError={setError}/>
      <div className="titlebar__side titlebar__side--right">
      <div className="header-drag-space"/>
      <WorkspaceTabs value={workspace} onChange={switchWorkspace}/>
      <button type="button" className="command-search-button" onClick={() => setPalette('')} aria-label={'Search or run a command (' + menuShortcut('K') + ')'}>
        <Search size={13}/><span>{tr(locale, 'Search or run…')}</span><kbd>{menuShortcut('K')}</kbd>
      </button>
      <SceneLoadingStrip state={loading}/>
      <div className="title-actions">
        <LayoutMenu workspace={workspace} dock={dock} onApply={setDock} onError={setError}/>
        <button ref={settingsToggleRef} className="icon-button" aria-label="Editor settings" title="Editor settings"
          aria-expanded={settingsOpen} onClick={() => setSettingsOpen(v => !v)}><Settings2 size={17}/></button>
      {windowsHost && <div className="window-controls">
        <button type="button" aria-label="Minimize" onClick={() => nativeWindowAction('studio.windowMinimize')}>–</button>
        <button type="button" aria-label="Maximize" onClick={() => nativeWindowAction('studio.windowZoom')}>□</button>
        <button type="button" className="is-close" aria-label="Close" onClick={() => nativeWindowAction('studio.windowClose')}>×</button>
      </div>}
      </div>
      </div>
    </header>
    {settingsOpen && <section ref={settingsRef} className="studio-editor-settings" aria-label="Editor settings">
      <strong>{tr(locale, 'Editor settings')}</strong>
      <label>{tr(locale, 'Language')}
        <select value={locale} onChange={e => saveLocale(e.target.value as StudioLocale)}>
          {STUDIO_LOCALES.map(({ id, label }) => <option key={id} value={id}>{label}</option>)}
        </select>
      </label>
      <label>{tr(locale, 'UI scale')} <output>{Math.round(uiScale * 100)}%</output>
        <input type="range" min="75" max="200" step="5" value={Math.round(uiScale * 100)}
          onChange={e => setUiScale(Number(e.target.value) / 100)}/>
      </label>
      <button type="button" onClick={() => setUiScale(1)}>{tr(locale, 'Reset scale to 100%')}</button>
    </section>}
    {!connected && <div className="demo-banner"><span>Preview mode:</span> interface and edits
      are demonstrated locally. Native C++ Workspace and GPU renderer are not connected yet.</div>}
    {projectMenuFeedback}
    {error && <div role="alert" className="error-banner">{error}
      <button onClick={() => setError('')} aria-label="Dismiss">×</button></div>}
    <ReferenceProvider project={projectPath}>
    <AssetShelf.Provider value={shelf.bottom?{mode:shelf.mode,setMode:shelf.setMode,
      inspector:shelf.enabled&&shelf.mode!=='closed'?assetHost:null,entityId:snapshot?.selectedId??null}:null}>
    <NestedDockWorkspace tree={dock} setTree={setDock} renderPanel={renderPanel}
      onFloat={connected ? floatOut : undefined} onAdopt={adopt}
      onMoved={(previous,next)=>setDockUndo({previous,next})}/>
    </AssetShelf.Provider>
    </ReferenceProvider>
    {FLOAT ? <ProjectLoadingDialog state={loading} onClose={clearLoading}/> : <ProjectSplash state={loading} onClose={clearLoading} onHub={() => setHubOpen(true)}/>}
    {dockHover && <div className="dock-drop-hint" data-native-overlay role="status">Release to dock the window's tabs here</div>}
    {!FLOAT && connected && snapshot && migrationLifetime && migrationDismissed !== migrationLifetime &&
      !tourOpen && !hubOpen && !loading && <ProjectMigration key={migrationLifetime} name={snapshot.project.name}
        project={projectPath} lifetime={migrationLifetime} blocked={busy || snapshot.project.dirty || !!game?.active}
        onClose={() => setMigrationDismissed(migrationLifetime)}
        onOpened={next => { setInspectorPin(null); setSnapshot(next); setError(''); }}/>}
    {tourOpen && !FLOAT && <WelcomeTour onClose={() => setTourOpen(false)}/>}
    {hubOpen && !FLOAT && <StudioDialog className="hub-modal" label="Project hub" onDismiss={() => setHubOpen(false)}>
      <ProjectHub onOpened={(next, openAgent, warning) => { setHubOpen(false); setInspectorPin(null); setSnapshot(next); if (openAgent) showPanel('agent'); if (warning) setError(warning); }} openOther={() => { setHubOpen(false); void openProject(); }}/></StudioDialog>}
    <StudioStatusBar undoMove={dockUndo?.next===dock?()=>{
      setDock(current=>current===dockUndo.next?dockUndo.previous:current);
      setDockUndo(null);
    }:undefined} onMaps={showMaps} mapsLabel={tr(locale,'Maps')} snapshot={snapshot} connected={connected} game={game} action={sceneAction || sceneLoadingText(loading)}
      onOpenConsole={() => { showPanel('console');
        window.setTimeout(() => window.dispatchEvent(new CustomEvent('studio:console-filter', { detail: 'error' })), 0); }}
      onOpenBuild={() => showPanel('build')}/>
    {palette !== null && <CommandPalette entries={paletteEntries} initial={palette} onClose={() => setPalette(null)}/>}
  </div>;
}
