// Agent-driven Studio UI checks without the pointer (MCP editor_ui / editor_ui_state).
// The host sends `ui.automation`; the window that holds the panel opens it, presses a view
// toggle, chooses dropdown options and reports what it sees back with `studio.uiAutomation`.
// Background agents use this instead of clicking native <select> popups or stealing focus
// (docs/agents/contracts/build-testing.md). These are programmatic widget edits, not physical
// input: nothing here resolves device buttons, so InputFlow ownership is unchanged.

export type UiChoice = { label: string; value: string };
export type UiAutomationRequest = {
  request: number;
  panel?: string;       // Studio panel id, as editor_windows lists it
  view?: string;        // a view toggle or tab inside the panel, e.g. "Graph" or "Workbench"
  model?: string;       // shorthand: choose this in the panel's "Model" / "Model asset" dropdown
  choose?: UiChoice[];  // dropdowns by accessible name, option by value or visible text
  action?: UiAction;    // an agent tool the panel performs itself (fx_preview, material_preview, ...)
};
/** A host-validated agent tool run by the panel that registered it (registerUiAction). */
export type UiAction = { tool: string; args: Record<string, unknown> };
export type UiOption = { value: string; label: string };
export type UiControl =
  | { kind: 'select'; label: string; value: string; options: UiOption[]; disabled: boolean }
  | { kind: 'view'; label: string; pressed: boolean };
export type UiAutomationReport = {
  request: number; ok: boolean; error?: string; window: string; panel?: string;
  applied: string[]; controls: UiControl[];
  action?: string; state?: unknown;
};

const MAX_CHOICES = 16, MAX_TEXT = 200, MAX_ACTION_ARGS = 256 * 1024;
const TOOL = /^[a-z][a-z0-9_]{0,63}$/;
const text = (value: unknown): string | undefined =>
  typeof value === 'string' && value.trim() && value.length <= MAX_TEXT ? value.trim() : undefined;

/** Validate the host payload; null rejects it. */
export function parseUiAutomation(payload: unknown): UiAutomationRequest | null {
  if (!payload || typeof payload !== 'object') return null;
  const p = payload as Record<string, unknown>;
  if (typeof p.request !== 'number' || !Number.isInteger(p.request) || p.request < 1) return null;
  const out: UiAutomationRequest = { request: p.request };
  for (const key of ['panel', 'view', 'model'] as const) {
    if (p[key] === undefined) continue;
    const value = text(p[key]);
    if (!value) return null;
    out[key] = value;
  }
  if (p.choose !== undefined) {
    if (!Array.isArray(p.choose) || p.choose.length > MAX_CHOICES) return null;
    const choose: UiChoice[] = [];
    for (const row of p.choose) {
      const label = text(row?.label), value = typeof row?.value === 'string' && row.value.length <= MAX_TEXT ? row.value : undefined;
      if (!label || value === undefined) return null;
      choose.push({ label, value });
    }
    out.choose = choose;
  }
  if (p.action !== undefined) {
    const a = p.action as Record<string, unknown> | null;
    if (!a || typeof a !== 'object' || typeof a.tool !== 'string' || !TOOL.test(a.tool)) return null;
    const args = a.args === undefined ? {} : a.args;
    if (!args || typeof args !== 'object' || Array.isArray(args) || JSON.stringify(args).length > MAX_ACTION_ARGS) return null;
    out.action = { tool: a.tool, args: args as Record<string, unknown> };
  }
  return out;
}

// ---------------------------------------------------------------- panel actions
/** Runs one agent tool inside a mounted panel; resolves with the state to report, throws to refuse. */
export type UiActionHandler = (args: Record<string, unknown>) => Promise<unknown> | unknown;
const actionHandlers = new Map<string, UiActionHandler>();
/** A mounted panel serves `tool`; returns the unregister function for its cleanup. */
export function registerUiAction(tool: string, handler: UiActionHandler): () => void {
  actionHandlers.set(tool, handler);
  return () => { if (actionHandlers.get(tool) === handler) actionHandlers.delete(tool); };
}
export const uiActionHandler = (tool: string) => actionHandlers.get(tool);

export const normalizeName = (name: string) => name.replace(/\s+/g, ' ').trim().toLowerCase();
export const sameName = (candidate: string, wanted: string) => normalizeName(candidate) === normalizeName(wanted);
/** Dropdown names the `model` shorthand accepts (Workbench "Model", Graph "Model asset"). */
export const isModelDropdown = (name: string) => /^model( asset)?$/.test(normalizeName(name));

/** The option to choose: exact value first, then visible text. */
export function pickOption(options: UiOption[], wanted: string): string | null {
  const byValue = options.find(o => o.value === wanted);
  if (byValue) return byValue.value;
  const byLabel = options.find(o => sameName(o.label, wanted));
  return byLabel ? byLabel.value : null;
}

// ---------------------------------------------------------------- DOM

const visible = (el: Element) => el.getClientRects().length > 0 && !el.closest('[hidden]');

export function accessibleName(el: Element): string {
  const aria = el.getAttribute('aria-label');
  if (aria?.trim()) return aria.trim();
  const by = el.getAttribute('aria-labelledby');
  if (by) {
    const joined = by.split(/\s+/).map(id => el.ownerDocument.getElementById(id)?.textContent ?? '').join(' ').trim();
    if (joined) return joined;
  }
  const labels = (el as HTMLSelectElement).labels;
  if (labels?.length) return (labels[0].textContent ?? '').trim();
  return (el.getAttribute('title') ?? el.textContent ?? '').replace(/\s+/g, ' ').trim();
}

/** The panel body that is showing `panel` in this window, or null. */
export function panelRoot(panel: string): HTMLElement | null {
  for (const body of document.querySelectorAll<HTMLElement>('[role="tabpanel"][data-panel]'))
    if (body.dataset.panel === panel) return body;
  return null;
}

function selects(root: ParentNode) {
  return [...root.querySelectorAll<HTMLSelectElement>('select')].filter(visible);
}
function views(root: ParentNode) {
  return [...root.querySelectorAll<HTMLElement>('[role="tab"], button[aria-pressed]')].filter(visible);
}

export function collectControls(root: ParentNode): UiControl[] {
  const out: UiControl[] = [];
  for (const el of selects(root))
    out.push({ kind: 'select', label: accessibleName(el), value: el.value, disabled: el.disabled,
      options: [...el.options].map(o => ({ value: o.value, label: (o.textContent ?? '').trim() })) });
  for (const el of views(root))
    out.push({ kind: 'view', label: accessibleName(el),
      pressed: el.getAttribute('aria-selected') === 'true' || el.getAttribute('aria-pressed') === 'true' });
  return out;
}

/** Set a React-controlled <select> the way a user choice does (native setter + change event). */
export function chooseIn(el: HTMLSelectElement, value: string) {
  if (el.value === value) return;
  const setter = Object.getOwnPropertyDescriptor(HTMLSelectElement.prototype, 'value')?.set;
  if (setter) setter.call(el, value); else el.value = value;
  el.dispatchEvent(new Event('input', { bubbles: true }));
  el.dispatchEvent(new Event('change', { bubbles: true }));
}

const sleep = (ms: number) => new Promise(resolve => setTimeout(resolve, ms));
async function waitFor<T>(find: () => T | null | undefined, ms: number): Promise<T | null> {
  const end = Date.now() + ms;
  for (;;) {
    const found = find();
    if (found) return found;
    if (Date.now() >= end) return null;
    await sleep(50);
  }
}

export type UiAutomationHost = {
  window: string;
  /** Open/activate the panel in this window; false: another window owns it. */
  showPanel: (panel: string) => boolean;
};

/** Run one request in this window. Returns null when this window does not own the request. */
export async function runUiAutomation(req: UiAutomationRequest, host: UiAutomationHost, waitMs = 5000): Promise<UiAutomationReport | null> {
  const applied: string[] = [];
  const report = (root: ParentNode | null, error?: string): UiAutomationReport =>
    ({ request: req.request, ok: !error, ...(error ? { error } : {}), window: host.window, panel: req.panel, applied,
       controls: root ? collectControls(root) : [] });
  let root: ParentNode = document;
  if (req.panel) {
    if (!host.showPanel(req.panel)) return null;
    const body = await waitFor(() => panelRoot(req.panel!), waitMs);
    if (!body) return report(null, `Panel ${req.panel} did not open`);
    root = body;
    applied.push('panel');
  }
  if (req.view) {
    const view = await waitFor(() => views(root).find(el => sameName(accessibleName(el), req.view!)), waitMs);
    if (!view) return report(root, `No view "${req.view}" in ${req.panel ?? 'Studio'}`);
    const pressed = view.getAttribute('aria-selected') === 'true' || view.getAttribute('aria-pressed') === 'true';
    if (!pressed) view.click();
    applied.push('view');
    await sleep(0);
  }
  const choices: UiChoice[] = [...(req.model ? [{ label: '\u0000model', value: req.model }] : []), ...(req.choose ?? [])];
  for (const choice of choices) {
    const model = choice.label === '\u0000model';
    const shown = model ? 'Model' : choice.label;
    // Options of a model list arrive asynchronously; wait for the option, not only the dropdown.
    const found = await waitFor(() => {
      for (const el of selects(root)) {
        const name = accessibleName(el);
        if (!(model ? isModelDropdown(name) : sameName(name, choice.label))) continue;
        const value = pickOption([...el.options].map(o => ({ value: o.value, label: (o.textContent ?? '').trim() })), choice.value);
        if (value !== null && !el.disabled) return { el, value };
      }
      return null;
    }, waitMs);
    if (!found) return report(root, `No enabled dropdown "${shown}" with option "${choice.value}"`);
    chooseIn(found.el, found.value);
    applied.push(model ? 'model' : 'choose:' + choice.label);
    await sleep(0);
  }
  let state: unknown;
  if (req.action) {
    const { tool, args } = req.action;
    // The panel registers its handler when it mounts; wait for it like for a dropdown.
    const handler = await waitFor(() => uiActionHandler(tool), waitMs);
    if (!handler) return report(root, `No ${tool} handler in ${req.panel ?? 'Studio'}`);
    try { state = await handler(args); }
    catch (e) { return { ...report(root, e instanceof Error ? e.message : String(e)), action: tool }; }
    applied.push('action:' + tool);
  }
  await sleep(50); // let React commit before the controls are read back
  return { ...report(root), ...(req.action ? { action: req.action.tool, state } : {}) };
}
