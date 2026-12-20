import { useEffect, useRef, useState } from 'react';
import { dockDragActive, watchDockDrag, watchOverlays, viewportRectChanged, forgetViewportRect, visibleViewport } from '../nativeOverlay';
import { ExternalLink, Menu, RotateCcw } from 'lucide-react';
import { invoke, onNativeEvent } from '../bridge';
import type { StudioGameState, StudioGameDevice, StudioGameDeviceOption, StudioPlayReview, StudioMarkupScope } from '../types';
import GameMarkup from './GameMarkup';
import type { StudioPanelContext } from './StudioPanelRenderer';
import { StudioPanel, StudioButton, StudioAlert, StudioEmptyState, StudioBadge, StudioCheckbox } from '../ui';
import GameSpeedSlider from './GameSpeedSlider';
import GameRoleLaunch from './GameRoleLaunch';
import GameDevicePicker from './GameDevicePicker';
import './GamePanel.css';
import { PlaceGroup } from './PlaceGroup';
import { ActorNetworkPlay } from './ActorNetworkPlay';
import { gameViewportSize } from './gameViewport';

export default function GamePanel({snapshot,connected,busy,setBusy,showPanel}:StudioPanelContext) {
  const [state,setState]=useState<StudioGameState|null>(null);
  const [error,setError]=useState('');
  const [reviewOpen,setReviewOpen]=useState(false),[review,setReview]=useState<StudioPlayReview|null>(null);
  const [positions,setPositions]=useState(true),[amounts,setAmounts]=useState(true),[removeDead,setRemoveDead]=useState(false);
  const [kept,setKept]=useState('');
  const actorSession=!!snapshot?.project.actorSession;
  const [actorSpawn,setActorSpawn]=useState(false);
  const hasReviewSelection=actorSession?actorSpawn:(positions||amounts||removeDead);
  const projectPath=snapshot?.project.path??'';
  const [markupScope,setMarkupScope]=useState<StudioMarkupScope|null>(null);
  const [markupReady,setMarkupReady]=useState(false);
  const markupRef=useRef<StudioMarkupScope|null>(null), markupGeneration=useRef(0);
  useEffect(()=>{
    setMarkupScope(null);setMarkupReady(false);
    return ()=>{
      ++markupGeneration.current;
      const current=markupRef.current;markupRef.current=null;
      if(current)void invoke('studio.gameMarkup',{...current,action:'close'}).catch(()=>{});
    };
  },[projectPath,state?.epoch,connected]);
  const forgetMarkup=(scope:StudioMarkupScope)=>{
    if(markupRef.current!==scope)return;
    markupRef.current=null;setMarkupScope(null);setMarkupReady(false);
  };
  const startMarkup=async()=>{
    if(busy||markupRef.current||!state?.epoch||!state.inMatch||!state.canControl||!projectPath)return;
    const generation=markupGeneration.current;
    const scope={expectedProject:projectPath,expectedEpoch:state.epoch};
    setBusy(true);setError('');setReviewOpen(false);setReview(null);
    try{
      const result=await invoke('studio.gameMarkup',{...scope,action:'start'});
      if(!result.active||!result.lease)throw Error(result.error||'MARKUP start refused');
      const owned={...scope,lease:result.lease};
      if(generation!==markupGeneration.current){void invoke('studio.gameMarkup',{...owned,action:'close'}).catch(()=>{});return;}
      markupRef.current=owned;setMarkupScope(owned);
    }catch(e){if(generation===markupGeneration.current)setError(String(e));}
    finally{setBusy(false);}
  };
  const closeMarkup=async()=>{
    const owned=markupRef.current;if(!owned||busy)return;
    setBusy(true);setError('');
    try{const result=await invoke('studio.gameMarkup',{...owned,action:'close'});
      if(result.active)throw Error(result.error||'MARKUP remains active');
      forgetMarkup(owned);
    }catch(e){setError(String(e));}finally{setBusy(false);}
  };
  useEffect(()=>{setReview(null);setReviewOpen(false);setActorSpawn(false);setKept('');},[projectPath,state?.epoch]);
  const [devices,setDevices]=useState<StudioGameDeviceOption[]>([]);
  const [areaSize,setAreaSize]=useState({width:0,height:0});
  const area=useRef<HTMLDivElement>(null);
  const surface=useRef<HTMLDivElement>(null);
  useEffect(()=>{
    let live=true;
    if(connected)void invoke('studio.gameDevices',{}).then(v=>{if(live)setDevices(v);}).catch(e=>{if(live)setError(String(e));});
    return ()=>{live=false;};
  },[connected]);
  useEffect(()=>{
    if(!area.current)return;
    const observer=new ResizeObserver(entries=>{
      const b=entries[0].contentRect;setAreaSize({width:b.width,height:b.height});
    });observer.observe(area.current);return ()=>observer.disconnect();
  },[]);
  useEffect(()=>onNativeEvent((event,payload)=>{
    if(event==='standalonePlay.error')setError((payload as {message:string}).message);
  }),[]);
  async function launchStandalone() {
    if(busy || !projectPath)return;
    setBusy(true);setError('');
    try { await invoke('studio.standalonePlay',{project:projectPath}); }
    catch(e){setError(e instanceof Error?e.message:String(e));}
    finally{setBusy(false);}
  }
  const device=state?.device;
  const insets=device?.width ? device.chrome?.insets : undefined;
  // A device preview is drawn as the device (legacy Game window): a bezel around the screen; the native
  // view draws the rounded screen corners, the camera cut-out and the safe area over the game.
  const framed=!!device?.width;
  const bezel=framed?(device?.touch?14:6):0;
  const fitted=gameViewportSize(areaSize.width-(framed?2*bezel+8:0),areaSize.height-(framed?2*bezel+8:0),device?.width||0,device?.height||0);
  const screenScale=framed&&device?.width?fitted.width/device.width:0;
  const surfaceStyle=framed?{...fitted,borderRadius:(device?.chrome?.corner??0)*screenScale,
    boxShadow:`0 0 0 ${bezel}px #0c0c0e, 0 0 0 ${bezel+1}px #ffffff1f, 0 12px 32px ${bezel}px #0009`}:fitted;
  const loaded=connected && !!snapshot?.project.path;
  useEffect(()=>{
    let live=true,inFlight=false;
    const refresh=async()=>{
      if(!connected || inFlight)return;
      inFlight=true;
      try {const value=await invoke('studio.gameState',{});if(live)setState(value);}
      catch(e){if(live)setError(String(e));}
      finally{inFlight=false;}
    };
    void refresh();const timer=window.setInterval(()=>void refresh(),300);
    return ()=>{live=false;window.clearInterval(timer);};
  },[connected]);
  useEffect(()=>{
    if(!connected || !surface.current)return;
    const host=surface.current;let frame=0;
    const update=()=>{
      cancelAnimationFrame(frame);
      frame=requestAnimationFrame(()=>{
        const b=host.getBoundingClientRect();
        const fit=visibleViewport(b);
        const rect={x:fit.x,y:fit.y,width:fit.width,height:fit.height,
          dpr:window.devicePixelRatio||1,visible:!!state?.active && !markupReady && document.visibilityState==='visible' && !dockDragActive() && fit.visible};
        if(!viewportRectChanged('game',rect))return;
        void invoke('studio.viewportRect',{id:'game',...rect}).catch(e=>{forgetViewportRect('game');setError(String(e));});
      });
    };
    const stopOverlays=watchOverlays(update);
    const stopDockDrag=watchDockDrag(update);
    const observer=new ResizeObserver(update);observer.observe(host);
    window.addEventListener('resize',update);window.addEventListener('scroll',update,true);
    document.addEventListener('visibilitychange',update);update();
    return ()=>{
      cancelAnimationFrame(frame);observer.disconnect();stopOverlays();stopDockDrag();
      window.removeEventListener('resize',update);window.removeEventListener('scroll',update,true);
      document.removeEventListener('visibilitychange',update);
      forgetViewportRect('game');
      void invoke('studio.viewportRect',{id:'game',x:0,y:0,width:0,height:0,dpr:1,visible:false}).catch(()=>{});
    };
  },[connected,state?.active,markupReady]);
  const act=async(entry:'map'|'menu'|'stop')=>{
    if(busy)return;setBusy(true);setError('');
    try {setState(entry==='stop'?await invoke('studio.gameStop',{}):await invoke('studio.gameStart',{entry}));}
    catch(e){setError(e instanceof Error?e.message:String(e));}
    finally{setBusy(false);}
  };
  const control=async(command:'pause'|'resume'|'step'|'restart'|{action:'setSpeed';speed:number})=>{
    setReview(null);setReviewOpen(false);
    if(busy)return;setBusy(true);setError('');
    try{setState(await invoke('studio.gameControl',typeof command==='string'?{action:command}:command));}
    catch(e){setError(e instanceof Error?e.message:String(e));}
    finally{setBusy(false);}
  };
  const configure=async(change:Partial<Pick<StudioGameDevice,'id'|'landscape'|'safeArea'>>)=>{
    if(busy)return;setBusy(true);setError('');
    try{setState(await invoke('studio.gameDevice',{id:device?.id||'none',landscape:device?.landscape??true,safeArea:device?.safeArea??true,...change}));}
    catch(e){setError(e instanceof Error?e.message:String(e));}
    finally{setBusy(false);}
  };
  useEffect(()=>{if(!state?.canReviewPlayChanges)setReview(null);},[state?.canReviewPlayChanges]);
  const captureReview=async()=>{
    if(busy||!state?.canReviewPlayChanges||!hasReviewSelection)return;
    setBusy(true);setReview(null);setError('');setKept('');
    try{setReview(await invoke('studio.previewPlayChanges',actorSession
      ? {expectedProject:projectPath,positions:false,amounts:false,removeDead:false,actorSpawn}
      : {expectedProject:projectPath,positions,amounts,removeDead}));}
    catch(e){setError(e instanceof Error?e.message:String(e));}finally{setBusy(false);}
  };
  const applyReview=async()=>{
    if(!review||busy||!state?.canReviewPlayChanges)return;
    const token=review.token;setReview(null);setBusy(true);setError('');
    try{const r=await invoke('studio.keepPlayChanges',{expectedProject:projectPath,token});
      setKept(review.spawn?'Updated the local player spawn. Undo restores its previous position.':'Kept '+r.moved+' positions, '+r.amounts+' amounts, '+r.removed+' removals in one Undo step.');
    }catch(e){setError(e instanceof Error?e.message:String(e));}finally{setBusy(false);}
  };
  return <StudioPanel title="Game" className="studio-game" flush
    actions={<>
      {/* Play / Pause / Step / Stop live in the title bar (⌘P); only what it lacks is here. */}
      {actorSession && <StudioButton onClick={()=>showPanel('actor')}>Actors &amp; Cameras</StudioButton>}
      {!actorSession && <StudioButton disabled={!loaded||busy||!!state?.active} onClick={()=>void act('menu')} title="Start from the project's own menus"><Menu size={14}/>Project menu</StudioButton>}
      {connected&&<PlaceGroup key={projectPath} project={projectPath} disabled={busy||!!markupScope}/>}
      <StudioButton disabled={!loaded||busy} onClick={()=>void launchStandalone()} title="Open the saved project in AiverseGame"><ExternalLink size={14}/>Standalone player</StudioButton>
      {markupScope?<StudioButton variant="primary" disabled={busy} onClick={()=>void closeMarkup()}>Close MARKUP</StudioButton>:
        <StudioButton disabled={!connected||busy||!state?.inMatch||!state.canControl||actorSession||!!state.markupActive} onClick={()=>void startMarkup()}>MARKUP</StudioButton>}
      <StudioButton disabled={!state?.active||busy||!!markupScope} onClick={()=>void control('restart')}><RotateCcw size={14}/>Restart</StudioButton>
      <StudioButton disabled={!state?.active||busy||!!markupScope} onClick={()=>{setReviewOpen(v=>!v);setReview(null);setActorSpawn(false)}}>Review changes</StudioButton>
    </>}
    footer={<>{state?.roleLabel && <StudioBadge>{state.roleLabel}</StudioBadge>}<StudioBadge>{state?.active?(state.loading?`Loading ${Math.round(state.progress*100)}%`:state.inMatch?`${state.paused?'Paused':'Running'} · tick ${state.tick}`:'Project menu'):'Stopped'}</StudioBadge><span>Native game client · click the viewport to focus input</span></>}>
    {(error||state?.error) && <StudioAlert tone="danger">{error||state?.error}</StudioAlert>}
    <div className="studio-game__devices">
      <GameDevicePicker devices={devices} selected={device?.id ?? 'none'} disabled={!connected || busy || !!markupScope}
        onSelect={id => void configure({id})}/>
      <div className="studio-game__orientation" role="group" aria-label="Device orientation">
        {(['Portrait','Landscape'] as const).map(label => {
          const landscape = label === 'Landscape';
          const active = framed && device?.landscape === landscape;
          return <StudioButton key={label} aria-pressed={active} disabled={!framed || busy || !!markupScope}
            variant={active ? 'primary' : 'secondary'} onClick={() => { if (!active) void configure({landscape}); }}>
            {label}
          </StudioButton>;
        })}
      </div>
      <StudioCheckbox label="Safe area" checked={device?.safeArea??true} disabled={!device?.width||busy||!!markupScope} onChange={e=>void configure({safeArea:e.target.checked})}/>
      {!!device?.width && <StudioBadge>{device.width} × {device.height} · {device.touch?'Touch':'Mouse'}</StudioBadge>}
      {insets && Object.values(insets).some(value=>value>0) ?
        <dl className="studio-game__insets" data-enabled={device?.safeArea} aria-label="Device safe area in logical points">
          {(['top','right','bottom','left'] as const).map(edge=><div key={edge}><dt>{edge}</dt><dd>{insets[edge]} pt</dd></div>)}
        </dl> : null}
    </div>
    {state?.simulationSpeed !== undefined && <GameSpeedSlider value={state.simulationSpeed} disabled={busy||!!markupScope}
      onCommit={speed => void control({action:"setSpeed",speed})}/>}
    {state?.runtimeDebugEdited&&<StudioAlert tone="warning">Local debug edits are outside command replay; Stop/Restart discards this runtime session.</StudioAlert>}
    {reviewOpen&&<div className="studio-game__review au-stack">
      <StudioAlert>Pause the local saved-map game. Only an unchanged launch map can receive changes. Stop or Restart does not copy anything automatically.</StudioAlert>
      <div className="studio-game__review-options">
        {actorSession ? <StudioCheckbox label="Use my standing position as the player spawn" checked={actorSpawn}
          disabled={busy} onChange={e=>{setActorSpawn(e.target.checked);setReview(null)}}/> : <>
        <StudioCheckbox label="Positions" checked={positions} disabled={busy} onChange={e=>{setPositions(e.target.checked);setReview(null)}}/>
        <StudioCheckbox label="Resource amounts" checked={amounts} disabled={busy} onChange={e=>{setAmounts(e.target.checked);setReview(null)}}/>
        <StudioCheckbox label="Remove destroyed objects" checked={removeDead} disabled={busy} onChange={e=>{setRemoveDead(e.target.checked);setReview(null)}}/>
        </>}
        <StudioButton disabled={busy||!state?.canReviewPlayChanges||!hasReviewSelection} onClick={()=>void captureReview()}>Preview</StudioButton>
      </div>
      {review&&<>
        <StudioBadge>Tick {review.tick} · {review.moved} moves · {review.amounts} amounts · {review.removed} removals · {review.skipped} skipped</StudioBadge>
        {review.spawn&&<StudioAlert>Player {review.spawn.slot} spawn (X, Y, Z) · {review.spawn.before.join(', ')} → {review.spawn.after.join(', ')}</StudioAlert>}
        {review.removed>0&&<StudioAlert tone="warning">Destroyed map objects will be removed. The authoring edit is undoable.</StudioAlert>}
        <StudioButton variant={review.removed?'danger':'primary'} disabled={busy||!state?.canReviewPlayChanges||!(review.moved+review.amounts+review.removed)} onClick={()=>void applyReview()}>Apply reviewed changes</StudioButton>
      </>}
    </div>}
    {kept&&<StudioAlert>{kept}</StudioAlert>}
    {markupScope&&!markupReady&&<StudioAlert>MARKUP: waiting for the paused native frame.</StudioAlert>}
    {!markupScope&&state?.markupActive&&<StudioAlert tone="warning">Another MARKUP lease is active. Close its panel or allow its 15-second lease to expire.</StudioAlert>}
    <div ref={area} className="studio-game__area studio-game__markup-host">
    <div style={surfaceStyle} ref={surface} className={'studio-game__surface'+(framed?' studio-game__surface--device':'')}
      data-orientation={device?.landscape?'landscape':'portrait'} aria-label="Native Game viewport">
      {!state?.active && loaded && !actorSession && snapshot?.graphDocument
        ? <GameRoleLaunch key={JSON.stringify(snapshot.graphDocument)} scope={snapshot.graphDocument} busy={busy}
            launch={async (seat,scope)=>{
              setBusy(true);setError('');
              try { setState(await invoke('studio.gameStart',{entry:'map',localSeat:seat,scope})); }
              catch(e){setError(e instanceof Error?e.message:String(e));}
              finally{setBusy(false);}
            }}/>
        : !state?.active && loaded && actorSession
        ? <StudioEmptyState title="First-person play" description="Play the saved map in this window. Click the viewport to control your character."
            action={<><StudioButton variant="primary" disabled={busy} onClick={()=>void act('map')}>Play map</StudioButton>
              <ActorNetworkPlay key={projectPath} project={projectPath} hostOnly/></>}/>
        : !state?.active && <StudioEmptyState title={loaded?'Ready to play':'Open a project'}
        description={loaded?'Run the saved map or open the project’s own menus. Stop returns to authoring without copying runtime changes into the map.':'Play uses the native game client and renderer.'}/>}
    </div>
    {markupScope&&<GameMarkup key={markupScope.lease} scope={markupScope} onReady={setMarkupReady}
      onClosed={()=>forgetMarkup(markupScope)} onError={setError} onClose={()=>void closeMarkup()}/>}
    </div>
  </StudioPanel>;
}
