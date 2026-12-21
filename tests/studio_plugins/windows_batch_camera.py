"""Measure native Effects camera movement on a disposable Road Circuit copy."""

# Only fixture setup uses DOM controls. Camera actions use native desktop input.
WIDGETS = """
if (args.action === 'camera') {
  const q = s => document.querySelector('.effects-files ' + s);
  const button = name => [...document.querySelectorAll('.effects-files button')]
    .find(el => el.textContent.trim() === name);
  if (!window.__cameraProbe) {
    const probe = window.__cameraProbe = {sequence: 0};
    // Count only the fixture's navigation events, never capture user text.
    probe.arrows = probe.routed = probe.extended = 0;
    window.addEventListener('keydown', e => {
      if (!e.isTrusted || e.key !== 'ArrowRight') return;
      ++probe.arrows;
      if (e.code === 'ArrowRight') ++probe.extended;
      if (e.target === button('Reset camera')) ++probe.routed;
    }, true);
    const receive = window.__aiverseReceive;
    window.__aiverseReceive = message => {
      const r = message?.result;
      if (r && [r.yaw,r.pitch,r.distance,r.particles].every(Number.isFinite)) {
        Object.assign(probe, {yaw:r.yaw, pitch:r.pitch, distance:r.distance});
        ++probe.sequence;
      }
      return receive(message);
    };
  }
  const select = q('select');
  if (args.command === 'load' && select?.querySelector('option[value="qa_modules"]')
      && select.value !== 'qa_modules') {
    Object.getOwnPropertyDescriptor(HTMLSelectElement.prototype,'value').set.call(select,'qa_modules');
    select.dispatchEvent(new Event('change',{bubbles:true}));
  }
  if (args.command === 'open') button('Preview effect')?.click();
  const reset = button('Reset camera');
  const surface = q('[aria-label="Effect particle preview"]');
  if (args.command === 'scroll') surface?.scrollIntoView({block:'center'});
  function center(el) {
    if (!el) return null;
    const r = el.getBoundingClientRect();
    return [r.x + r.width/2, r.y + r.height/2];
  }
  return {...window.__cameraProbe, width:innerWidth, height:innerHeight,
    loaded:select?.value === 'qa_modules' && !!q('.effects-emitters'),
    pageFocus:document.hasFocus(), focused:!!reset && document.activeElement === reset,
    surface:center(surface), button:center(reset)};
}
"""


def prepare(project):
    path = project / 'fx/qa_modules.json'
    path.parent.mkdir(exist_ok=True)
    with path.open('x') as file:
        file.write('{"emitters":[{"burst":5,"texture":"builtin:soft"}]}')


def point(state, name, width, height):
    x, y = state[name]
    assert 0 < x < state['width'] and 0 < y < state['height']
    assert abs(width / state['width'] - height / state['height']) < .02
    return round(x * width / state['width']), round(y * height / state['height'])


def check(call, until, desktop, project):
    source = project / 'fx/qa_modules.json'
    original = source.read_bytes()
    call('editor_ui', panel='effects')

    def read(command=''):
        return call('reviewer_controls', action='camera', command=command)

    def wait(predicate, label):
        def probe():
            state = read()
            return state if predicate(state) else None
        try:
            return until(probe, label)
        except RuntimeError:
            state = read()
            print('Effects input', {k:state.get(k) for k in ('sequence','focused','pageFocus','arrows','routed','extended','yaw','pitch','distance')}, flush=True)
            raise

    until(lambda: read('load')['loaded'], 'Effects fixture')
    read('open')
    wait(lambda s: s['surface'] and s['button'], 'Effects viewport')
    read('scroll')
    start = wait(lambda s: s['sequence'] >= 2, 'native Effects camera samples')
    root = desktop.root
    x, y = point(start, 'surface', *desktop.size(root))
    desktop.mouse(root, (x, y), (x + 30, y + 14))
    moved = wait(lambda s: s['yaw'] < start['yaw'] - .1 and s['pitch'] > start['pitch'] + .05,
                 'Effects mouse orbit')
    desktop.wheel_up((x, y))
    zoom = wait(lambda s: s['distance'] < moved['distance'], 'Effects wheel zoom')
    desktop.mouse(root, point(zoom, 'button', *desktop.size(root)))
    wait(lambda s: s['pageFocus'] and s['focused'] and abs(s['distance'] - 10) < .001, 'Effects reset')
    desktop.key(0x27)
    wait(lambda s: abs(s['yaw'] - .48) < .001, 'Effects right arrow')
    desktop.key(0x26)
    wait(lambda s: abs(s['pitch'] - .54) < .001, 'Effects up arrow')
    desktop.key(0xBB)
    wait(lambda s: abs(s['distance'] - 9) < .001, 'Effects keyboard zoom')
    desktop.key(0x09)
    blurred = wait(lambda s: not s['focused'], 'Effects Tab')
    desktop.key(0x27)
    final = wait(lambda s: s['sequence'] >= blurred['sequence'] + 2, 'post-blur samples')
    assert abs(final['yaw'] - .48) < .001
    assert source.read_bytes() == original
    print('PASS Effects mouse orbit, wheel, reset, arrow keys, zoom, blur and unchanged source')
