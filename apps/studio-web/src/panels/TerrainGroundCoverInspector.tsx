import { useEffect, useId, useRef, useState } from 'react';
import { invoke } from '../bridge';
import { useLocale } from '../locale';
import type { StudioSnapshot } from '../types';
import { StudioAlert, StudioButton, StudioCheckbox, StudioField, StudioInput, StudioSection, StudioTextarea } from '../ui';

type Kind = {
  id?: string; model?: string | string[]; perCell?: Record<string, number>;
  scale?: number | [number, number]; maxSlope?: number; sink?: number; castShadow?: boolean;
};
type Cover = { radius?: number; chunk?: number; seed?: number; kinds?: Kind[] };
type Reply = { ok: boolean; cover: Cover | null; source: string; warnings: string[]; originalJson: string; error?: string };

async function request(project: string, params: Record<string, unknown> = {}) {
  const { result } = await invoke('studio.op', { op: 'terrain_ground_cover', expectedProject: project, params });
  const reply = result as Reply;
  if (!reply?.ok || !reply.originalJson) throw new Error(reply?.error || 'terrain_ground_cover');
  return reply;
}

// Keep stable field names when deleting a row. Never use an authored layer ID as a form key.
function rows(kind: Kind) {
  const layers = Object.entries(kind.perCell ?? {}).map(([id, density], key) => ({ key, id, density }));
  return layers.length ? layers : [{ key: 0, id: '', density: 0.25 }];
}
function entry(kind: Kind, key: number) {
  const layers = rows(kind);
  return { kind, key, layers, next: layers.length };
}

function Draft({ value, busy, save, reset, ru }: {
  value: Reply; ru: boolean; busy: boolean; save: (cover: Cover | null) => void; reset: () => void;
}) {
  const uid = useId();
  const cover = value.cover;
  const [kinds, setKinds] = useState(() => Array.isArray(cover?.kinds) ? cover.kinds.map((k, i) => entry(k ?? {}, i)) : []);
  const next = useRef(kinds.length);
  const [confirm, setConfirm] = useState(false);
  const [error, setError] = useState('');
  function submit(form: FormData) {
    const text = (name: string) => String(form.get(name) ?? '').trim();
    const number = (name: string) => Number(text(name));
    const updated: Kind[] = [];
    for (const { key, kind, layers } of kinds) {
      const models = text(key+'models').split(/\r?\n/).map(s => s.trim()).filter(Boolean);
      if (!models.length || models.some(m => /(^\/|:|\\|(^|\/)\.\.(\/|$))/.test(m))) {
        setError(ru ? 'Укажите пути к моделям от корня проекта.' : 'Enter project-relative model paths.');
        return;
      }
      const pairs = layers.map(({key: row}) => [text(key+'layer'+row), number(key+'density'+row)] as const);
      const ids = pairs.map(([id]) => id);
      if (ids.includes('') || new Set(ids).size !== ids.length) {
        setError(ru ? 'Укажите разные ID слоёв для каждого вида.' : 'Enter distinct layer IDs for each kind.');
        return;
      }
      const lo = number(key+'min'), hi = number(key+'max');
      if (lo > hi) {
        setError(ru ? 'Максимальный масштаб меньше минимального.' : 'Maximum scale is below minimum.');
        return;
      }
      updated.push({
        ...kind, id: text(key+'id') || undefined,
        model: models.length === 1 && !Array.isArray(kind.model) ? models[0] : models,
        perCell: Object.fromEntries(pairs), scale: lo === hi && !Array.isArray(kind.scale) ? lo : [lo, hi],
        maxSlope: number(key+'slope'), sink: number(key+'sink'), castShadow: form.has(key+'shadow'),
      });
    }
    setError('');
    save({ ...cover, radius: number('radius'), chunk: number('chunk'), seed: number('seed'), kinds: updated });
  }
  function numeric(name: string, label: string, value: number, min: number, max: number, step: number | 'any' = 'any') {
    return <StudioField label={label} htmlFor={uid+name}>
      <StudioInput id={uid+name} name={name} type="number" min={min} max={max} step={step} required
        defaultValue={value} disabled={busy}/>
    </StudioField>;
  }
  return <form className="au-stack" onChange={() => { setConfirm(false); setError(''); reset(); }}
    onSubmit={e => { e.preventDefault(); if (!busy && kinds.length && !confirm) submit(new FormData(e.currentTarget)); }}>
    <p className="au-card__hint">{value.source} · {ru ? 'Только для отображения' : 'Visual only'}</p>
    {value.warnings.map((w, index) => <StudioAlert key={index} tone="warning">{w}</StudioAlert>)}
    <div className="au-grid">
      {numeric('radius', ru ? 'Радиус' : 'Radius', cover?.radius ?? 32, 4, 256)}
      {numeric('chunk', ru ? 'Сторона чанка в клетках' : 'Chunk side in cells', cover?.chunk ?? 8, 2, 64, 1)}
      {numeric('seed', ru ? 'Зерно генерации' : 'Seed', cover?.seed ?? 1, 0, 4294967295, 1)}
    </div>
    {!kinds.length && <p className="au-card__hint">{ru ? 'Добавьте вид и укажите слой рельефа.' : 'Add a kind and specify a terrain layer.'}</p>}
    {kinds.map(({ key, kind, layers }, index) => {
      const update = (fn: (row: typeof kinds[number]) => typeof kinds[number]) => {
        reset(); setConfirm(false); setKinds(kinds.map(row => row.key === key ? fn(row) : row));
      };
      const scale = Array.isArray(kind.scale) ? kind.scale : [kind.scale, kind.scale];
      const label = (ru ? 'Вид ' : 'Kind ')+(index+1);
      return <div key={key} className="au-card au-stack" role="group" aria-label={label}>
        <strong>{label}</strong>
        <StudioField label={ru ? 'ID вида' : 'Kind ID'} htmlFor={uid+key+'id'}>
          <StudioInput id={uid+key+'id'} name={key+'id'} disabled={busy} defaultValue={kind.id}/>
        </StudioField>
        <StudioField label={ru ? 'Модели' : 'Models'} hint={ru ? 'Один путь в строке от корня проекта' : 'One project-relative path per line'} htmlFor={uid+key+'models'}>
          <StudioTextarea id={uid+key+'models'} name={key+'models'} required rows={2} spellCheck={false}
            disabled={busy} defaultValue={Array.isArray(kind.model) ? kind.model.join('\n') : kind.model}/>
        </StudioField>
        {layers.map(({key: row, id, density}, n) => <div key={row} className="au-grid">
          <StudioField label={ru ? 'ID слоя' : 'Layer ID'} htmlFor={uid+key+'layer'+row}>
            <StudioInput id={uid+key+'layer'+row} name={key+'layer'+row} required defaultValue={id} disabled={busy}/>
          </StudioField>
          {numeric(key+'density'+row, ru ? 'Моделей на клетку' : 'Models per cell', density, 0, 64)}
          {layers.length > 1 && <StudioButton disabled={busy} size="sm" onClick={() =>
            update(k => ({ ...k, layers: layers.filter(l => l.key !== row) }))}>
            {ru ? 'Убрать слой ' : 'Remove layer '}{n+1}
          </StudioButton>}
        </div>)}
        <StudioButton disabled={busy} size="sm" onClick={() =>
          update(k => ({ ...k, next: k.next+1, layers: [...layers, { key: k.next, id: '', density: 0.25 }] }))}>
          {ru ? 'Добавить слой' : 'Add layer'}
        </StudioButton>
        <div className="au-grid">
          {numeric(key+'min', ru ? 'Мин. масштаб' : 'Min scale', scale[0] ?? 1, 0.01, 100)}
          {numeric(key+'max', ru ? 'Макс. масштаб' : 'Max scale', scale[1] ?? 1, 0.01, 100)}
          {numeric(key+'slope', ru ? 'Макс. уклон' : 'Max slope', kind.maxSlope ?? 0.7, 0, 100)}
          {numeric(key+'sink', ru ? 'Заглубление' : 'Sink', kind.sink ?? 0, -10, 10)}
        </div>
        <StudioCheckbox label={ru ? 'Отбрасывать тень' : 'Cast shadow'} name={key+'shadow'} disabled={busy} defaultChecked={kind.castShadow}/>
        <StudioButton size="sm" disabled={busy} onClick={() => { reset(); setConfirm(false); setKinds(kinds.filter(k => k.key !== key)); }}>
          {ru ? 'Убрать вид' : 'Remove kind'}
        </StudioButton>
      </div>;
    })}
    {error && <StudioAlert tone="danger">{error}</StudioAlert>}
    <div className="au-row">
      <StudioButton disabled={busy} onClick={() => { reset(); setConfirm(false); setKinds([...kinds, entry({}, next.current++)]); }}>{ru ? 'Добавить вид' : 'Add kind'}</StudioButton>
      <StudioButton variant="primary" type="submit" disabled={!kinds.length || confirm || busy}>{ru ? 'Применить' : 'Apply cover'}</StudioButton>
      {cover && !confirm && <StudioButton disabled={busy} onClick={() => setConfirm(true)}>{ru ? 'Очистить покров' : 'Clear cover'}</StudioButton>}
    </div>
    {confirm && <div className="au-row">
      <span>{ru ? 'Удалить весь покров?' : 'Remove all ground cover?'}</span>
      <StudioButton disabled={busy} variant="danger" onClick={() => save(null)}>{ru ? 'Удалить' : 'Remove all'}</StudioButton>
      <StudioButton disabled={busy} onClick={() => setConfirm(false)}>{ru ? 'Отмена' : 'Cancel'}</StudioButton>
    </div>}
  </form>;
}

export default function TerrainGroundCoverInspector({ project, snapshot, onChanged }: {
  project: string; snapshot: StudioSnapshot | null; onChanged: () => void;
}) {
  const ru = useLocale() === 'ru';
  const [value, setValue] = useState<Reply>();
  const [busy, setBusy] = useState(false);
  const [error, setError] = useState('');
  const [saved, setSaved] = useState('');
  const [reload, setReload] = useState(0);
  const sequence = useRef(0);
  const edited = useRef(false);
  useEffect(() => {
    // A snapshot can arrive during typing. Keep the draft and let the host detect conflicts at submit.
    if (busy || edited.current) return;
    const id = ++sequence.current;
    request(project).then(r => {
      if (id === sequence.current && !edited.current) { setError(''); setValue(r); }
    }).catch(e => { if (id === sequence.current) setError(String(e)); });
    return () => { ++sequence.current; };
  }, [project, snapshot, reload, busy]);
  async function save(cover: Cover | null) {
    if (!value || busy) return;
    ++sequence.current;
    setBusy(true);
    setSaved('');
    setError('');
    try {
      const result = await request(project, { cover, expected: value.originalJson });
      edited.current = false;
      setValue(result);
      setSaved(result.originalJson);
      onChanged();
    } catch (e) { setError(String(e)); }
    finally { setBusy(false); }
  }
  return <StudioSection title={ru ? 'Наземный покров' : 'Ground cover'} actions={
    <StudioButton size="sm" disabled={busy} onClick={() => {
      edited.current = false; setError(''); setSaved(''); setValue(undefined); setReload(reload+1);
    }}>{ru ? 'Перечитать' : 'Reload'}</StudioButton>}>
    {!value && !error && <p role="status">{ru ? 'Загрузка…' : 'Loading…'}</p>}
    {value && <Draft ru={ru} key={value.originalJson} value={value} busy={busy} save={save} reset={() => { edited.current = true; setSaved(''); }}/>}
    {error && <StudioAlert tone="danger">{error}</StudioAlert>}
    {saved && saved === value?.originalJson && <StudioAlert tone="success">{ru ? 'Сохранено' : 'Saved'}</StudioAlert>}
  </StudioSection>;
}
