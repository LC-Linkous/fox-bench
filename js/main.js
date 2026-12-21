// main.js — app state and wiring. Tabs live in js/ui/*.js and render from app.cfg.
// SPDX-License-Identifier: GPL-2.0-only
import { $, $$, setHandlerErrorReporter } from './ui/dom.js';
import { loadCatalog, loadDefaults } from './model/loaders.js';
import { mergeAndValidate, pageChecks } from './model/schema.js';
import { validate as netValidate, checks as netChecks } from './model/netschema.js';
import { parseBanner } from './device/device.js';
import { profiles, fleet } from './model/profiles.js';
import { resolve as resolveHandoff } from './model/handoff.js';
import { deployBlocker } from './model/transport.js';
import { foxlibcCompat } from './model/compat.js';
import { TABLE as MORSE } from './audio/morse.js';
import { hasWebSerial, SerialLink } from './device/serial-link.js';
import { ReplDevice } from './device/repl-device.js';
import { DemoDevice } from './device/demo-device.js';
import { DriveDevice, demoDrive, demoFoxbenchDrive } from './device/drive-device.js';
import { ConsoleDevice, demoConsole } from './device/console-device.js';
import { MemDirectoryHandle } from './device/memfs.js';
import { initConsole } from './ui/console.js';
import * as tabBoard from './ui/board.js';
import * as tabRadio from './ui/radio.js';
import * as tabBehavior from './ui/behavior.js';
import * as tabPlan from './ui/plan.js';
import * as tabId from './ui/id.js';
import * as tabPayload from './ui/payload.js';
import * as tabSchedule from './ui/schedule.js';
import * as tabDeploy from './ui/deploy.js';
import * as tabBench from './ui/bench.js';
import * as tabFleet from './ui/fleet.js';
import * as tabAbout from './ui/about.js';
import { state as flashState } from './ui/flash.js';

const KIND_LABEL = { fm: 'FM fox', net: 'Network fox', drive: 'PicoFox' };   // the kind badge in the top bar (body[data-kind] carries the colour)
const VERSION = '0.18.38';
/** Tab subtitles that read differently per device family (null = the page's original text). */
const LEDES = { drive: {
  board: 'Which fox is on the bench, open its USB drive (or use the simulated one). The vendor firmware stays; the page writes its files.',
  radio: 'Zone, attenuation and FM deviation for the SI5351 exciter the firmware drives. Nothing to wire.',
  behavior: 'The vendor firmware has one behaviour; this is where a board with several would choose.',
  plan: 'One frequency, checked against the limits the firmware itself enforces.',
  payload: 'What goes into audio.wav. Preview plays the same events the file will carry.',
  schedule: 'The firmware\'s duty cycle, drawn with the carrier offsets and power steps it adds by itself.',
  deploy: 'Render the four files, write them to the drive and read them back; then eject and power-cycle.',
}, 'foxlib-c': {
  board: 'Which fox is on the bench, open its FOXBENCH drive (or use the simulated one), or flash the fox-bench firmware onto it. Listen only shows its banner and log.',
  radio: 'Band, power and FM deviation for the SI5351 exciter the fox-bench firmware drives. Nothing to wire.',
  deploy: 'Write fox.json and defaults.json to the FOXBENCH drive; the fox reloads them by itself a second later and prints its banner on the serial port.',
  bench: 'Bench actions for this firmware go over its serial console (Listen only, then type key 2, tone 800 2, id, batt, status).',
} };
const TAB_ID = Math.random().toString(36).slice(2, 10);   // this page load, for the saved-form handoff between tabs
const TABS = {board: tabBoard, radio: tabRadio, behavior: tabBehavior, plan: tabPlan, id: tabId, payload: tabPayload, schedule: tabSchedule,
  deploy: tabDeploy, bench: tabBench, fleet: tabFleet, about: tabAbout};
const TAB_KEYS = {radio: ['radio', 'module', 'pins', 'net'], plan: ['plan'], id: ['id'],
  payload: ['payload', 'checkpoint', 'sense', 'stealth'], schedule: ['schedule']};

export const app = {
  version: VERSION,
  catalog: null,
  device: null, info: null,            // connected device and what connect() returned
  onBoard: { cfg: null, raw: null, foxlibVersion: '', foxlibMissing: [], foxlibComplete: false, files: {} },   // what was read from the board
  boardId: 'seeed_xiao_esp32c3', variantId: null, templateId: 'morse-songs', moduleId: 'sa868_vhf', region: 'US',
  defaults: null, cfg: null,           // template defaults for the board; the working config
  images: [],                           // sstv payload images
  issues: [], report: [], status: 'ok',
  console: null,
  listeners: new Set(),
  /** The selected target, merged with its hardware — for a chip target, with the selected variant's hardware. */
  get board() { const t = this.catalog.boards[this.boardId]; return t?.variantBoards && this.variantId && t.variantBoards[this.variantId] ? t.variantBoards[this.variantId] : t; },
  /** The chip target's variants (physical boards) in catalog order, or [] for a target that is one board. */
  get variants() { const t = this.catalog.boards[this.boardId]; return t?.variants ? t.variants.map(id => t.variantBoards[id]).filter(Boolean) : []; },
  /** Do this chip's variants differ in the pins a network fox uses? Decides whether the wiring card shows the board dropdown. */
  get variantsDifferInPins() { const ps = this.variants.map(v => JSON.stringify(this.netRolesOf(v))); return new Set(ps).size > 1; },
  /** A network fox's pin roles for a board: `net` overrides `roles` (the bare XIAO C3 has module roles but no LED of its own). */
  netRolesOf(b) { const r = b?.net || b?.roles || {}; return { led: r.led ?? null, batt_sense: r.batt_sense ?? null }; },
  get template() { return this.catalog.templates[this.templateId]; },
  get module() { return this.catalog.modules[this.moduleId]; },
  get connected() { return !!this.device; },
  /** Device family of the selected board: 'foxlib' (CircuitPython + our firmware, REPL), 'drive' (vendor firmware, files on a USB
   *  drive) or 'foxlib-c' (fox-bench's native firmware: fox.json on its FOXBENCH drive, banner and bench on its serial console). */
  get family() { return this.board.family || 'foxlib'; },
  /** What kind of fox a target is, as the picker groups them and the page colours them: 'fm' (a board + radio module),
   *  'net' (a bare board, its own Wi-Fi / BLE), 'drive' (a fox configured through its USB drive: the PicoFox, either firmware). */
  kindOf(t) { const fam = t.family || 'foxlib'; return fam === 'foxlib' ? (t.variants ? 'net' : 'fm') : this.transportOf(t) === 'console' ? 'net' : 'drive'; },
  /** How the page reaches a target: 'repl' (CircuitPython), 'drive' (the PicoFox's USB drive, plus its console), or 'console'
   *  (fox-bench's C firmware on a board with no drive: the ESP32s — files travel over the console, PROTOCOL.md). */
  transportOf(t) { return t.transport || ((t.family || 'foxlib') === 'foxlib' ? 'repl' : 'drive'); },
  get transport() { return this.transportOf(this.board); },
  get kind() { return this.kindOf(this.catalog.boards[this.boardId]); },
  /** Null when the connected device can take a deploy for the selected board; otherwise the reason, in words
   *  (js/model/transport.js). Deploy modules refuse anything else, whatever the top bar says. */
  deployBlocker() { return deployBlocker({ device: this.device, board: this.board, onBoard: this.onBoard }); },
  /** Families configured through files on a USB drive rather than a REPL. */
  get usesDrive() { return (this.family === 'drive' || this.family === 'foxlib-c') && this.transport !== 'console'; },
  /** Board picker: targets with status experimental are listed only when asked (remembered per browser). */
  get showExperimental() { try { return localStorage.getItem('fox-bench.experimental') === '1'; } catch { return false; } },
  setShowExperimental(v) { try { if (v) localStorage.setItem('fox-bench.experimental', '1'); else localStorage.removeItem('fox-bench.experimental'); } catch {} this.changed('board'); },
  /** The hardware descriptor behind the selected target. */
  get hardware() { return this.catalog.hardware?.[this.board.hardware] || null; },
  /** Network foxes (wifi-beacon, wifi-probe, ble-beacon): the foxlib family on the SoC's own radio — the `net` contract. */
  get isNet() { return this.template?.contract === 'net'; },
  /** The foxlib-c console to send bench commands to: the Listen-only device, or the demo's side console. */
  consoleDevice() { if (this.family !== 'foxlib-c') return null; if (this.device?.kind === 'console') return this.device; return this.sideConsole || null; },
  get vendor() { return this.board.vendor ? this.catalog.vendors[this.board.vendor] : null; },
  /** A module that only exists on one board (the PicoFox's SI5351, fixed_to_board) cannot follow the form to another
   *  board: that board's default module instead (ui/radio.js offers only what the board can carry). */
  _moduleFollowsBoard() {
    const fixedTo = this.module?.fixed_to_board;
    if (!fixedTo || fixedTo === this.boardId || this.board.module_fixed || !this.cfg?.radio) return;
    const def = this.catalog.modules[this.defaults?.module] ? this.defaults.module : Object.keys(this.catalog.modules).find(k => !this.catalog.modules[k].fixed_to_board);
    if (def) { this.setModule(def); this.console.dim(`board ${this.board.name}: module set to ${this.module.name} (the previous one is part of the ${this.catalog.boards[fixedTo]?.name || fixedTo})`); }
  },
  /** The foxlib files a template needs on the board (firmware/index.json's sets, from the import graph); every file
   *  for a template the index does not know. A pack template without an entry gets everything too. */
  foxlibFilesFor(templateId, mpy = false) {
    const set = this.catalog.foxlibSets[this.catalog.templateSets[templateId]] || this.catalog.foxlibFiles;
    return mpy ? set.map(n => n.replace(/\.py$/, '.mpy')) : set;
  },
  /** foxlib files a template needs that the board does not have (from the last read). */
  foxlibMissingFor(templateId, lib = this.onBoard.libFiles || {}, mpy = false) {
    return this.foxlibFilesFor(templateId, mpy).filter(n => !lib[n] || lib[n].size <= 0);
  },
  /** foxlib files on the board that a template does not need: Deploy removes them (a board looks like what it is). A
   *  .py beside the .mpy of a precompiled deploy is stale too — CircuitPython would import the .py first. */
  foxlibStaleFor(templateId, lib = this.onBoard.libFiles || {}, mpy = false) {
    const need = new Set(this.foxlibFilesFor(templateId, mpy));
    return Object.keys(lib).filter(n => !need.has(n)).sort();
  },
  /** The precompiled set for the connected board's CircuitPython major, with why there is none: Deploy's checkbox. */
  mpySetFor(cpVersion) {
    const majors = Object.keys(this.catalog.mpySets);
    if (!majors.length) return {set: null,
      why: 'no precompiled set on this site: the hosted page has one (CI builds it); a checkout gets one from  python3 tools/build_mpy.py'};
    const major = (cpVersion || '').split('.')[0];
    const set = this.catalog.mpySets[major] || (!cpVersion && majors.length === 1 ? this.catalog.mpySets[majors[0]] : null);
    if (!set) return {set: null, major,
      why: cpVersion ? `no precompiled set for CircuitPython ${major}.x (sets: ${majors.join(', ')})` : 'connect a board to know its CircuitPython major'};
    if (set.foxlib !== this.catalog.foxlibVersion) return {set: null, major,
      why: `the ${major}.x set is foxlib ${set.foxlib}, this page has ${this.catalog.foxlibVersion}: rebuild it (python3 tools/build_mpy.py)`};
    return { set, major: major || majors[0] };
  },
  /** Templates that apply to a family. */
  /** The target a CircuitPython board_id belongs to: its own target when one has that id, otherwise the foxlib target whose
   *  hardware runs that build (`circuitpython.board_id` / `board_ids`: the Waveshare S3-Nano reports arduino_nano_esp32s3).
   *  The current target wins when it fits, so a board already selected is never switched away from itself. */
  targetForBoardId(cpId) { return this.resolveBoardId(cpId)?.target || null; },
  /** { target, variant } for a reported CircuitPython board_id: the target with that id; else the foxlib target (and, for
   *  a chip target, the variant) whose hardware runs that build. The selected target/variant wins when it fits, so a
   *  board already selected is never switched away from itself — and two variants sharing one build (the C5s) keep
   *  the one the user picked. */
  resolveBoardId(cpId) {
    if (!cpId) return null;
    const runs = hw => { const cp = hw?.circuitpython; return !!cp && (cp.board_id === cpId || (cp.board_ids || []).includes(cpId)); };
    const cur = this.catalog.boards[this.boardId];
    if (cur && (cur.id === cpId || (cur.family === 'foxlib' && runs(this.catalog.hardware?.[this.board.hardware])))) return { target: cur.id, variant: this.variantId };
    if (Object.hasOwn(this.catalog.boards, cpId)) return { target: cpId, variant: null };
    for (const t of Object.values(this.catalog.boards)) {
      if (t.family !== 'foxlib' || t.status === 'planned') continue;
      if (t.variants) { const v = t.variants.find(vid => runs(this.catalog.hardware?.[vid])); if (v) return { target: t.id, variant: v }; }
      else if (runs(this.catalog.hardware?.[t.hardware])) return { target: t.id, variant: null };
    }
    return null;
  },
  templatesFor(family, board = this.board) {
    const hw = board ? this.catalog.hardware?.[board.hardware] : null;      // for a chip target, the selected variant's hardware
    // a template fits a board when the hardware has the radios it names, and (CircuitPython FM templates) the pin roles
    // it requires; foxlib-c fixes its pins in the firmware, so the roles filter is for the foxlib family only
    // a bare chip (a CircuitPython chip target, or a console-configured C fox) runs the network foxes only; a board + module
    // combo and the PicoFox the FM foxes only
    const chip = !!board?.variants || (board && this.transportOf(board) === 'console');
    return Object.values(this.catalog.templates).filter(t => (t.families || ['foxlib']).includes(family)
      && (!board || (t.contract === 'net') === chip)
      && (!t.radios || !hw || t.radios.every(r => (hw.radios || []).includes(r) && (!board.radios || board.radios.includes(r))))   // a target may offer fewer radios than its chip has (the C3: BLE only); hardware without radios offers none
      && (family !== 'foxlib' || !t.pins?.required?.length || !hw || t.pins.required.every(r => hw.roles && hw.roles[r] !== undefined)));
  },

  /** Re-validate and notify every tab. */
  changed(source) {
    if (!this.cfg) return;
    if (this._yieldSave && !['boot', 'banner', 'connect', 'reread', 'flash'].includes(source)) { this._yieldSave = false; this.console.dim('this tab owns the saved form again'); }
    // re-entrancy guard: a render that removes a focused input can fire a second change event mid-render
    if (this._notifying) { this._pending = source; return; }
    this._notifying = true;
    try { this._changed(source); } finally { this._notifying = false; }
    if (this._pending) { const p = this._pending; this._pending = null; this.changed(p); }
  },
  /** Phase J: the configuration with {{to.*}} placeholders filled from the fox this one points to (fleet.points_to).
   *  The editor keeps the placeholders; what is validated and written is the filled text. */
  _handoff() {
    this.handoff = resolveHandoff(this.cfg, profiles.all());
    return this.handoff.cfg;
  },
  _handoffIssues() {
    const h = this.handoff;
    if (!h) return [];
    const out = h.unresolved.map(u => ({ level: 'err', key: u.path || 'fleet.points_to', msg: `handoff: ${u.why}` }));
    if (h.target && !h.used.length && !h.unresolved.length) out.push({level: 'info', key: 'fleet.points_to',
      msg: `points to "${h.target.name}" but no text uses it yet ({{to.freq}}, {{to.name}}, {{to.code}}, {{to.number}}, {{to.callsign}})`});
    return out;
  },
  _changed(source) {
    if (this.family === 'drive') {
      const r = this.vendor.validate(this.cfg, this.defaults, this.board);
      this.report = r.report; this.status = r.status; this.issues = r.issues; this.validCfg = r.cfg;
    } else if (this.isNet) {
      const src = this._handoff();
      const r = netValidate(src, this.defaults, { ...this.board, radios: this.hardware?.radios });
      this.report = r.report; this.status = r.status; this.validCfg = r.cfg; this.issues = netChecks(r.cfg,
        { ...this.board, radios: this.hardware?.radios || [] }, { clockSet: this.deployClock?.enabled });
      this.issues.push(...this._handoffIssues());
    } else {
      const src = this._handoff();
      const r = mergeAndValidate(src, this.defaults, this.board);
      this.report = r.report; this.status = r.status;
      this.issues = pageChecks(r.cfg,
        {bands: this.catalog.bands, region: this.region, morseTable: MORSE, templateManifest: this.template, module: this.module,
          pinless: this.family === 'foxlib-c'});
      if (this.family === 'foxlib-c') this.issues.push(...foxlibcCompat(r.cfg,
        { foxVersion: this.device ? this.onBoard?.foxlibVersion : '', hostedVersion: this.catalog.foxlibcVersion }));
      this.issues.push(...this._handoffIssues());
      this.validCfg = r.cfg;
    }
    if (document.body.dataset.family !== this.family) {
      document.body.dataset.family = this.family;
      for (const [tab, text] of Object.entries(LEDES[this.family] || {})) { const el = $(`#tab-${tab} .lede`); if (el) { el.dataset.orig ??= el.textContent; el.textContent = text === null ? el.dataset.orig : text; } }
      for (const el of $$('.panel .lede')) if (!(LEDES[this.family] || {})[el.closest('.panel').id.slice(4)] && el.dataset.orig) el.textContent = el.dataset.orig;
    }
    $('.rail button[data-tab="bench"]').hidden = this.family === 'drive';
    $('.rail button[data-tab="payload"]').hidden = false;
    $('.rail button[data-tab="plan"]').hidden = this.isNet;   // no frequencies on a network fox: the channel is on the Radio tab
    $('#demoBtn').disabled = !!this._connecting; $('#demoBtn').title = '';
    if (!this.device && this._waiting) { $('#connectBtn').textContent = 'Stop waiting'; $('#connectBtn').disabled = false; $('#listenBtn').hidden = true; }
    else if (!this.device) { $('#connectBtn').textContent = this.usesDrive ? `Open ${this.board.drive?.label || 'drive'}` : 'Connect'; $('#connectBtn').disabled = !!this._connecting || (this.usesDrive ? !('showDirectoryPicker' in window) : !hasWebSerial()); $('#connectBtn').title = ''; }
    // Two tabs of the page would overwrite each other's saved form on every change. Each save carries this tab's id; a
    // save seen from another tab (the `storage` event, wired at boot) makes this tab stop saving until something is
    // edited here again — whichever tab was touched last owns the saved form, and nothing is lost silently.
    if (this._yieldSave && source !== 'boot') { /* another tab saved more recently; this tab's form stays in memory */ }
    else try { localStorage.setItem('fox-bench.working',
      JSON.stringify({version: VERSION, tab: TAB_ID, cfg: this.cfg, boardId: this.boardId, templateId: this.templateId,
        moduleId: this.moduleId, region: this.region})); this._storageWarned = false; }
    catch (e) { if (!this._storageWarned) { this._storageWarned = true; this.console.err(`the form is not being remembered between page loads: browser storage refused it (${e.message || e})`); } }
    for (const [tab, keys] of Object.entries(TAB_KEYS)) {
      const bad = [...this.report.map(x => ({ level: 'err', key: x.key })), ...this.issues].filter(i => keys.some(k => i.key === k || i.key.startsWith(k + '.')));
      setFlag(tab, bad.some(i => i.level === 'err') ? 'err' : bad.some(i => i.level === 'warn') ? 'warn' : '');
    }
    setFlag('deploy',
      this.report.length || this.issues.some(i => i.level === 'err' && i.blocking !== false) ? 'err' : this.issues.some(i => i.level === 'err') ? 'warn' : this.connected ? 'ok' : '');
    for (const fn of this.listeners) fn(source);
    $('#tmplBadge').textContent = `${this.template.name}${this.template.status === 'experimental' ? ' · experimental' : ''}`;
    $('#tmplBadge').className = 'badge ' + (this.template.status === 'experimental' ? 'warn' : 'info'); $('#tmplBadge').hidden = false;
    // the kind of fox colours the chrome (css/theme.css --kind): the rail's active tab, the top bar's rule, the kind badge
    document.body.dataset.kind = this.kind;
    $('#kindBadge').textContent = KIND_LABEL[this.kind]; $('#kindBadge').hidden = false;
  },

  /** Switch template: new defaults, carry over the sections that still apply. */
  async setTemplate(id, { carry = true } = {}) {
    const prev = this.cfg;
    this.templateId = id;
    this.defaults = await loadDefaults(id, this.boardId);
    const next = structuredClone(this.defaults);
    if (carry && prev) {
      // carry what both contracts share; between an FM and a network template only the callsign and the fleet notes carry
      const sameContract = (prev.net ? 'net' : 'fm') === (next.net ? 'net' : 'fm');
      const keys = sameContract ? (next.net ? ['net', 'pins', 'variant', 'id', 'led', 'fleet', 'payload', 'checkpoint', 'sense', 'stealth'] : ['module', 'pins', 'radio', 'plan', 'id', 'battery', 'limits', 'fleet']) : ['fleet'];
      for (const k of keys) if (k in prev && (k in next || ['payload', 'checkpoint', 'sense', 'stealth'].includes(k) && prev.net)) next[k] = structuredClone(prev[k]);   // feature sections exist only while on
      if (!sameContract && prev.id?.callmessage && next.id) next.id.callmessage = prev.id.callmessage;
      if (sameContract && next.net && prev.net && prev.net.kind !== this.defaults.net.kind) next.net = structuredClone(this.defaults.net);   // a different radio: its own fields
      const sec = this.template.sections;
      if (prev.payload && (sec.includes(`payload.${prev.payload.kind}`) || sec.includes('payload.*'))) next.payload = structuredClone(prev.payload);
      if (prev.schedule && (sec.includes(`schedule.${prev.schedule.kind}`) || sec.includes('schedule.*'))) next.schedule = structuredClone(prev.schedule);
    }
    this.cfg = next;
    if (!carry || !prev?.net) this._applyVariant();      // a fresh net config takes the selected variant's pins
    this.changed('template');
  },
  /** Selecting a board of another family while a device is connected: that device speaks the old family's protocol
   *  (REPL vs drive vs console), so it is disconnected first — a deploy must never go out over the wrong transport.
   *  _followBanner passes keepDevice: it swaps the device itself. */
  async _leaveFamilyFor(id, keepDevice) {
    const next = this.catalog.boards[id]; if (!next || keepDevice || !this.device) return;
    if ((next.family || 'foxlib') === this.family) return;
    const was = this.board.name;
    // Both PicoFox targets live on the same USB drive: switching between them while the drive is open is a change of
    // reading, not of transport — keep the handle, read the drive as the other target expects it.
    const picofoxFamilies = ['drive', 'foxlib-c'];
    if (this.device.kind === 'drive' && picofoxFamilies.includes(next.family || 'foxlib')) {
      this.device.board = next;
      this.console.line(`${next.name} selected: same drive, read as that firmware's files`, 'dim');
      this._rereadAfterSwitch = true;
      return;
    }
    // Likewise a listen-only session: the same serial port, only the banner parser differs — swap the device, keep the port.
    if (this.device.listening && this.device.link && picofoxFamilies.includes(this.family) && picofoxFamilies.includes(next.family || 'foxlib')) {
      this.console.line(`${next.name} selected: same serial port, still listening`, 'dim');
      await this._swapListenDevice((next.family || 'foxlib') === 'foxlib-c');
      return;
    }
    await this.disconnect();
    this.console.line(`disconnected from the ${was}: ${next.name} is a different kind of board (${(next.family || 'foxlib') === 'foxlib' ? 'REPL' : 'USB drive'}), connect it when you are ready to deploy`,
      'ok');
  },
  /** Run a device action from a button: a rejection becomes a console line instead of a silent no-op (audit W12). */
  async guard(fn) { try { return await fn(); } catch (e) { this.console.err(e?.message || String(e)); return undefined; } },

  async setBoard(id, { keepDevice = false, variant = null } = {}) {
    if (this.catalog.boards[id]?.status === 'planned') { this.console.err(`${this.catalog.boards[id].name} is not available yet`); this.changed('board'); return; }
    await this._leaveFamilyFor(id, keepDevice);
    const prevFamily = this.family, prev = this.cfg;
    this.boardId = id;
    const t = this.catalog.boards[id];
    this.variantId = t.variants ? (variant && t.variants.includes(variant) ? variant : t.variants[0]) : null;
    if (this.board.module_fixed) this.moduleId = this.board.module_fixed;
    if (!this.templatesFor(this.family).some(t => t.id === this.templateId)) {
      // the current template has no meaning for this board: switch to the first one that does, keeping the callsign and fleet notes
      this.templateId = this.templatesFor(this.family)[0].id;
      this.defaults = await loadDefaults(this.templateId, id);
      this.cfg = structuredClone(this.defaults);
      if (prev) { if (this.cfg.id && prev.id) this.cfg.id.callmessage = prev.id.callmessage; if (prev.fleet) this.cfg.fleet = structuredClone(prev.fleet); if (this.family === prevFamily && this.cfg.plan && prev.plan) this.cfg.plan = structuredClone(prev.plan); }
      this.console.dim(`board ${this.board.name}: template switched to ${this.template.name}`);
      this._moduleFollowsBoard();
      this.changed('board'); await this._rereadIfSwitched(); return;
    }
    this.defaults = await loadDefaults(this.templateId, id);
    if (this.family !== prevFamily && this.cfg.radio && this.defaults.radio) {
      // another firmware family with the same template (PicoFox ↔ XIAO + SA868): the hardware sections belong to the
      // new target — module, radio (a different driver family: si5351fm vs dmo), pins, battery, limits come from its
      // defaults; what the operator wrote (plan, id, payload, schedule, fleet) carries and is re-validated below
      const keep = Object.fromEntries(['plan', 'id', 'payload', 'schedule', 'fleet'].filter(k => k in prev).map(k => [k, structuredClone(prev[k])]));
      this.cfg = { ...structuredClone(this.defaults), ...keep };
      if (this.board.module_fixed) this.moduleId = this.board.module_fixed; else if (this.cfg.module && this.catalog.modules[this.cfg.module]) this.moduleId = this.cfg.module;
      this.console.dim(`board ${this.board.name}: radio, module and pins reset to this board's defaults (${this.cfg.radio.family}); plan, ID, payload and schedule kept`);
    } else {
      this.cfg.board = id; if (this.defaults.pins) this.cfg.pins = structuredClone(this.defaults.pins);
      if (this.board.module_fixed) { this.cfg.module = this.moduleId; this.cfg.radio = {...this.cfg.radio,
        ...structuredClone(this.defaults.radio)}; }
    }
    this._moduleFollowsBoard();
    this._applyVariant();
    this.changed('board'); await this._rereadIfSwitched();
  },
  /** Chip targets: choose the physical board. Sets its pins (LED, battery sense) into the form and records it in fox.json. */
  setVariant(vid) {
    const t = this.catalog.boards[this.boardId];
    if (!t?.variants?.includes(vid) || vid === this.variantId) return;
    this.variantId = vid; this._applyVariant(); this.changed('variant');
  },
  /** The variant a config names, when this target has it; else the default. */
  _variantFromCfg(cfg) { const t = this.catalog.boards[this.boardId]; if (!t?.variants) return null; return cfg?.variant && t.variants.includes(cfg.variant) ? cfg.variant : t.variants[0]; },
  _applyVariant() {
    if (!this.variantId || !this.cfg) return;
    this.cfg.variant = this.variantId;
    this.cfg.pins = { ...this.netRolesOf(this.board) };
  },
  async _rereadIfSwitched() {
    if (!this._rereadAfterSwitch) return;
    this._rereadAfterSwitch = false;
    if (!this.device) return;
    try { this.info = { ...this.info, boardId: this.boardId }; await this.readDrive(); this.changed('reread'); } catch (e) { this.console.err(`re-reading the drive: ${e.message}`); }
  },
  setModule(id) {
    this.moduleId = id; this.cfg.module = id; this.cfg.radio.ranges_mhz = structuredClone(this.module.ranges_mhz); this.cfg.radio.family = this.module.family; this.changed('module');
  },
  /** Load a complete config (from the board or a profile) into the working copy. */
  async loadCfg(cfg, { source = 'load' } = {}) {
    if (cfg.template && this.catalog.templates[cfg.template]) this.templateId = cfg.template;
    if (cfg.board && this.catalog.boards[cfg.board]) { await this._leaveFamilyFor(cfg.board, false); this.boardId = cfg.board; }
    this.variantId = this._variantFromCfg(cfg);
    if (cfg.module && this.catalog.modules[cfg.module]) this.moduleId = cfg.module;
    this.defaults = await loadDefaults(this.templateId, this.boardId);
    this.cfg = this.family === 'drive' ? this.vendor.validate(cfg, this.defaults, this.board).cfg : this.isNet ? netValidate(cfg, this.defaults, { ...this.board, radios: this.hardware?.radios }).cfg : mergeAndValidate(cfg, this.defaults, this.board).cfg;
    this.changed(source);
  },

  /** Save the whole form (and SSTV images) under a name; the name is kept in cfg.fleet.profile. */
  saveProfile(name) {
    name = (name || '').trim(); if (!name) return null;
    this.cfg.fleet = { ...this.cfg.fleet, profile: name };
    let rec;
    try { rec = profiles.save({name, template: this.templateId, board: this.boardId, module: this.moduleId, cfg: structuredClone(this.cfg),
      images: this.images}); }
    catch (e) { this.console.err(`profile "${name}" NOT saved: ${e.message || e}`); return null; }
    this.console.line(`profile "${name}" saved`, 'ok');
    this.changed('profile');
    return rec;
  },
  setStatus(text, cls) { $('#status').className = 'status ' + (cls || ''); $('#statusText').textContent = text; },

  /** One connect at a time: a second click while the first is still opening (an interrupt on a slow board can take
   *  many seconds) would open a second port and leave the first one leaking with its drop handler pointed at the
   *  wrong device. The buttons are disabled meanwhile; every failure path says what happened in the console. */
  async connect(kind, opts = {}) {
    if (this._connecting) return this._connecting;
    const btns = [$('#connectBtn'), $('#listenBtn'), $('#demoBtn')];
    for (const b of btns) b.disabled = true;
    this._connecting = this._connect(kind, opts).catch(e => {
      const msg = String(e?.message || e);
      if (e?.name === 'NotFoundError' || /No port selected/i.test(msg)) { this.setStatus('Not connected'); return; }   // the chooser was dismissed
      const held = e?.name === 'NetworkError' || /Failed to open serial port|already open|busy|access denied/i.test(msg);
      this.console.err(held ? `could not open the port: ${msg} — another program (Thonny, a terminal, a previous tab) probably has it; close that and try again` : msg);
      this.setStatus('Not connected', 'err');
    }).finally(() => { this._connecting = null; for (const b of btns) b.disabled = false; this.changed('connect'); });
    return this._connecting;
  },
  async _connect(kind, { listen = false, port = null } = {}) {
    if (this.device) await this.disconnect();
    this._stopWaiting();
    let device;
    if (this.usesDrive && !listen) {
      if (kind === 'demo') device = this.family === 'drive' ? await demoDrive(this.board, { MemDirectoryHandle }) : await demoFoxbenchDrive(this.board, this.defaults, { MemDirectoryHandle });
      else { let handle; try { handle = await DriveDevice.pick({ id: 'fox-bench-' + this.boardId }); } catch (e) { if (e.name !== 'AbortError') this.console.err(String(e.message || e)); return; } device = new DriveDevice(handle, { board: this.board }); }
    }
    else if (kind === 'demo' && this.transport === 'console') { const { device: c, link } = demoConsole(this.board, this.cfg, { files: true }); device = c; this._demoLink = link; }
    else if (kind === 'demo') device = new DemoDevice({ board: this.board, moduleRanges: this.module.ranges_mhz });
    else {
      const link = new SerialLink(); await link.open(115200, port);
      link.onDrop = () => {
        // Listen only: the port going away is part of what we are watching (deep sleep, bootsel, a power cycle), so wait
        // for the same device to come back and listen again; a REPL or console session has state the board lost — reconnect by hand
        if (this.onBoard?.listening) { this.console.dim('serial port gone (deep sleep, a reset, or switched off) — waiting for it to come back; Disconnect stops waiting'); this.disconnect({ waitFor: link.port }); return; }
        this.console.err(this.family === 'foxlib-c' ? 'serial port dropped (bootsel, a reboot, or the board switched off or unplugged — reconnect when it is back)' : 'serial port dropped (a reset re-enumerates the USB port — reconnect)'); this.disconnect();
      };
      device = this.family === 'foxlib-c' ? new ConsoleDevice(link) : new ReplDevice(link);   // the foxlib-c family has a text console, not a REPL
    }
    device.onLog = (t, cls) => cls === 'tx' ? this.console.tx(t) : cls === 'reply' ? this.console.reply(t) : cls === 'ok' ? this.console.line(t, 'ok') : cls === 'err' ? this.console.err(t) : this.console.dim(t);
    this.setStatus(kind === 'demo' ? 'Starting simulated board…' : listen ? 'Opening port…' : 'Connecting…');
    if (listen && kind !== 'demo') {
      this.device = device; this.info = await device.listen(); this.onBoard = {cfg: null, raw: null, foxlibVersion: '', foxlibMissing: [],
        foxlibComplete: false, files: {}, template: null, listening: true};
      // banner lines that scroll past while listening update the status
      const prev = device.onLog; device.onLog = (t, cls) => { prev(t, cls); const b = parseBanner(t); if (b) { this.lastBanner = b; this.info = { ...this.info, boardId: b.board || '?', uid: b.uid || '' }; this.onBoard.foxlibVersion = b.foxlib || ''; this.onBoard.template = (b.template || '').split('/')[0] || null; this.setStatus(`Listening · ${b.board} · uid ${(b.uid || '').slice(-6)} · ${b.template} · cfg=${b.cfg} radio=${b.radio}`, 'tx'); this.changed('banner'); this._followBanner(b); }
        else if (this.family === 'drive' && this.vendor?.BOOT_OK?.test(t)) { this.setStatus(`Listening · ${this.board.name} · firmware up, transmitting`,
          'tx'); this.changed('banner'); }
        else if (this.family === 'drive' && this.vendor?.BOOT_REGEN?.test(t)) { this.console.line('the firmware is regenerating its own ID audio: the marker file did not match settings.txt (expected after a hand edit; not after a page deploy)',
          'err'); } };
      $('#connectBtn').textContent = 'Disconnect'; $('#listenBtn').hidden = true; this.console.setEnabled(this.family === 'foxlib-c');   // the foxlib-c console takes text commands
      this.setStatus(this.family === 'drive' ? `Listening on the ${this.board.name} serial port — switch it off and on to see its boot messages` : this.family === 'foxlib-c' ? `Listening on the ${this.board.name} console — its banner appears now; type help in the console` : 'Listening — fox output streams to the console; tap R on the board to see its boot banner',
        'tx');
      this.changed('connect'); return;
    }
    try { this.info = await device.connect(); }
    catch (e) {
      this.console.err(String(e.message || e));
      if (kind !== 'demo' && !this.usesDrive && this.transport !== 'console') this.console.err('No REPL prompt. If the board is running other firmware, tap its R (reset) button — or unplug and replug without holding B — then click Connect again. The board must already run CircuitPython.');
      this.setStatus('Not connected', 'err'); try { await device.close(); } catch {} return;
    }
    this.device = device;
    this.sideConsole = null;
    if (this.transport === 'console') {   // a console-configured fox prints its banner on the port the page talks on: keep the last one, as Listen does
      const prev = device.onLog; device.onLog = (t, cls) => { prev?.(t, cls); const b = parseBanner(t); if (b) { this.lastBanner = b; if (b.foxlib) this.onBoard.foxlibVersion = b.foxlib; this.onBoard.template = (b.template || '').split('/')[0] || null; this.changed('banner'); } };
    }
    if (kind === 'demo' && this.family === 'foxlib-c') { const { device: c, link } = demoConsole(this.board, this.cfg); c.onLog = (t, cls) => { device.onLog(t, cls); const b = parseBanner(t); if (b) this.lastBanner = b; }; this.sideConsole = c; link.open(); }
    $('#demoBtn').setAttribute('aria-pressed', kind === 'demo' ? 'true' : 'false');
    $('#connectBtn').textContent = 'Disconnect'; $('#listenBtn').hidden = true;
    this.console.setEnabled((kind !== 'demo' && !this.usesDrive) || !!this.sideConsole);
    if (this.usesDrive) { this.setStatus(`${kind === 'demo' ? 'Demo · ' : ''}${this.board.name} · drive "${this.info.driveName || ''}"`,
      kind === 'demo' ? 'demo' : 'ok'); await this.readDrive(); this.changed('connect'); return; }
    this.setStatus(`${kind === 'demo' ? 'Demo · ' : ''}${this.info.boardId} · uid ${this.info.uid.slice(-6)}${this.info.foxlibVersion ? ' · foxlib ' + this.info.foxlibVersion : ' · no fox firmware'}`,
      kind === 'demo' ? 'demo' : 'ok');
    { const r = this.resolveBoardId(this.info.boardId); if (r && (r.target !== this.boardId || (r.variant && r.variant !== this.variantId))) await this.setBoard(r.target, { variant: r.variant }); if (r?.variant && this.board.circuitpython?.shared_build) this.console.dim(`${this.info.boardId} is a build shared by ${this.variants.map(v => v.variantName).join(' and ')}: keeping ${this.board.variantName || this.board.name} as the board`); }
    try { await this.readBoard(); }
    catch (e) { this.console.err(`connected, but reading the board failed: ${e.message || e} — Re-read board on the Board tab retries`); }
    this.changed('connect');
  },
  /** A console-configured fox (the ESP32 boards on fox-bench's C firmware): what is on it, over its console — the file
   *  list, fox.json, the firmware version the `version` reply gave at connect. The same onBoard shape the drive read fills. */
  async readConsole() {
    const d = this.device; if (!d) return;
    const files = await d.list();
    const raw = await d.readText('fox.json');
    const ob = { cfg: null, raw, foxlibVersion: this.info?.foxlibVersion || this.onBoard.foxlibVersion || '', foxlibMissing: [], foxlibComplete: true, files, template: null, ident: null };
    if (raw != null) { try { ob.cfg = JSON.parse(raw); ob.template = ob.cfg.template || null; } catch { this.console.err('fox.json on the fox is not valid JSON (it falls back to defaults.json)'); } }
    this.onBoard = ob;
    this.console.dim(raw != null ? `fox.json on the fox: template ${ob.template || '?'}` : 'no fox.json on the fox yet: it runs its defaults, or nothing — deploy writes one');
  },
  /** Listening with another board selected: the banner says which fox this is, so follow it — select that board and, when its
   *  family speaks a different protocol (console vs REPL), put the matching device on the same port. Otherwise an action that
   *  takes control would talk REPL to a console (or the reverse). */
  /** Put the device that speaks the wanted protocol (console or REPL) on the listening port; true when it was swapped. */
  async _swapListenDevice(wantConsole) {
    if (!this.device || wantConsole === (this.device.kind === 'console') || !this.device.link) return false;   // the port may have gone while the board switch ran
    const link = this.device.link, onLog = this.device.onLog;
    const next = wantConsole ? new ConsoleDevice(link) : new ReplDevice(link);
    if (!wantConsole) await next.listen();
    next.listening = true; next.onLog = onLog; this.device = next;
    this.console.setEnabled(wantConsole);
    return true;
  },
  async _followBanner(b) {
    const res = this.resolveBoardId(b.board), target = res?.target;
    if (!this.device?.listening || !b.board || !target || (target === this.boardId && (!res.variant || res.variant === this.variantId)) || this.catalog.boards[target].status === 'planned') return;
    const wasFamily = this.family;
    // W6: following the banner rewrites the working form (board, maybe template and config); keep what was there
    const before = { cfg: structuredClone(this.cfg), boardId: this.boardId, templateId: this.templateId, moduleId: this.moduleId };
    this.undoFollow = async () => { this.undoFollow = null; await this.loadCfg({...before.cfg, board: before.boardId,
      template: before.templateId, module: before.moduleId},
      { source: 'undo' }); this.console.line(`form restored to ${before.boardId} / ${before.templateId}`, 'ok'); };
    this.console.dim(`banner says ${b.board}: selecting ${target === b.board ? 'that board' : `the ${this.catalog.boards[target].name} (it runs that CircuitPython build)`} (the form you had is kept: window.foxbench.undoFollow() in the browser console brings it back)`);
    await this.setBoard(target, { keepDevice: true, variant: res.variant });
    if (!this.device) return;                       // dropped meanwhile (deep sleep, a reset): nothing to swap
    const wantConsole = this.family === 'foxlib-c';
    if (await this._swapListenDevice(wantConsole) && wasFamily !== this.family) this.changed('connect');
  },
  /** Drive families: list the drive and read what configures the fox (the vendor's settings file, or fox.json) into onBoard. */
  /** Chrome writes a file as <name>.crswap and renames it on close; an interrupted write (a disconnect, a reboot, the
   *  stale-handle error) leaves the temporary behind. The firmwares ignore it, but it should not sit there unexplained. */
  async _noteCrswap(d, files) {
    const left = Object.keys(files).filter(n => /\.crswap$/i.test(n));
    if (!left.length) { this._crswapNoted = null; return; }
    const key = left.sort().join('|');
    if (this._crswapNoted === key) return;    // said once per drive session, not on every re-read
    this._crswapNoted = key;
    this.console.err(`${left.join(', ')}: Chrome's temporar${left.length === 1 ? 'y' : 'ies'} from an earlier write that did not finish (the board rebooting or the drive going away while Chrome was renaming the file). The fox ignores ${left.length === 1 ? 'it' : 'them'}; the real file is whatever was written last. Remove with: window.foxbench.removeCrswap() in the browser console, or delete by hand.`);
    this.removeCrswap = async () => { for (const n of left) await d.remove(n); this.console.line(`removed ${left.join(', ')}`, 'ok'); await this.readDrive(); this.changed('reread'); };
  },
  async readDrive() {
    const d = this.device; if (!d) return;
    if (this.family === 'foxlib-c') {
      if (d.kind === 'console') return;    // Listen only: the console has no files; the banner is what we learn
      const files = await d.list('');
      await this._noteCrswap(d, files);
      const raw = await d.readText('fox.json');
      // board.json: the firmware's own identity card (0.1.4+) — the UID the fleet log and audit key on, since a drive has none
      let ident = null; try { const bj = await d.readText('board.json'); if (bj) ident = JSON.parse(bj); } catch { this.console.err('board.json on the drive is not valid JSON'); }
      if (ident?.uid) this.info = { ...this.info, uid: String(ident.uid), boardId: ident.board || this.info.boardId };
      // board.json is rewritten by the firmware at boot (0.1.4+) — a firmware that predates it leaves an old one behind.
      // The banner, when one was seen, is the truth about what runs now.
      if (ident?.foxlib && this.lastBanner?.foxlib && this.lastBanner.foxlib !== ident.foxlib) { this.console.err(`board.json says ${ident.foxlib} but the fox's banner said ${this.lastBanner.foxlib}: the file is stale (that firmware does not write it). Going by the banner.`); ident.foxlib = this.lastBanner.foxlib; }
      const ob = {cfg: null, raw, foxlibVersion: ident?.foxlib || this.onBoard.foxlibVersion || '', foxlibMissing: [], foxlibComplete: true,
        files, template: null, ident};
      if (raw != null) { try { ob.cfg = JSON.parse(raw); ob.template = ob.cfg.template || null; } catch { this.console.err('fox.json on the drive is not valid JSON (the fox falls back to defaults.json and says cfg=default(parse) in its banner)'); } }
      this.onBoard = ob;
      const vendorFiles = !raw && ('settings.txt' in files || 'audio.wav' in files);
      if (vendorFiles) this.console.err('this drive holds the vendor firmware\'s files (settings.txt, audio.wav) and no fox.json: the board is still running the vendor firmware. Flash fox-bench\'s from the Board tab ("Reboot into bootloader", then copy to the RPI-RP2 drive), or select the "(vendor firmware)" target to keep using it.');
      else this.console.dim(ob.cfg ? `fox.json read from the drive: template ${ob.cfg.template}, call "${ob.cfg.id?.callmessage}"` : `no fox.json on the drive (the firmware writes one from its built-in defaults at power-on)`);
      if (ident?.uid) { this.console.dim(`board.json: uid ${ident.uid} · foxlib ${ident.foxlib || '?'}`); this.setStatus(`${this.board.name} · drive "${this.info.driveName || ''}" · uid ${String(ident.uid).slice(-6)}`, 'ok'); }
      else if (raw != null) this.console.dim('no board.json on the drive: firmware before 0.1.4 — this deploy is logged without the chip UID (the audit then matches it by board)');
      return;
    }
    const v = this.vendor; if (!v) return;
    const files = await d.list('');
    await this._noteCrswap(d, files);
    const raw = await d.readText(v.FILES.settings);
    const marker = await d.readBytes(v.FILES.marker);
    if (this.board.vendor === 'picofox' && ('board.json' in files || 'fox.json' in files)) this.console.err(`this drive holds fox-bench firmware's files (${['board.json', 'fox.json'].filter(n => n in files).join(', ')}): the board is running fox-bench's firmware, and ${v.FILES.settings} here is a leftover it does not read. Select the "(fox-bench firmware)" target, or flash the vendor firmware from the Board tab to use this one.`);
    const ob = {cfg: null, raw, foxlibVersion: '', foxlibMissing: [], foxlibComplete: true, files,
      template: raw != null ? this.templatesFor('drive')[0]?.id : null, settings: raw != null ? v.parseSettings(raw) : null, markerOk: null};
    if (raw != null) { ob.cfg = v.cfgFromSettings(ob.settings, this.defaults); ob.markerOk = marker ? v.readMarker(marker) === v.byteSum(raw) : false; }
    this.onBoard = ob;
    if (raw == null && 'fox.json' in files) this.console.err('this drive holds fox.json and no settings.txt: the board is running fox-bench firmware, which ignores the vendor\'s files. Select the "(fox-bench firmware)" target, or put the vendor firmware back from the Board tab (Get pfoxr3v1.uf2 → Reboot into bootloader → Copy).');
    this.console.dim(raw != null ? `${v.FILES.settings}: ${Object.entries(ob.settings).map(([k, x]) => k + '=' + x).join(' ')}` : `no ${v.FILES.settings} on the drive (a factory board writes one at power-on)`);
  },
  /** Read what is on the board. Interrupts a running fox; call restartFox() afterwards if it should keep running. */
  async readBoard() {
    const d = this.device; if (!d) return;
    if (this.usesDrive) return this.readDrive();
    if (this.transport === 'console') return this.readConsole();
    if (d.listening) { this.info = await d.identify(); this.setStatus(`${this.info.boardId} · uid ${this.info.uid.slice(-6)}`, 'ok'); this.console.setEnabled(true); }
    else await d.interrupt();
    const files = await d.list('');
    const fv = files.foxlib ? ((await d.readText('foxlib/VERSION')) || '').trim() : '';
    const libFiles = files.foxlib ? await d.list('foxlib') : {};
    this.info.foxlibVersion = fv;
    const code = await d.readText('code.py');
    const template = code?.match(/fox-bench template: ([\w-]+)/)?.[1] || (code ? 'other' : null);
    // complete = every file the board's own template needs (or the selected one's, when the board runs none)
    const judge = template && this.catalog.templates[template] ? template : this.templateId;
    const mpy = Object.keys(libFiles).some(n => n.endsWith('.mpy'));        // a precompiled install (tools/build_mpy.py)
    const foxlibMissing = this.foxlibMissingFor(judge, libFiles, mpy);
    this.onBoard = {cfg: null, raw: null, foxlibVersion: fv, foxlibMissing, foxlibComplete: !!fv && foxlibMissing.length === 0, files,
      libFiles, template, mpy};
    if (fv && foxlibMissing.length) this.console.err(`foxlib on the board is incomplete for ${judge} (missing ${foxlibMissing.join(', ')}); Deploy will reinstall it`);
    this.setStatus(`${d.kind === 'demo' ? 'Demo · ' : ''}${this.info.boardId} · uid ${this.info.uid.slice(-6)}${fv ? ' · foxlib ' + fv : ' · no fox firmware'}`,
      d.kind === 'demo' ? 'demo' : 'ok');
    const raw = await d.readText('fox.json');
    if (raw) { this.onBoard.raw = raw; try { this.onBoard.cfg = JSON.parse(raw); } catch { this.console.err('fox.json on the board is not valid JSON'); } }
    if (this.onBoard.cfg) { this.console.dim(`fox.json read from board: template ${this.onBoard.cfg.template}, call "${this.onBoard.cfg.id?.callmessage}"`); }
    else this.console.dim(this.onBoard.template === 'other' ? 'the board runs a code.py that is not a fox-bench template, and has no fox.json — Deploy replaces it' : this.onBoard.template ? `board runs ${this.onBoard.template} with no fox.json` : 'no fox firmware on the board');
  },
  /** Soft-reboot so code.py runs again; shows the banner. */
  async restartFox() {
    if (!this.device) return null;
    if (this.family === 'drive') { this.console.line('no reset over USB: eject the drive, switch the board off and on; Listen only shows its boot messages',
      'dim'); return null; }
    if (this.family === 'foxlib-c') { this.console.line('the fox reloads by itself about a second after the last write; Listen only on its serial port shows the new banner',
      'dim'); return null; }
    const text = await this.device.reboot();
    const banner = parseBanner(text);
    if (banner) this.lastBanner = banner;
    this.console.line(banner ? `fox restarted: ${banner._raw}` : 'restarted; no FOX banner seen', banner ? 'ok' : 'err');
    this.changed('restart');
    return banner;
  },
  /** Everything a bug report needs, as one JSON object. No secrets: the config, the board's identity, what the page saw. */
  diagnostics() {
    const safe = fn => { try { return fn(); } catch (e) { return `(unavailable: ${e.message})`; } };
    return {
      generated: new Date().toISOString(),
      page: {version: VERSION, url: location.href, userAgent: navigator.userAgent, webSerial: 'serial' in navigator,
        theme: document.documentElement.dataset.theme},
      catalog: safe(() => ({foxlib: this.catalog.foxlibVersion,
        templates: Object.fromEntries(Object.values(this.catalog.templates).map(t => [t.id, `${t.version} ${t.status}`])),
        boards: Object.keys(this.catalog.boards), modules: Object.keys(this.catalog.modules)})),
      selection: { boardId: this.boardId, templateId: this.templateId, moduleId: this.moduleId, region: this.region },
      validation: { status: this.status, report: this.report, issues: this.issues },
      cfg: this.cfg, images: this.images.map(im => ({ name: im.name, w: im.w, h: im.h })),
      device: this.device ? {kind: this.device.kind, listening: !!this.device.listening, info: this.info,
        link: safe(() => this.device.link?.info?.())} : null,
      onBoard: { ...this.onBoard, raw: this.onBoard.raw ? this.onBoard.raw.slice(0, 4000) : null },
      lastDeploy: this.lastDeploy || null,
      bench: (this.benchEvents || []).slice(-50),
      storage: safe(() => ({profiles: JSON.parse(localStorage.getItem('fox-bench.profiles') || '[]').length,
        fleetRows: JSON.parse(localStorage.getItem('fox-bench.fleet') || '[]').length})),
      pageErrors: this.pageErrors.slice(-50),
      console: safe(() => this.console.recent(300)),
    };
  },
  pageErrors: [],
  /** `waitFor`: a SerialPort that just went away during Listen only — keep watching for it and listen again when it returns. */
  async disconnect({ waitFor = null } = {}) {
    this._crswapNoted = null;   // a new drive gets its own note
    this._stopWaiting();
    try { await this.device?.close(); } catch {}
    try { await this.sideConsole?.close(); } catch {} this.sideConsole = null;
    this.lastBanner = null;
    this.device = null; this.info = null; this.onBoard = {cfg: null, raw: null, foxlibVersion: '', foxlibMissing: [], foxlibComplete: false,
      files: {}};
    $('#demoBtn').setAttribute('aria-pressed', 'false'); $('#listenBtn').hidden = false;
    this.console.setEnabled(false); this.setStatus('Not connected');
    this.changed('disconnect');       // also resets the Connect button label for the family
    if (waitFor) this._waitForPort(waitFor);
  },
  /** Listen only, port gone: poll the granted ports (and Chrome's `connect` event) for the same device, up to 10 minutes. */
  _waitForPort(port) {
    const started = Date.now(), LIMIT_MS = 10 * 60 * 1000;
    const w = this._waiting = { port, timer: null, tries: 0, busy: false };
    this.setStatus(`Listening paused — port gone, waiting for the ${this.board.name} to come back (Disconnect stops)`, 'warn');
    $('#connectBtn').textContent = 'Stop waiting'; $('#listenBtn').hidden = true;
    const tick = async () => {
      if (this._waiting !== w || w.busy || this.flashBusy?.()) return;
      if (Date.now() - started > LIMIT_MS) { this._stopWaiting(); this.console.dim('stopped waiting for the port after 10 minutes'); this.setStatus('Not connected'); this.changed('disconnect'); return; }
      w.tries++;
      const back = (await SerialLink.granted()).find(p => SerialLink.same(p, port));
      if (!back) return;
      w.busy = true;
      try { await this._connect('serial', { listen: true, port: back }); this.console.line('port is back — listening again', 'ok'); }
      catch (e) { w.busy = false; if (this._waiting === w) this.console.dim(`port seen but not ready yet (${e.message || e}) — still waiting`); }   // enumerated before it accepts an open: try again next tick
    };
    w.timer = setInterval(tick, 1000);
    w.onConnect = () => tick();
    try { navigator.serial.addEventListener('connect', w.onConnect); } catch {}
  },
  _stopWaiting() {
    const w = this._waiting; if (!w) return;
    this._waiting = null; clearInterval(w.timer);
    try { navigator.serial.removeEventListener('connect', w.onConnect); } catch {}
  },
  get waiting() { return !!this._waiting; },
};

function setFlag(tab, cls) { const f = $(`.rail button[data-tab="${tab}"] .flag`); if (f) f.className = 'flag ' + cls; }

app.showTab = name => showTab(name);
app.flashBusy = () => flashState.busy;      // the listen-waiter leaves the ports alone while esptool has one       // for a check's "Open <tab>" button (ui/issues.js)
export function showTab(name) {
  $$('.rail button').forEach(b => b.setAttribute('aria-selected', b.dataset.tab === name ? 'true' : 'false'));
  $$('.panel').forEach(p => p.classList.toggle('active', p.id === 'tab-' + name));
  TABS[name]?.shown?.();
  try { localStorage.setItem('fox-bench.tab', name); } catch {}
}

async function boot() {
  $('#ver').textContent = 'v' + VERSION;
  const theme = localStorage.getItem('fox-bench.theme'); if (theme) document.documentElement.dataset.theme = theme;
  $('#themeBtn').addEventListener('click',
    () => { const t = document.documentElement.dataset.theme === 'light' ? 'dark' : 'light'; document.documentElement.dataset.theme = t; localStorage.setItem('fox-bench.theme', t); app.changed('theme'); });
  app.console = initConsole({log: $('#log'), form: $('#sendForm'), input: $('#sendInput'), handle: $('#consoleHandle'),
    drawer: $('#console'), toggle: $('#consoleToggle'), clearBtn: $('#clearLog'), copyBtn: $('#copyLog'), dlBtn: $('#dlLog'),
    dlMode: $('#dlMode'), interruptBtn: $('#sendInterrupt')},
    async code => { if (!app.device) return;
      try {
        const con = app.consoleDevice(); if (con) { await con.send(code); return; }   // the foxlib-c console: text commands, replies arrive as fox output
        const out = await app.device.exec(code, { soft: true }); if (out) app.console.reply(out.replace(/\r/g, ''));
      } catch (e) { app.console.err(String(e.message || e)); } },
    async key => {
      // Ctrl-C / Ctrl-D straight to the board, outside the operation queue: a fox that is running (Listen) stops and
      // shows its REPL prompt; a board that is hung shows nothing, and only its reset button helps
      if (!app.device?.poke) { app.console.dim('no CircuitPython board connected'); return; }
      if (app.deployBusy || app.flashBusy) { app.console.err('a deploy or flash is writing to the board: a Ctrl-C now would corrupt the file in flight. Wait for it, or unplug the board.'); return; }
      try { await app.device.poke(key === '\x04' ? '\r\x04' : '\r\x03\x03'); }
      catch (e) { app.console.err(String(e.message || e)); return; }
      app.console.dim(key === '\x04' ? 'Ctrl-D sent: a soft reboot, if the board is listening' : 'Ctrl-C sent: a running fox stops at its REPL prompt (>>>). Nothing within a few seconds means the board is not answering: press its reset button, or unplug and replug it, then Connect.');
    });
  if (!hasWebSerial()) { $('#noSerial').hidden = false; }

  fleet.onError = msg => app.console.err(msg);
  try { app.catalog = await loadCatalog(); }
  catch (e) { app.console.err('could not load descriptors: ' + e.message + ' (serve the folder over http, not file://)'); return; }

  // restore the working config, else template defaults. The saved form is run through the validator like a loaded
  // profile: a key renamed since it was saved, or a truncated write, must not wedge every later page load.
  let restored = null; try { restored = JSON.parse(localStorage.getItem('fox-bench.working')); } catch {}
  let restoredOk = false;
  if (restored?.cfg && Object.hasOwn(app.catalog.templates, restored.templateId) && Object.hasOwn(app.catalog.boards, restored.boardId) && app.catalog.boards[restored.boardId].status !== 'planned') {
    try {
      app.templateId = restored.templateId; app.boardId = restored.boardId; app.variantId = app._variantFromCfg(restored.cfg);
      if (restored.moduleId && Object.hasOwn(app.catalog.modules, restored.moduleId)) app.moduleId = restored.moduleId;
      if (restored.region && Object.hasOwn(app.catalog.bands || {}, restored.region)) app.region = restored.region;
      if (app.board.module_fixed) app.moduleId = app.board.module_fixed;
      app.defaults = await loadDefaults(app.templateId, app.boardId);
      const fixedTo = app.module?.fixed_to_board;      // a saved form with another board's built-in module: this board's default
      if (fixedTo && fixedTo !== app.boardId && !app.board.module_fixed) app.moduleId = app.catalog.modules[app.defaults.module] ? app.defaults.module : app.moduleId;
      const r = app.family === 'drive' ? app.vendor.validate(restored.cfg, app.defaults, app.board) : app.isNet ? netValidate(restored.cfg, app.defaults, { ...app.board, radios: app.hardware?.radios }) : mergeAndValidate(restored.cfg, app.defaults, app.board);
      app.cfg = r.cfg; restoredOk = true;
      if (r.report?.length && restored.version !== VERSION) app.console.dim(`saved form from page ${restored.version || '< 0.6.1'}: ${r.report.length} value(s) reset to defaults (${r.report.map(x => x.key).join(', ')})`);
    } catch (e) { app.console.err(`saved form could not be restored (${e.message || e}); starting from the template defaults`); }
  }
  if (!restoredOk) { try { localStorage.removeItem('fox-bench.working'); } catch {} await app.setTemplate(app.templateId, { carry: false }); }

  for (const [name, mod] of Object.entries(TABS)) mod.init(app, $(`#tab-${name} .body`));
  $$('.rail button').forEach(b => b.addEventListener('click', () => showTab(b.dataset.tab)));
  $('#connectBtn').addEventListener('click',
    () => app.device ? app.disconnect() : app.waiting ? (app._stopWaiting(), app.console.dim('stopped waiting for the port'),
      app.setStatus('Not connected'), app.changed('disconnect')) : app.connect(app.usesDrive ? 'drive' : 'serial'));
  $('#listenBtn').addEventListener('click', () => app.device ? app.disconnect() : app.connect('serial', { listen: true }));
  if (!hasWebSerial()) $('#listenBtn').disabled = true;
  $('#demoBtn').addEventListener('click', () => app.device?.kind === 'demo' ? app.disconnect() : app.connect('demo'));
  window.addEventListener('beforeunload', () => { app.device?.close?.(); });
  window.addEventListener('error',
    e => app.pageErrors.push({ t: new Date().toISOString(), msg: String(e.message), at: `${e.filename}:${e.lineno}` }));
  window.addEventListener('unhandledrejection',
    e => app.pageErrors.push({ t: new Date().toISOString(), msg: String(e.reason?.message || e.reason) }));

  app.changed('boot');
  const savedTab = localStorage.getItem('fox-bench.tab'); showTab(savedTab && TABS[savedTab] ? savedTab : 'board');
  app.fleetCsv = () => fleet.toCsv();   // the page smoke exports through this instead of a download
  window.foxbench = app;   // for the console-curious
  window.addEventListener('storage', e => {
    if (e.key !== 'fox-bench.working' || !e.newValue) return;
    let other = null; try { other = JSON.parse(e.newValue); } catch {}
    if (other && other.tab && other.tab !== TAB_ID && !app._yieldSave) { app._yieldSave = true; app.console.err('another fox-bench tab just saved its form: this tab keeps its own form in memory and will not overwrite the saved one until you edit something here (one tab at a time is simplest)'); }
  });
  setHandlerErrorReporter(e => app.console.err(`${e?.message || e}`));
}
boot();
