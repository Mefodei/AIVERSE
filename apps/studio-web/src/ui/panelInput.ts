// 2D panel InputFlow transport for Studio Web panels and installed packages.
// The DOM only captures and normalises device samples (buttons, position in
// the element, wheel, key codes). The native host owner (studio.panelInput,
// apps/studio-native/StudioPanelInput.h) resolves Select, Drag, Pan, Zoom,
// Rotate, Delete, Cancel, Undo and Redo through InputFlow with the user's rebindings.
// Never decide actions from physical buttons or keys here.

export type PanelInputSample = {cancel:boolean;buttons?:number;x?:number;y?:number;wheel?:number;seconds?:number;keys?:string[];pressure?:number};
// Keep the panel adapter and the native bridge on the same event contract.
// amount is the zoom delta or, on pen drags, pressure in [0,1].
export type PanelInputEvent = import('../types').StudioPanelInputEvent;
// Voice (InputFlow Stage 67): the panel registers spoken commands; push-to-talk runs the OS recognizer in the native
// host and the transcript returns only as 'voice' events resolved by InputFlow. No audio or text matching here.
export type PanelVoiceCommand = {id:number;name:string;patterns:string[]};
export type PanelVoiceReply = {supported:boolean;phase:'idle'|'starting'|'listening'|'finishing'|'done'|'canceled';
  text?:string;error?:string;matched?:boolean;events:PanelInputEvent[]};
export type PanelVoiceInvoke = (method:'studio.panelInput.voice',params:{panel:string;viewport:string;action:'grammar'|'start'|'poll'|'stop'|'cancel';
  commands?:PanelVoiceCommand[];language?:string})=>Promise<PanelVoiceReply>;
export type PanelInputInvoke = (method:'studio.panelInput',params:{panel:string;viewport:string;widgetSelection?:boolean;samples:PanelInputSample[]})=>
  Promise<{events:PanelInputEvent[];focused?:false;selection?:'replace'|'toggle'|'range'|'extend'}>;
export type PanelInputOptions = {
  panel:string;               // stable owner ID, e.g. the package ID
  viewport:string;            // one InputFlow context per drawing surface
  onEvents:(events:PanelInputEvent[])=>void;
  onError?:(error:unknown)=>void;
  onPending?:(pending:boolean)=>void;
  onCancel?:()=>void;
  /** A slider/divider needs only the latest position between host replies. */
  latestPosition?:boolean;
  gestureOnly?:boolean; // optional pointer-only drawing surface; omit idle hover/wheel samples
};
const MAX_BATCH=64;

export class PanelInput {
  private queue:PanelInputSample[]=[];
  private running=false;
  private held=new Set<string>();
  private buttons=0;
  private last=0;
  private generation=0;
  private pointerId:number|null=null;
  private releaseCapture:(()=>void)|null=null;
  private needsReset=false;
  private invoke:PanelInputInvoke;
  private options:PanelInputOptions;
  constructor(invoke:PanelInputInvoke,options:PanelInputOptions){this.invoke=invoke;this.options=options;}
  /** Capture one widget gesture in window coordinates without taking over
   * the widget's normal keyboard, wheel or context menu behavior while idle. */
  captureWidget(element:HTMLElement,press:PointerEvent,previewRange?:(e:PointerEvent)=>void){
    // A standalone HTML range widget has no native host or action bindings.
    if(previewRange)this.resetLocal();
    else this.cancel();
    const id=press.pointerId;
    const controller=new AbortController();
    const options={capture:true,signal:controller.signal};
    const release=()=>{
      controller.abort();
      if(element.hasPointerCapture(id))element.releasePointerCapture(id);
    };
    this.releaseCapture=release;
    this.pointerId=id;
    let x=press.clientX,y=press.clientY;
    const pointer=(e:PointerEvent)=>{
      if(e.pointerId!==id)return;
      // Some WKWebView mouse events report buttons=0 even on pointerdown.
      // Reconstruct the DOM mask until the matching up or capture loss.
      if(e.type==='pointerdown')this.buttons=(e.buttons&7)||([1,4,2][e.button]??0);
      else if(e.type==='pointerup'){
        // A coalesced final motion may arrive only on release. InputFlow needs
        // the final held position before it resolves select versus dragEnd.
        if(!previewRange&&(x!==e.clientX||y!==e.clientY))
          this.push({cancel:false,buttons:this.buttons,x:e.clientX,y:e.clientY,keys:[...this.held]},true);
        this.buttons=0;
      }else this.buttons=(e.buttons&7)||this.buttons;
      x=e.clientX;y=e.clientY;
      if(e.type==='pointerup'){
        this.pointerId=null;
        this.releaseCapture=null;
        release();
      }
      if(previewRange)previewRange(e);
      else this.push({cancel:false,buttons:this.buttons,x,y,keys:[...this.held]},e.type==='pointermove');
    };
    const key=(e:KeyboardEvent)=>{
      if(e.repeat)return;
      if(e.type==='keydown')this.held.add(e.code);else this.held.delete(e.code);
      if(this.held.size>32){this.cancel();return}
      this.push({cancel:false,buttons:this.buttons,keys:[...this.held]});
    };
    const cancel=()=>previewRange?this.resetLocal():this.cancel();
    const lost=(e:PointerEvent)=>{if(e.pointerId===this.pointerId)cancel()};
    window.addEventListener('pointermove',pointer,options);
    window.addEventListener('pointerup',pointer,options);
    window.addEventListener('pointercancel',lost,options);
    window.addEventListener('blur',cancel,options);
    if(!previewRange){
      window.addEventListener('keydown',key,options);
      window.addEventListener('keyup',key,options);
    }
    element.addEventListener('lostpointercapture',lost,options);
    try{element.setPointerCapture(id)}catch{/* Window events still cover the page. */}
    pointer(press);
  }
  // Install capture listeners on one element; returns the detach function.
  attach(element:HTMLElement|SVGElement){
    if(element instanceof HTMLElement&&element.tabIndex<0)element.tabIndex=0;
    const point=(e:PointerEvent|WheelEvent)=>{
      const r=element.getBoundingClientRect();
      return {x:e.clientX-r.left,y:e.clientY-r.top};
    };
    // DOM button index -> buttons bit (primary 1, middle 4, secondary 2).
    const BUTTON_BIT=[1,4,2];
    const pointer=(e:PointerEvent)=>{
      if(e.pointerType==='touch'&&!e.isPrimary)return;
      if(this.pointerId!==null&&this.pointerId!==e.pointerId)return;
      if(this.options.gestureOnly&&this.pointerId===null)return;
      // WebKit on macOS fills `buttons` from the current device state: when the release is already queued (an instant
      // click), pointerdown reports buttons 0 and the press would vanish. The pressed button of a pointerdown is part
      // of the raw sample, so keep its bit.
      const pressed=e.type==='pointerdown'?(BUTTON_BIT[e.button]??0):0;
      // Synthetic input (an agent's background drag on macOS) reports buttons 0 on every move: WebKit reads the
      // hardware button state. While this element holds the pointer, keep the mask from the press until the
      // matching release, as captureWidget does.
      const held=this.pointerId===e.pointerId?this.buttons:0;
      if(e.type==='pointerdown')this.buttons=(e.buttons|pressed)&7;
      else if(e.type==='pointerup')this.buttons=((e.buttons&7)|held)&~(BUTTON_BIT[e.button]??0)&7;
      else this.buttons=(e.buttons&7)||held;
      // Pen pressure is a raw device sample; the host resolves it through the InputFlow Pressure action.
      const pressure=e.pointerType==='pen'?{pressure:Math.min(1,Math.max(0,e.pressure||0))}:{};
      this.push({cancel:false,buttons:this.buttons,...point(e),...pressure,keys:[...this.held]});
      if(!this.buttons){this.pointerId=null;this.releaseCapture=null;}
    };
    const down=(e:PointerEvent)=>{
      if(e.pointerType==='touch'&&!e.isPrimary)return;
      if(this.pointerId!==null&&this.pointerId!==e.pointerId)return;
      (element as HTMLElement).focus?.({preventScroll:true});
      try{
        element.setPointerCapture(e.pointerId);
        this.releaseCapture=()=>{
          if(element.hasPointerCapture(e.pointerId))element.releasePointerCapture(e.pointerId);
        };
      }catch{if(this.options.gestureOnly){this.cancel();return;}}
      this.pointerId=e.pointerId;
      if(e.button!==0||this.options.gestureOnly)e.preventDefault();
      pointer(e);
    };
    const wheel=(e:WheelEvent)=>{
      if(this.options.gestureOnly)return;
      e.preventDefault();
      const scale=e.deltaMode===1?40:e.deltaMode===2?800:1;
      this.push({cancel:false,buttons:this.buttons,...point(e),wheel:Math.max(-8192,Math.min(8192,e.deltaY*scale)),keys:[...this.held]});
    };
    const key=(down:boolean)=>(e:KeyboardEvent)=>{
      // Text entry inside the panel keeps its keys.
      const target=e.target as HTMLElement|null;
      if(target&&target!==element&&(target.isContentEditable||/^(INPUT|TEXTAREA|SELECT)$/.test(target.tagName)))return;
      // The focused panel owns its keys; the host decides what they mean.
      if(down&&e.key!=='Tab')e.preventDefault();
      if(down&&e.repeat)return;
      if(down)this.held.add(e.code);else this.held.delete(e.code);
      if(this.held.size>32){this.cancel();return;}
      this.push({cancel:false,buttons:this.buttons,keys:[...this.held]});
    };
    const cancel=()=>this.cancel();
    const pointerCancel=(e:PointerEvent)=>{
      if(this.pointerId===e.pointerId)this.cancel();
    };
    const lost=(e:PointerEvent)=>{
      if(this.pointerId===e.pointerId&&this.buttons)this.cancel();
    };
    const menu=(e:Event)=>e.preventDefault();
    const keyDown=key(true),keyUp=key(false);
    const add=(type:string,fn:EventListener,opts?:AddEventListenerOptions)=>element.addEventListener(type,fn,opts);
    add('pointerdown',down as EventListener);add('pointermove',pointer as EventListener);add('pointerup',pointer as EventListener);
    add('pointercancel',pointerCancel as EventListener);add('lostpointercapture',lost as EventListener);
    add('wheel',wheel as EventListener,{passive:false});add('keydown',keyDown as EventListener);add('keyup',keyUp as EventListener);
    add('blur',cancel);add('contextmenu',menu);
    window.addEventListener('blur',cancel);
    if(this.options.gestureOnly)this.cancel(); // neutral handshake for a newly delivered frame
    return ()=>{
      element.removeEventListener('pointerdown',down as EventListener);element.removeEventListener('pointermove',pointer as EventListener);
      element.removeEventListener('pointerup',pointer as EventListener);element.removeEventListener('pointercancel',pointerCancel as EventListener);element.removeEventListener('lostpointercapture',lost as EventListener);
      element.removeEventListener('wheel',wheel as EventListener);element.removeEventListener('keydown',keyDown as EventListener);
      element.removeEventListener('keyup',keyUp as EventListener);element.removeEventListener('blur',cancel);
      element.removeEventListener('contextmenu',menu);window.removeEventListener('blur',cancel);
      this.cancel();
    };
  }
  // Focus or capture lost: the host cancels a held gesture.
  cancel(){
    this.resetLocal();
    this.needsReset=false;
    this.queue=[{cancel:true}];
    this.options.onPending?.(true);
    this.drain();
  }
  private resetLocal(){
    ++this.generation;this.pendingMotion=undefined;
    this.held.clear();this.buttons=0;this.pointerId=null;this.last=0;
    // Clear ownership first: releasePointerCapture may deliver lostpointercapture.
    const release=this.releaseCapture;this.releaseCapture=null;
    try{release?.();}catch{/* pointer already released or element detached */}
    this.options.onCancel?.();
  }
  get capturing(){return this.pointerId!==null}
  private pendingMotion?:PanelInputSample;
  private push(sample:PanelInputSample,motion=false){
    const now=performance.now();
    sample.seconds=this.last?Math.min(1,Math.max(0,(now-this.last)/1000)):0;
    this.last=now;
    // Never coalesce across a button, key or reset boundary. Keep the press
    // and final held sample even when the host is several frames behind.
    const previous=this.pendingMotion;
    this.pendingMotion=motion&&this.options.latestPosition?sample:undefined;
    if(previous&&this.pendingMotion&&this.queue.at(-1)===previous&&previous.buttons===sample.buttons){
      sample.seconds=Math.min(1,(previous.seconds??0)+sample.seconds);
      this.queue.pop();
    }
    if(this.queue.length>=MAX_BATCH){this.cancel();return;}
    if(this.needsReset){this.queue.push({cancel:true});this.needsReset=false;}
    this.queue.push(sample);
    this.options.onPending?.(true);
    this.drain();
  }
  private async drain(){
    if(this.running)return;
    this.running=true;
    try{
      while(this.queue.length){
        const samples=this.queue.splice(0,MAX_BATCH),generation=this.generation;
        try{
          const reply=await this.invoke('studio.panelInput',{panel:this.options.panel,viewport:this.options.viewport,samples});
          if(generation!==this.generation)continue;
          if(reply.focused===false){this.resetLocal();this.queue=[];this.needsReset=true;continue;}
          if(reply.events.length)this.options.onEvents(reply.events);
        }catch(error){
          if(generation!==this.generation)continue;
          this.resetLocal();this.queue=[];this.needsReset=true;this.options.onError?.(error);
        }
      }
    }finally{this.running=false;this.options.onPending?.(false);}
  }
}
// Push-to-talk session for one panel viewport: grammar once, then start → poll until done (or cancel).
export class PanelVoice {
  private timer:ReturnType<typeof setTimeout>|undefined;
  private invoke:PanelVoiceInvoke;
  private options:{panel:string;viewport:string;
    onEvents:(events:PanelInputEvent[])=>void;onPhase?:(reply:PanelVoiceReply)=>void;onError?:(error:unknown)=>void};
  constructor(invoke:PanelVoiceInvoke,options:PanelVoice['options']){this.invoke=invoke;this.options=options;}
  private call(action:'grammar'|'start'|'poll'|'stop'|'cancel',extra:{commands?:PanelVoiceCommand[];language?:string}={}){
    return this.invoke('studio.panelInput.voice',{panel:this.options.panel,viewport:this.options.viewport,action,...extra});
  }
  grammar(commands:PanelVoiceCommand[]){return this.call('grammar',{commands});}
  async start(language='en'){
    this.stopPolling();
    try{this.handle(await this.call('start',{language}));}catch(error){this.options.onError?.(error);}
  }
  async stop(){try{this.handle(await this.call('stop'));}catch(error){this.options.onError?.(error);}}
  async cancel(){this.stopPolling();try{this.options.onPhase?.(await this.call('cancel'));}catch(error){this.options.onError?.(error);}}
  private handle(reply:PanelVoiceReply){
    this.options.onPhase?.(reply);
    if(reply.events.length)this.options.onEvents(reply.events);
    if(reply.phase==='starting'||reply.phase==='listening'||reply.phase==='finishing')
      this.timer=setTimeout(()=>{this.call('poll').then(r=>this.handle(r),e=>this.options.onError?.(e));},250);
  }
  private stopPolling(){if(this.timer)clearTimeout(this.timer);this.timer=undefined;}
}
export function createPanelVoice(invoke:PanelVoiceInvoke,options:ConstructorParameters<typeof PanelVoice>[1]){return new PanelVoice(invoke,options);}
export function createPanelInput(invoke:PanelInputInvoke,options:PanelInputOptions){return new PanelInput(invoke,options);}
