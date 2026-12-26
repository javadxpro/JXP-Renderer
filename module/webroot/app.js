/* JXP-Renderer WebUI front-end. No framework, no network — talks to backend.php. */
'use strict';

const API = 'backend.php';
let state = { targets: [], global_enabled: true, daemon: false };
let saveTimers = {};

const $ = (id) => document.getElementById(id);

function esc(s) {
  return String(s).replace(/[&<>"']/g, (c) => (
    { '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[c]
  ));
}

function toast(msg, isErr) {
  const t = $('toast');
  t.textContent = msg;
  t.className = 'toast' + (isErr ? ' err' : '');
  clearTimeout(t._h);
  t._h = setTimeout(() => t.classList.add('hidden'), 2200);
}

async function api(params) {
  const body = new URLSearchParams(params);
  const res = await fetch(API, {
    method: 'POST',
    headers: { 'Content-Type': 'application/x-www-form-urlencoded' },
    body: body.toString(),
  });
  return res.json();
}

/* ------------------------------------------------------------------ render */
function renderStatus() {
  $('statusdot').className = 'statusdot' + (state.daemon ? ' on' : '');
  $('daemonline').textContent = state.daemon ? 'daemon: running' : 'daemon: not running';
  $('globalToggle').checked = !!state.global_enabled;
}

function featureBlock(pkg, key, label, on, value, min, max, step, unit) {
  const idOn  = `on-${key}-${pkg}`;
  const idVal = `val-${key}-${pkg}`;
  return `
  <div class="feat">
    <div class="feathead">
      <span class="featname">${label}</span>
      <label class="switch sm">
        <input type="checkbox" id="${idOn}" data-pkg="${esc(pkg)}" data-feat="${key}" class="feat-toggle" ${on ? 'checked' : ''}>
        <span class="slider"></span>
      </label>
    </div>
    <div class="ctrl">
      <input type="range" id="${idVal}" data-pkg="${esc(pkg)}" data-feat="${key}"
             min="${min}" max="${max}" step="${step}" value="${value}" ${on ? '' : 'disabled'}>
      <span class="val" id="out-${key}-${pkg}">${value}${unit}</span>
    </div>
  </div>`;
}

function renderTargets() {
  const host = $('targets');
  if (!state.targets.length) {
    host.innerHTML = '<div class="card"><div class="empty">No targets yet.<br>Add a package name above to inject the shim into that app.</div></div>';
    return;
  }
  let html = '<div class="targets-h">Targets</div>';
  for (const t of state.targets) {
    html += `
    <div class="target" id="t-${esc(t.pkg)}">
      <div class="row between">
        <span class="pkg">${esc(t.pkg)}</span>
        <span class="badge ${t.enabled ? 'on' : 'off'}">${t.enabled ? 'active' : 'off'}</span>
      </div>
      <div class="row gap">
        <button class="btn ghost" data-act="reinject" data-pkg="${esc(t.pkg)}">Re-inject</button>
        <button class="btn ghost" data-act="remove" data-pkg="${esc(t.pkg)}">Remove shim</button>
        <button class="btn danger" data-act="delete" data-pkg="${esc(t.pkg)}">Delete target</button>
      </div>
      ${featureBlock(t.pkg, 'fps', 'Frame pacing', t.fps_on, t.target_fps, 30, 120, 1, ' fps')}
      ${featureBlock(t.pkg, 'scale', 'Resolution scale', t.scale_on, t.scale, 0.25, 1.0, 0.05, '×')}
      ${featureBlock(t.pkg, 'sharpen', 'Sharpen (experimental)', t.sharpen_on, t.sharpen, 0, 1, 0.05, '')}
    </div>`;
  }
  host.innerHTML = html;
  bindTargetEvents();
}

function bindTargetEvents() {
  document.querySelectorAll('.feat-toggle').forEach((el) => {
    el.addEventListener('change', () => {
      const pkg = el.dataset.pkg, feat = el.dataset.feat, on = el.checked;
      const range = $(`val-${feat}-${pkg}`);
      if (range) range.disabled = !on;
      if (!on) { disableFeature(pkg, feat); return; }
      enableFeature(pkg, feat, range ? range.value : null);
    });
  });
  document.querySelectorAll('input[type=range][data-feat]').forEach((el) => {
    el.addEventListener('input', () => {
      const pkg = el.dataset.pkg, feat = el.dataset.feat;
      const unit = feat === 'fps' ? ' fps' : (feat === 'scale' ? '×' : '');
      $(`out-${feat}-${pkg}`).textContent = el.value + unit;
    });
    el.addEventListener('change', () => {
      const pkg = el.dataset.pkg, feat = el.dataset.feat, val = el.value;
      clearTimeout(saveTimers[feat + pkg]);
      saveTimers[feat + pkg] = setTimeout(() => setFeatureValue(pkg, feat, val), 220);
    });
  });
  document.querySelectorAll('button[data-act]').forEach((b) => {
    b.addEventListener('click', () => targetAction(b.dataset.act, b.dataset.pkg));
  });
}

/* ------------------------------------------------------------------ actions */
async function enableFeature(pkg, feat, val) {
  let r;
  if (feat === 'fps')     r = await api({ action: 'setfps', pkg, fps: val || 60 });
  if (feat === 'scale')   r = await api({ action: 'setscale', pkg, scale: val || 0.75 });
  if (feat === 'sharpen') r = await api({ action: 'setsharpen', pkg, sharpen: val || 0.4 });
  if (r && r.ok) toast('applied');
  else toast('failed: ' + ((r && (r.error || r.reply)) || '?'), true);
  refresh();
}

async function disableFeature(pkg, feat) {
  /* Feature toggles are independent flags in the config; write the whole
     config back so the disabled flag persists. */
  const st = await api({ action: 'config' });
  if (!st.ok) return toast('cannot read config', true);
  const cfg = st.config;
  if (cfg.targets && cfg.targets[pkg]) {
    const t = cfg.targets[pkg];
    if (feat === 'fps' && t.frame_pacing) t.frame_pacing.enabled = false;
    if (feat === 'scale' && t.resolution_scale) t.resolution_scale.enabled = false;
    if (feat === 'sharpen' && t.postfx) t.postfx.enabled = false;
  }
  const r = await api({ action: 'setcfg', config: JSON.stringify(cfg) });
  toast(r.ok ? 'disabled' : 'failed', !r.ok);
  refresh();
}

async function setFeatureValue(pkg, feat, val) {
  let r;
  if (feat === 'fps')     r = await api({ action: 'setfps', pkg, fps: val });
  if (feat === 'scale')   r = await api({ action: 'setscale', pkg, scale: val });
  if (feat === 'sharpen') r = await api({ action: 'setsharpen', pkg, sharpen: val });
  if (r && r.ok) toast('saved'); else toast('failed', true);
}

async function targetAction(act, pkg) {
  if (act === 'reinject') {
    const r = await api({ action: 'inject', pkg });
    toast(r.ok ? 'injected' : (r.output || 'failed'), !r.ok);
  } else if (act === 'remove') {
    const r = await api({ action: 'remove', pkg });
    toast(r.ok ? 'shim removed' : (r.output || 'failed'), !r.ok);
  } else if (act === 'delete') {
    if (!confirm(`Delete all settings for ${pkg}?`)) return;
    const r = await api({ action: 'reset', pkg });
    toast(r.ok ? 'deleted' : 'failed', !r.ok);
  }
  refresh();
}

/* ------------------------------------------------------------------ loading */
async function refresh() {
  try {
    const st = await api({ action: 'status' });
    if (!st.ok) { toast(st.error || 'backend error', true); return; }
    state = st;
    renderStatus();
    renderTargets();
  } catch (e) {
    toast('backend unreachable', true);
  }
}

async function loadPackages() {
  const r = await api({ action: 'packages' });
  const list = (r && r.packages) || [];
  const dl = $('pkgList');
  dl.innerHTML = list.map((p) => `<option value="${esc(p)}"></option>`).join('');
  $('pkgHint').textContent = list.length
    ? `${list.length} installed packages — start typing to filter`
    : 'Package list unavailable (daemon not running?)';
}

/* ------------------------------------------------------------------- wiring */
$('globalToggle').addEventListener('change', async (e) => {
  const r = await api({ action: 'global', on: e.target.checked ? '1' : '0' });
  toast(r.ok ? (e.target.checked ? 'renderer on' : 'renderer off') : 'failed', !r.ok);
  refresh();
});

$('btnAdd').addEventListener('click', async () => {
  const pkg = $('pkgInput').value.trim();
  if (!pkg) return toast('enter a package name', true);
  if (!/^[A-Za-z0-9._]+$/.test(pkg)) return toast('invalid package name', true);
  const r = await api({ action: 'enable', pkg });
  if (r.ok) { toast('enabled + injected'); $('pkgInput').value = ''; refresh(); }
  else toast('failed: ' + (r.reply || r.error || '?'), true);
});

$('pkgInput').addEventListener('keydown', (e) => { if (e.key === 'Enter') $('btnAdd').click(); });

$('btnRestart').addEventListener('click', async () => {
  const r = await api({ action: 'service', op: 'restart' });
  toast(r.ok ? 'daemon restarted' : 'failed', !r.ok);
  setTimeout(refresh, 500);
});

$('btnLog').addEventListener('click', async () => {
  const m = $('modal');
  if (!m.classList.contains('hidden')) { m.classList.add('hidden'); return; }
  const r = await api({ action: 'log', n: 120 });
  m.textContent = r.log || '(no log)';
  m.classList.remove('hidden');
});

$('btnConfig').addEventListener('click', async () => {
  const m = $('modal');
  if (!m.classList.contains('hidden')) { m.classList.add('hidden'); return; }
  const r = await api({ action: 'config' });
  m.textContent = JSON.stringify(r.config, null, 2);
  m.classList.remove('hidden');
});

$('modal').addEventListener('click', () => $('modal').classList.add('hidden'));

refresh();
loadPackages();
setInterval(refresh, 6000);
