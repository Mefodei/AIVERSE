import { useEffect, useId, useState } from 'react';
import { invoke } from '../bridge';
import { StudioButton, StudioField, StudioInput, StudioSelect } from '../ui';

type Review = { image: string; revision: string };
type Imported = { id: string; plant: { textureWidth: number; textureHeight: number; triangles: number[] } };

export default function PhotoFoliage({ project, onAdded }: { project: string; onAdded: (id: string) => void }) {
  const prefix = useId();
  const [images, setImages] = useState<string[]>([]);
  const [source, setSource] = useState('');
  const reuse = source.endsWith('/plant.glb');
  const [name, setName] = useState('');
  const [mask, setMask] = useState('auto');
  const [threshold, setThreshold] = useState('48');
  const [height, setHeight] = useState('70');
  const [bloom, setBloom] = useState(0);
  const [lean, setLean] = useState(0);
  const [size, setSize] = useState('512');
  const [review, setReview] = useState<Review>();
  const [busy, setBusy] = useState(false);
  const [error, setError] = useState('');
  const [status, setStatus] = useState('');
  const [refresh, setRefresh] = useState(0);
  const [open, setOpen] = useState(false);
  useEffect(() => {
    if (!open) return;
    let live = true;
    setError('');
    setReview(undefined);
    void invoke('studio.assets', {}).then(({ files }) => {
      if (!live) return;
      const paths = files.filter(f => /\.(png|jpe?g)$/i.test(f.path) || (f.path === 'plant.glb' || f.path.endsWith('/plant.glb'))).map(f => 'content/' + f.path).sort();
      setImages(paths);
      setSource(previous => paths.includes(previous) ? previous : paths[0] ?? '');
    }).catch(e => { if (live) setError(String(e)); });
    return () => { live = false; };
  }, [open, refresh, project]);

  const valid = (value: string, max: number) => Number.isInteger(+value) && +value > 0 && +value <= max;
  const validName = /^[a-zA-Z][a-zA-Z0-9_-]{0,47}$/.test(name);
  async function submit(create: boolean) {
    setBusy(true);
    setError('');
    setStatus('');
    if (!create) setReview(undefined);
    try {
      const params = reuse ? { source } : { source, mask, threshold: +threshold, heightCm: +height, textureSize: +size, bloomPercent: bloom, leanDegrees: lean };
      if (create && review) {
        const { result } = await invoke('studio.op', { op: 'terraweave_photo_import', expectedProject: project,
          params: { ...params, revision: review.revision, id: name } });
        const { id, plant } = result as Imported;
        setStatus(id + ' · ' + plant.textureWidth + ' × ' + plant.textureHeight + ' px · LOD ' + plant.triangles.join(' / '));
        setName('');
        onAdded(id);
      } else {
        const { result } = await invoke('studio.op', { op: 'terraweave_photo_preview', expectedProject: project, params });
        setReview(result as Review);
      }
    } catch (e) {
      setError(e instanceof Error ? e.message : String(e));
      setReview(undefined);
    } finally { setBusy(false); }
  }

  return <details onToggle={e => setOpen(e.currentTarget.open)}>
    <summary>Plant from photo</summary>
    <fieldset className="au-stack au-stack--tight tbrush__stamp" disabled={busy}>
      <StudioField label="Photo or plant pack" htmlFor={prefix+'image'} hint="Import PNG, JPEG or a complete plant folder in Assets, then refresh.">
        <StudioSelect id={prefix+'image'} value={source} onChange={e => { setSource(e.target.value); setReview(undefined); setStatus(''); }}>
          {!images.length && <option value="">No images in content</option>}
          {images.map(path => <option key={path} value={path}>{path.slice(8)}</option>)}
        </StudioSelect>
      </StudioField>
      <StudioButton size="sm" onClick={() => { setReview(undefined); setRefresh(n => n + 1); }}>Refresh images</StudioButton>
      {!reuse && <>
      <StudioField label="Mask" htmlFor={prefix+'mask'}>
        <StudioSelect id={prefix+'mask'} value={mask} onChange={e => { setMask(e.target.value); if (e.target.value === 'alpha') setThreshold('48'); setReview(undefined); }}>
          <option value="auto">Automatic</option><option value="alpha">PNG alpha</option><option value="color">Background color</option>
        </StudioSelect>
      </StudioField>
      {mask !== 'alpha' && <StudioField label="Color threshold (1–255)" htmlFor={prefix+'threshold'}>
        <StudioInput id={prefix+'threshold'} type="number" min={1} max={255} value={threshold}
          onChange={e => { setThreshold(e.target.value); setReview(undefined); }}/>
      </StudioField>}
      </>}
      <StudioButton disabled={!source || (!reuse && (!valid(threshold, 255) || !valid(height, 1000)))} onClick={() => void submit(false)}>{reuse ? 'Preview pack' : 'Preview mask'}</StudioButton>
      {review && <div style={{ position:'relative', justifySelf:'center', maxWidth:'100%' }}>
        <img alt="Plant cutout" src={review.image} style={{ display:'block', maxWidth:'100%', maxHeight:220 }}/>
        {!reuse && bloom > 0 && <span aria-hidden style={{ position:'absolute', insetInline:0, top:bloom+'%', borderTop:'1px dashed var(--au-accent)' }}/>}
      </div>}
      <StudioField label="New plant ID" htmlFor={prefix+'name'} error={name && !validName ? 'Start with a letter. Use letters, numbers, - or _.' : undefined}>
        <StudioInput id={prefix+'name'} placeholder="wild_poppy" maxLength={48} value={name} onChange={e => setName(e.target.value)}/>
      </StudioField>
      {!reuse && <>
      <StudioField label="Height (cm)" htmlFor={prefix+'height'}>
        <StudioInput id={prefix+'height'} type="number" min={1} max={1000} value={height} onChange={e => setHeight(e.target.value)}/>
      </StudioField>
      <StudioField label={bloom ? 'Flower head · ' + bloom + '%' : 'Flower head · off'} htmlFor={prefix+'bloom'}
        hint="For a single bloom, place the line at its base. Leave off for foliage.">
        <StudioInput id={prefix+'bloom'} type="range" min={0} max={90} value={bloom} onChange={e => setBloom(+e.target.value)}/>
      </StudioField>
      <StudioField label={'Stem lean · ' + lean + '°'} htmlFor={prefix+'lean'}>
        <StudioInput id={prefix+'lean'} type="range" min={-30} max={30} value={lean} onChange={e => setLean(+e.target.value)}/>
      </StudioField>
      <StudioField label="Texture limit (px)" htmlFor={prefix+'size'}>
        <StudioSelect id={prefix+'size'} value={size} onChange={e => setSize(e.target.value)}>
          {[256,512,1024,2048].map(n => <option key={n}>{n}</option>)}
        </StudioSelect>
      </StudioField>
      </>}
      <StudioButton variant="primary" loading={busy} disabled={!review || !validName || (!reuse && !valid(height,1000))}
        onClick={() => void submit(true)}>Add to palette</StudioButton>
      {error && <small role="alert">{error}</small>}
      {status && <small role="status">{status}</small>}
    </fieldset>
  </details>;
}
