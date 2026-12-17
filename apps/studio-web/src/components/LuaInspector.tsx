import { useEffect, useRef, useState, type ReactNode } from 'react';
import AssetReferencePicker from './AssetReferencePicker';
import { useReferenceSource } from './ReferenceProvider';
import { projectFile } from '../referenceLogic';
import { rgbToHex, hexToRgb } from '../colorHex';
import { invoke } from '../bridge';
import { useLocale, tr } from '../locale';
import type { StudioExtensions, StudioGraphDocumentScope } from '../types';
import { StudioButton, StudioCheckbox, StudioInput, StudioSection, StudioSelect, StudioTextarea } from '../ui';

type Props = {
  ids: string[]; scope: StudioGraphDocumentScope; disabled: boolean;
  onApplied: () => Promise<void>;
};
type Op = 'append' | 'remove';
const record = (x: unknown): Record<string, unknown> =>
  x && typeof x === 'object' && !Array.isArray(x) ? x as Record<string, unknown> : {};
const text = (x: unknown) => typeof x === 'string' || typeof x === 'number' ? String(x) : '';
const number = (x: unknown, fallback = 0) => typeof x === 'number' && Number.isFinite(x) ? x : fallback;

function current(root: unknown, path: string) {
  let value = root;
  for (const token of path.match(/[\w-]+|\[\d+\]/g) ?? []) {
    if (token.startsWith('[')) value = Array.isArray(value) ? value[Number(token.slice(1, -1)) - 1] : undefined;
    else value = Object.prototype.hasOwnProperty.call(record(value), token) ? record(value)[token] : undefined;
  }
  return value;
}

// Native change is the completed value edit for range and color controls.
// React's onChange alone also runs for every intermediate input event.
function Picker({ type, label, initial, min, max, disabled, commit }: {
  type: 'range' | 'color'; label: string; initial: string;
  min?: number; max?: number; disabled: boolean; commit: (value: string) => void;
}) {
  const box = useRef<HTMLLabelElement>(null);
  const [value, setValue] = useState(initial);
  useEffect(() => {
    const input = box.current?.querySelector('input');
    if (!input) return;
    const finish = () => { if (!disabled && input.value !== initial) commit(input.value); };
    input.addEventListener('change', finish);
    return () => input.removeEventListener('change', finish);
  }, [initial, disabled, commit]);
  return <label ref={box}>{label} {type === 'range' && <output>{value}</output>}
    <StudioInput type={type} min={min} max={max} step={type === 'range' ? 'any' : undefined}
      defaultValue={initial} disabled={disabled} onInput={e => setValue(e.currentTarget.value)}/>
  </label>;
}

// Remounted on document revision or selection changes. Numeric/text drafts
// commit on blur so one completed field edit creates one undo step.
export default function LuaInspector({ ids, scope, disabled, onApplied }: Props) {
  const locale = useLocale();
  const references = useReferenceSource();
  const [all, setAll] = useState(true);
  const [panel, setPanel] = useState<StudioExtensions>();
  const [pending, setPending] = useState(false);
  const [error, setError] = useState('');
  const [editing, setEditing] = useState(false);
  const [draft, setDraft] = useState('');
  const [refresh, reload] = useState(0);
  const [revision, reset] = useState(0);
  useEffect(() => {
    let active = true;
    setPanel(undefined);
    setError('');
    void invoke('studio.extensions', { inspector: { ids, scope, all } })
      .then(reply => {
        if (!active || reply?.source === undefined) return;
        setPanel(reply);
        setDraft(reply.exists ? reply.source : reply.example ?? '');
        setError(reply.error ?? '');
      })
      .catch(e => { if (active) setError(String(e)); });
    return () => { active = false; };
  }, [all, refresh]); // ids and scope are part of the parent key

  async function save() {
    if (!panel || disabled || pending) return;
    setPending(true);
    setError('');
    try {
      await invoke('studio.contextAction', {
        window: 'inspector', element: 'lua', id: 'save',
        inspector: { ids, scope, all, op: 'save', source: draft, expected: panel.source, exists: panel.exists }
      });
      setEditing(false);
      reload(n => n + 1);
    } catch (e) { setError(String(e)); }
    finally { setPending(false); }
  }

  async function apply(id: string, value?: unknown, op?: Op) {
    if (disabled || pending) return;
    setPending(true);
    setError('');
    try {
      const result = await invoke('studio.contextAction', {
        window: 'inspector', element: 'lua', id, inspector: { ids, scope, all, value, op, expected: panel?.source }
      });
      if (result.changed) await onApplied();
    } catch (e) { setError(String(e)); }
    finally { setPending(false); reset(n => n + 1); }
  }

  let remaining = 384;
  function fields(list: unknown, prefix: string, locked: boolean): ReactNode {
    if (!Array.isArray(list)) return null;
    const rows: ReactNode[] = [];
    for (let i = 0; i < list.length && remaining > 0; i++)
      rows.push(<div key={i}>{control(list[i], prefix, locked)}</div>);
    return rows;
  }
  function control(data: unknown, prefix: string, locked: boolean): ReactNode {
    const w = record(data);
    if (--remaining < 0 || w.hidden) return null;
    const kind = text(w.kind) || 'label', key = text(w.key), label = text(w.label) || key;
    const path = prefix && key ? prefix + '.' + key : prefix || key;
    const readOnly = locked || w.readonly === true;
    if (kind === 'label' || kind === 'help') return <span>{label}</span>;
    if (kind === 'separator') return <strong>{label}</strong>;
    if (kind === 'spacer') return <br/>;
    if (kind === 'group' || kind === 'foldout')
      return <details open><summary>{label}</summary>{fields(w.children, path, readOnly)}</details>;
    if (kind === 'row') return fields(w.children, path, readOnly);
    if (kind === 'button') return <StudioButton disabled={readOnly} onClick={() => void apply(key || label)}>{label}</StudioButton>;
    if (!path) return null;
    const actual = current(panel?.values, path);
    const value = actual ?? w.default;
    const commit = (next: unknown) => { if (!readOnly && next !== value) void apply(path, next); };
    if (kind === 'bool' || kind === 'checkbox')
      return <StudioCheckbox disabled={readOnly} label={label} checked={value === true} onChange={e => commit(e.target.checked)}/>;
    if (kind === 'asset')
      return <><label>{label}<StudioInput disabled={readOnly} defaultValue={text(value)}
        onBlur={e => commit(e.target.value)}/></label>
        <AssetReferencePicker label={label} value={text(value)} disabled={readOnly} onChange={id => {
          if (!id) { commit(''); return; }
          // The picker reports GUIDs. Lua inspectors store project-relative file paths.
          void references.assets().then(({ files }) => {
            const file = projectFile(files, id);
            if (file) commit('content/' + file.path);
            else setError(tr(locale, 'Asset not found'));
          }).catch(e => setError(String(e)));
        }}/></>;
    if (kind === 'text' || kind === 'multiline')
      return <label>{label}{kind === 'multiline'
        ? <StudioTextarea disabled={readOnly} defaultValue={text(value)} onBlur={e => commit(e.target.value)}/>
        : <StudioInput disabled={readOnly} defaultValue={text(value)} onBlur={e => commit(e.target.value)}/>}</label>;
    if (kind === 'enum' || kind === 'dropdown')
      return <label>{label}<StudioSelect disabled={readOnly} value={text(value)} onChange={e => commit(e.target.value)}>
        <option value="" disabled>—</option>
        {Array.isArray(w.options) && w.options.slice(0, 128).map((item, i) => {
          const option = text(record(item).value ?? item);
          return <option key={i} value={option}>{text(record(item).label) || option}</option>;
        })}
      </StudioSelect></label>;
    if (kind === 'number' || kind === 'int' || kind === 'slider')
      return <>{kind === 'slider' &&
        <Picker type="range" label={label} initial={String(number(value))} min={number(w.min)} max={number(w.max, 100)}
          disabled={readOnly} commit={next => commit(Number(next))}/>}
        <label>{kind !== 'slider' && label}<StudioInput aria-label={label} type="number" step={kind === 'int' ? 1 : 'any'}
        min={kind === 'slider' ? number(w.min) : undefined} max={kind === 'slider' ? number(w.max, 100) : undefined}
        disabled={readOnly} defaultValue={number(value)} onBlur={e => {
          if (e.target.validity.valid && Number.isFinite(e.target.valueAsNumber)) commit(e.target.valueAsNumber);
          else e.target.value = String(number(value));
        }}/></label></>;
    if (['vector2', 'vector3', 'vector4', 'color'].includes(kind)) {
      const axes = (kind === 'color' ? 'RGBA' : 'XYZW'.slice(0, Number(kind.slice(-1)))).split('');
      const vector = axes.map((_, i) => number(Array.isArray(value) ? value[i] : undefined, i === 3 ? 1 : 0));
      return <>{kind === 'color'
        ? <Picker type="color" label={label} disabled={readOnly} initial={rgbToHex(vector)} commit={hex => {
            const rgb = hexToRgb(hex);
            if (rgb) commit([...rgb, vector[3]]);
          }}/>
        : label}{axes.map((axis, i) => <label key={axis}>{axis}
        <StudioInput disabled={readOnly} type="number" step="any" defaultValue={vector[i]} onBlur={e => {
          const n = e.target.valueAsNumber;
          if (Number.isFinite(n) && n !== vector[i]) commit(vector.map((x, j) => i === j ? n : x));
        }}/></label>)}</>;
    }
    if (kind === 'array') {
      const items = Array.isArray(actual) ? actual : [];
      const rows: ReactNode[] = [];
      for (let i = 0; i < Math.min(items.length, 128) && remaining > 0; ++i) {
        const child = path + '[' + (i + 1) + ']';
        rows.push(<details key={child}><summary>{i + 1}</summary>
          {w.element ? control(w.element, child, readOnly) : <code>{JSON.stringify(items[i])}</code>}
          <StudioButton disabled={readOnly} onClick={() => void apply(child, undefined, 'remove')}>{tr(locale, 'Remove')}</StudioButton>
        </details>);
      }
      return <>{label} ({items.length}) <StudioButton disabled={readOnly || items.length >= 4096}
        onClick={() => void apply(path, undefined, 'append')}>{tr(locale, 'Add')}</StudioButton>{rows}</>;
    }
    return <span>{label} ({kind})</span>;
  }
  if (!panel && !error) return null;
  return <StudioSection title="Lua">
    {error && <p role="alert">{error}</p>}
    <div className="au-row">
      {panel && <StudioButton size="sm" disabled={pending} onClick={() => setEditing(!editing)}>
        {editing ? tr(locale, 'Close') : locale === 'ru' ? 'Изменить Lua' : 'Edit Lua'}
      </StudioButton>}
      <StudioButton size="sm" disabled={pending} onClick={() => reload(n => n + 1)}>{tr(locale, 'Reload')}</StudioButton>
    </div>
    {editing && panel && <>
      <label>{panel.path}
        <StudioTextarea rows={15} spellCheck={false} value={draft} disabled={pending}
          onChange={event => setDraft(event.currentTarget.value)}/>
      </label>
      <StudioButton disabled={pending || disabled || !draft.trim() || draft === panel.source}
        onClick={() => void save()}>{tr(locale, 'Save')}</StudioButton>
    </>}
    {panel?.exists && ids.length > 1 && <StudioCheckbox label={locale === 'ru' ? 'Все выбранные этого типа' : 'All selected of this type'}
      checked={all} disabled={pending || editing} onChange={e => setAll(e.target.checked)}/>}
    <div key={revision}>{fields(panel?.controls, '', disabled || pending || editing)}</div>
  </StudioSection>;
}
