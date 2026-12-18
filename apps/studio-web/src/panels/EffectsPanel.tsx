import {useEffect, useRef, useState, type ReactNode} from 'react';
import EffectEmitters from './EffectEmitters';
import EffectPlayback, {type EffectPlaybackRequest} from './EffectPlayback';
import {registerUiAction} from '../uiAutomation';
import {invoke} from '../bridge';
import {StudioAlert, StudioButton, StudioSection, StudioSelect, StudioTextarea} from '../ui';

const emptyBindings = '{\n  "events": {}\n}\n';
async function op<T>(project:string, name:string, params:Record<string,unknown>) {
  const reply = await invoke('studio.op', {op:name, expectedProject:project, params});
  return reply.result as T;
}

export default function EffectsPanel({project, tools}:{project:string; tools:ReactNode}) {
  const [name, select] = useState('fx');
  const [files, setFiles] = useState<string[]>([]);
  const [original, setOriginal] = useState<string|null>();
  const [draft, edit] = useState('');
  const [error, setError] = useState('');
  const [notice, setNotice] = useState('');
  const [busy, setBusy] = useState(false);
  const [revision, reload] = useState(0);
  const dirty = original !== undefined && draft !== (original ?? emptyBindings);
  // MCP fx_preview (the Studio host validates the effect, then sends it here through editor_ui).
  const [playRequest, setPlayRequest] = useState<EffectPlaybackRequest>();
  const live = useRef({name, dirty, files, loaded: original !== undefined});
  live.current = {name, dirty, files, loaded: original !== undefined};
  useEffect(() => registerUiAction('fx_preview', async args => {
    // A freshly opened panel reads its file list first.
    for (let i = 0; i < 100 && !live.current.loaded; i++) await new Promise(wait => window.setTimeout(wait, 50));
    return new Promise((resolve, reject) => {
    const effect = typeof args.effect === 'string' ? args.effect : live.current.name;
    const stop = args.stop === true;
    if (!stop && (effect === 'fx' || !live.current.files.includes(effect))) { reject(Error('Unknown effect ' + effect + ' (fx_list)')); return; }
    if (!stop && live.current.dirty && effect !== live.current.name) { reject(Error('Save or discard the Effects panel edits first')); return; }
    if (stop && (live.current.name === 'fx' || !live.current.loaded)) { resolve({effect, previewing: false}); return; }
    const timer = window.setTimeout(() => { setPlayRequest(undefined); reject(Error('The effect preview did not start')); }, 8000);
    const done = (error?: string) => {
      window.clearTimeout(timer); setPlayRequest(undefined);
      if (error) reject(Error(error)); else resolve({effect, previewing: !stop});
    };
    if (!stop && effect !== live.current.name) { setOriginal(undefined); edit(''); select(effect); }
    const qualities: Record<string, number> = {off: 0, low: 1, medium: 2, high: 3};
    const quality = typeof args.quality === 'string' ? qualities[args.quality] : undefined;
    setPlayRequest({token: Date.now() + Math.random(), stop, done,
      loop: typeof args.loop === 'boolean' ? args.loop : undefined,
      moving: typeof args.moving === 'boolean' ? args.moving : undefined,
      speed: typeof args.speed === 'number' ? Math.min(2, Math.max(.1, args.speed)) : undefined, quality});
    });
  }), []);

  useEffect(() => {
    if (!project) return;
    let live = true;
    async function read() {
      setBusy(true); setError(''); setNotice('');
      try {
        const [list, file] = await Promise.all([
          op<{effects:{name:string}[]}>(project,'fx_list',{}),
          op<{missing?:boolean; text:string; parseError?:string}>(project,'fx_get',{name,allowMissing:true})
        ]);
        if (!live) return;
        setFiles(list.effects.map(effect => effect.name));
        setOriginal(file.missing ? null : file.text);
        edit(file.missing ? emptyBindings : file.text);
        setError(file.parseError ?? '');
      } catch (e) { if (live) setError(String(e)); }
      finally { if (live) setBusy(false); }
    }
    void read();
    return () => { live = false; };
  }, [project,name,revision]);

  async function save() {
    setBusy(true); setError(''); setNotice('');
    try {
      const result = await op<{ok:boolean; errors?:string[]; warnings?:string[]}>(project,'fx_set',{
        name,text:draft,expectedSource:original
      });
      if (!result.ok) throw Error(result.errors?.join('\n') || 'Validation failed');
      setOriginal(draft); setNotice(['Saved fx/'+name+'.json', ...(result.warnings ?? [])].join('\n'));
    } catch (e) { setError(String(e)); }
    finally { setBusy(false); }
  }
  if (!project) return <StudioAlert>Open a project to edit particle effects.</StudioAlert>;
  const sourceEditor=<StudioTextarea aria-label="Effect source" rows={14} spellCheck={false} value={draft}
        disabled={busy || original === undefined} onChange={e=>{edit(e.target.value);setNotice('');}}/>;
  return <div className="effects-files">
    <StudioSection title="Particle effects">
      <label>Project file<StudioSelect value={name} disabled={busy || dirty} onChange={e=>{
        setOriginal(undefined); edit(''); select(e.target.value);
      }}>
        <option value="fx">Event bindings · fx/fx.json</option>
        {files.map(id => <option key={id} value={id}>{'fx/'+id+'.json'}</option>)}
      </StudioSelect></label>
      {name!=='fx' && original!==undefined && <EffectPlayback key={name} project={project} source={draft} request={playRequest}/>}
      {name==='fx'?sourceEditor:<>
        {original!==undefined&&<EffectEmitters key={name} source={draft} busy={busy} edit={text=>{edit(text);setNotice('');}}/>}
        <details><summary>Effect source</summary>{sourceEditor}</details>
      </>}
      <div className="au-row">
        <StudioButton variant="primary" disabled={busy || !dirty} onClick={()=>void save()}>Save file</StudioButton>
        <StudioButton disabled={busy} onClick={()=>reload(revision+1)}>{dirty?'Discard and reload':'Reload'}</StudioButton>
      </div>
      {error && <StudioAlert tone="danger">{error}</StudioAlert>}
      {notice && <StudioAlert role="status">{notice}</StudioAlert>}
    </StudioSection>
    <details><summary>Templates, bindings and operations</summary>{tools}</details>
  </div>;
}
