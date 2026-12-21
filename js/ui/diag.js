// SPDX-License-Identifier: GPL-3.0-or-later
// Bench → Run diagnostics: the standard set of checks, in order, on whatever is connected, with a verdict per step and a
// report in tools/hw_smoke.py's --report shape (one template: the one on the board), so a tester's file goes through
// session_close.py like a bench run's. The page-side twin of hw_smoke's identify → banner → bench phases; what a browser
// cannot do — see the SSID or the BLE beacon from a second radio — is said on the card, not pretended.
import { h, badge } from './dom.js';
import { download, fleet } from '../model/profiles.js';
import { bleMac } from '../model/netschema.js';
import { name as nameOnAir } from '../model/sheet.js';

let app, notify;
export function init(a, onChange) { app = a; notify = onChange || (() => {}); app.benchDiag = state; }

const state = { running: false, steps: [], report: null, started: 0, cancel: false };
export const diag = state;

const PLACEHOLDERS = /N0CALL|YOUR ?CALL/i;   // what the firmware itself treats as "unset"
/** The device the bench talks to: the PicoFox's bench is its serial console (a side device when the drive is open). */
const dev = () => (app.family === 'foxlib-c' && app.transport !== 'console' ? app.consoleDevice() : app.device);
const ready = () => (app.family === 'foxlib-c' && app.transport !== 'console' ? !!app.consoleDevice() : app.connected && (app.device.kind === 'demo' || !!app.onBoard.foxlibVersion));
const sleep = ms => new Promise(r => setTimeout(r, ms));

/** The banner the fox prints after the step's restart/reload, or null after `ms`. */
async function nextBanner(after, ms) {
  const t0 = Date.now();
  while (Date.now() - t0 < ms) { if (app.lastBanner && app.lastBanner !== after) return app.lastBanner; await sleep(200); }
  return null;
}

/** Make the fox print a fresh banner: a REPL fox is soft-rebooted (the reply is its boot log), a console-configured
 *  fox and the PicoFox console take `reload`. Returns the banner or null. */
async function freshBanner() {
  const before = app.lastBanner;
  if (app.family === 'foxlib-c') {
    try { await dev().bench('reload'); } catch (e) { throw new Error('reload refused: ' + (e.message || e)); }
    return nextBanner(before, 15000);
  }
  const b = await app.restartFox();
  return b || nextBanner(before, 15000);
}

/** The steps, each returning { ok: true | false | null, text, data? }. null is a skip with its reason in text. */
function steps() {
  const net = app.isNet, c = app.family === 'foxlib-c', picofox = c && app.transport !== 'console';
  const caps = new Set(app.template?.capabilities || []);
  const list = [];
  list.push({ id: 'identify', label: 'Identify', run: async () => {
    // a fresh read, not what connect cached: files, fox.json, firmware (a REPL fox is interrupted; the last step restarts it)
    if (app.transport === 'console') await app.readConsole(); else if (!picofox) await app.readBoard();
    const ob = app.onBoard, fw = ob.foxlibVersion || '';
    const site = c ? null : app.catalog.foxlibVersion;
    const stale = site && fw && fw !== site ? ` (this site ships ${site})` : '';
    return { ok: !!fw, data: { board: app.info?.boardId, uid: app.info?.uid, firmware: fw },
      text: fw ? `${app.info?.boardId || '?'} · uid ${app.info?.uid || '?'} · ${c ? 'foxlib-' + fw : 'foxlib ' + fw}${stale}` : `${app.info?.boardId || '?'}: no fox firmware answered (deploy first)` };
  } });
  list.push({ id: 'files', label: 'Files on the fox', run: async () => {
    const ob = app.onBoard, names = Object.keys(ob.files || {});
    const missing = ob.foxlibMissing || [];
    if (!names.length && !ob.cfg) return { ok: null, text: c ? 'no files yet: the fox runs its compiled-in defaults until one is deployed' : 'nothing read from the board' };
    const text = `${names.length} file(s): ${names.slice(0, 8).join(', ')}${names.length > 8 ? ', …' : ''}` + (missing.length ? ` — foxlib incomplete: ${missing.join(', ')}` : '');
    return { ok: !missing.length && (c || names.includes('code.py') || ob.cfg != null), text, data: { files: names } };
  } });
  list.push({ id: 'config', label: 'fox.json', run: async () => {
    const ob = app.onBoard;
    if (ob.raw && !ob.cfg) return { ok: false, text: 'fox.json on the fox is not valid JSON: it runs defaults.json (cfg=default in the banner)' };
    if (!ob.cfg) return { ok: null, text: c ? 'no fox.json: compiled-in defaults (callsign unset, so the fox stays silent)' : 'no fox.json on the board' };
    const t = (ob.cfg.template || '').split('/')[0], call = ob.cfg.id?.callmessage || '';
    const known = !!app.catalog.templates[t];
    const callOk = !!call && !PLACEHOLDERS.test(call);
    return { ok: known && callOk, data: { template: t, callsign: call },
      text: `template ${t || '?'}${known ? '' : ' (not in this catalog)'} · callsign ${call ? `"${call}"` : 'unset'}${call && !callOk ? ' — a placeholder: the fox stays silent' : ''}${net ? ` · ${ob.cfg.net?.kind || '?'} "${nameOnAir(ob.cfg)}"` : ''}` };
  } });
  list.push({ id: 'banner', label: 'Boot banner', run: async () => {
    const b = await freshBanner();
    if (!b) return { ok: false, text: 'no FOX banner within 15 s of the restart' };
    const cfgOk = b.cfg === 'ok' || ((b.cfg || '').startsWith('partial(') && c);   // the C firmware reports a feature section it has not built as partial and runs without it
    const radioOk = b.radio === 'ok';
    const idOk = b.id === 'set';
    const why = [!cfgOk ? `cfg=${b.cfg}` : '', !radioOk ? `radio=${b.radio}` : '', !idOk ? 'callsign unset' : ''].filter(Boolean).join(', ');
    return { ok: cfgOk && radioOk && idOk, data: { banner: b._raw, cfg: b.cfg, radio: b.radio, id: b.id, mem: b.mem },
      text: `${b.template} · cfg=${b.cfg} radio=${b.radio} id=${b.id}${b.mem ? ' · mem=' + b.mem : ''}${why ? ' — ' + why : ''}` };
  } });
  if (!picofox) list.push({ id: 'health', label: 'Board health', run: async () => {
    const hjson = await dev().bench('health', { net });
    const d = JSON.parse(hjson);
    return { ok: !d.fatal, data: d, text: `free ${d.free} → ${d.after_import} after import (${d.import_s} s) → ${d.with_fox} B with the fox · foxlib ${d.foxlib}${d.fatal ? ' · fox not usable: ' + d.fatal : ''}` };
  } });
  else list.push({ id: 'status', label: 'Status', run: async () => {
    const s = await dev().bench('status');
    const rev = s.match(/revision=(\S+)/)?.[1], si = s.match(/si5351=(\S+)/)?.[1], errs = s.match(/i2c_errors=(\d+)/)?.[1];
    return { ok: si === 'ok' && (!errs || +errs === 0), data: { status: s }, text: `rev ${rev || '?'} · si5351=${si || '?'}${errs ? ' · i2c errors ' + errs : ''}` };
  } });
  if (caps.has('rssi')) list.push({ id: 'scan', label: net ? 'Scan' : 'Receive / RSSI', run: async () => {
    const r = await dev().bench('rssi', { net });
    return { ok: !!String(r).trim(), data: { rssi: String(r) }, text: String(r).slice(0, 160) };
  } });
  if (caps.has('keytest')) list.push({ id: 'key', label: net ? 'Radio up (2 s)' : 'Key (2 s)', run: async () => {
    const out = String(await dev().bench('key', { seconds: 2, net }));
    const [line, ...notes] = out.split('; note: ');
    const ok = line.startsWith('ok');
    let text = ok ? (net ? `on the air for 2 s as "${nameOnAir(app.onBoard.cfg || app.cfg)}" — verify on a phone or a second radio; a browser cannot see it` : 'keyed 2 s — a receiver on the fox frequency hears a carrier; the page cannot') : line;
    const got = line.match(/\(([0-9A-Fa-f:?]+)\) for [0-9.]+ s/)?.[1]?.toUpperCase();
    const cfg = app.onBoard.cfg || app.cfg;
    const want = net && cfg.net?.mac ? (cfg.net.kind === 'ble' ? bleMac(cfg.net.mac) : cfg.net.mac).toUpperCase() : null;
    if (got && want && got !== want) text += ` · on the air as ${got}, fox.json asked for ${want} (bench-runbook Q12)`;
    if (notes.length) text += ' · radio: ' + notes.join('; ');
    return { ok, data: { key: line, mac_on_air: got || null, notes }, text };
  } });
  if (caps.has('batt') && (app.cfg.pins?.batt_sense || picofox)) list.push({ id: 'batt', label: 'Battery', run: async () => {
    const v = String(await dev().bench('batt'));
    return { ok: v !== 'None' && !!v, data: { batt: v }, text: picofox ? v : `${v} V` };
  } });
  list.push({ id: 'restart', label: 'Fox running again', run: async () => {
    const b = await freshBanner();
    return { ok: !!b, data: { banner: b?._raw }, text: b ? `back with ${b.template} · cfg=${b.cfg} radio=${b.radio}` : 'no banner after the restart — power-cycle the board' };
  } });
  return list;
}

export async function run() {
  if (state.running || !ready()) return;
  state.running = true; state.cancel = false; state.started = Date.now(); state.report = null;
  const list = steps();
  state.steps = list.map(s => ({ id: s.id, label: s.label, status: 'pending', text: '' }));
  notify();
  app.console.line('diagnostics: ' + list.length + ' steps', 'dim');
  for (let i = 0; i < list.length; i++) {
    if (state.cancel) { state.steps[i].status = 'skip'; state.steps[i].text = 'cancelled'; continue; }
    const st = state.steps[i]; st.status = 'running'; notify();
    try {
      const r = await list[i].run();
      st.status = r.ok === null ? 'skip' : r.ok ? 'pass' : 'fail'; st.text = r.text; st.data = r.data;
    } catch (e) { st.status = 'fail'; st.text = String(e.message || e); }
    app.console.line(`diagnostics · ${st.label}: ${st.status} — ${st.text}`, st.status === 'fail' ? 'err' : 'dim');
    notify();
  }
  state.report = buildReport();
  state.running = false;
  const failed = state.steps.filter(s => s.status === 'fail').map(s => s.label);
  fleet.append({ board_number: '', uid: app.info?.uid || '', board: app.boardId, action: 'diag', template: state.report.template || '', profile: '', callsign: '', freq: '', power: '', seed: '',
    result: failed.length ? `${failed.length} failed` : 'ok', notes: failed.length ? 'failed: ' + failed.join(', ') : `${state.steps.filter(s => s.status === 'pass').length} passed, ${state.steps.filter(s => s.status === 'skip').length} skipped` });
  app.changed('diag'); notify();
}
export function cancel() { state.cancel = true; }

/** The report, in hw_smoke's --report shape: the template on the board is the one entry under templates, with the same
 *  keys the script writes (banner, mem_free, health, rssi, key, mac_on_air, ok); the steps alongside for a reader. */
function buildReport() {
  const by = Object.fromEntries(state.steps.map(s => [s.id, s]));
  const d = id => by[id]?.data || {};
  const t = d('config').template || app.onBoard.template || app.templateId || '?';
  const failed = state.steps.some(s => s.status === 'fail');
  const fw = app.onBoard.foxlibVersion || '';
  return {
    generated: new Date().toISOString().slice(0, 19), source: 'page diagnostics', page: app.version,
    board_id: app.info?.boardId || app.boardId, uid: app.info?.uid || '', circuitpython: app.family === 'foxlib-c' ? 'none (foxlib-c)' : (app.info?.cpVersion || '?'),
    cp_version: app.family === 'foxlib-c' ? 'none (foxlib-c)' : (app.info?.cpVersion || '?'),
    foxlib: fw,   // a foxlib-c fox's banner already says c-<version> call: d('config').callsign || '', freq: null, module: app.moduleId || null, sniffer: 'not used',
    template: t,
    templates: { [t]: {
      template_version: app.catalog.templates[t]?.version, banner: d('banner').banner || null, mem_free: d('banner').mem ?? null,
      health: d('health').free != null ? d('health') : undefined, rssi: d('scan').rssi ?? null, key: d('key').key ?? null, mac_on_air: d('key').mac_on_air ?? null,
      batt_v: d('batt').batt ?? undefined, status: d('status').status ?? undefined, ok: !failed,
      steps: state.steps.map(s => ({ step: s.id, status: s.status, text: s.text })),
    } },
    on_air_verified: false,   // a browser cannot see the beacon: --payload on the bench script, or a phone, says so
  };
}

export function card() {
  if (app.family === 'drive') return null;
  const ok = ready();
  const icon = { pending: '·', running: '…', pass: '✓', fail: '✗', skip: '–' };
  const cls = { pass: 'ok', fail: 'err', skip: 'info', running: 'warn', pending: '' };
  const fails = state.steps.filter(s => s.status === 'fail').length;
  return h('div.card', {}, h('h3', {}, 'Run diagnostics ',
      state.steps.length && !state.running ? badge(fails ? `${fails} failed` : 'all passed', fails ? 'err' : 'ok') : null),
    h('p.hint', {}, 'The standard set, in order: who the board is, its files and fox.json, a fresh boot banner, health, a scan, a two-second ',
      app.isNet ? 'radio-up' : 'key', ', and the fox running again. Each step passes, fails or is skipped with the reason, and the report is the bench script\'s shape (',
      h('code', {}, 'tools/session_close.py'), ' reads it). What a browser cannot check is said, not guessed: that the beacon or carrier is really there takes a second device or ', h('code', {}, 'hw_smoke.py --payload'), '.'),
    h('div.tools', {},
      h('button.btn.primary', { disabled: !ok || state.running, onclick: () => run() }, state.running ? 'Running…' : 'Run diagnostics'),
      state.running ? h('button.btn.small', { onclick: () => cancel() }, 'Stop after this step') : null,
      state.report ? h('button.btn.small', { onclick: () => download(`diag-${(app.info?.boardId || app.boardId)}-${(app.info?.uid || 'fox').slice(-6)}-${state.report.generated.slice(0, 10)}.json`, JSON.stringify(state.report, null, 1), 'application/json') }, 'Download report') : null,
      !ok && !state.running ? h('span.hint', {}, app.connected ? 'deploy the fox firmware first' : 'connect a board (or the demo)') : null),
    state.steps.length ? h('ol.diag', { style: 'margin:10px 0 0;padding-left:0;list-style:none' },
      ...state.steps.map(s => h('li', { style: 'display:flex;gap:8px;align-items:baseline;padding:3px 0;border-top:1px solid var(--edge)' },
        badge(icon[s.status] + ' ' + s.label, cls[s.status]),
        h('span.hint', { style: 'flex:1' }, s.text || (s.status === 'running' ? 'working…' : ''))))) : null,
    state.report ? h('p.hint', {}, `Report: ${state.report.template} on ${state.report.board_id}, ${state.report.foxlib} — send the file with the hardware-log row request; on the bench, `,
      h('code', {}, `python3 tools/session_close.py <file> --page ${app.version}`), ' writes the row.') : null);
}

