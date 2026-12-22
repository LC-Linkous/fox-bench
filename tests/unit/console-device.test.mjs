// console-device.test.mjs — the foxlib-c console protocol (line commands, ok/err replies that
// arrive when the action has finished, fox log interleaved) over a fake console link.
// SPDX-License-Identifier: GPL-2.0-only
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { ConsoleDevice, FakeConsoleLink, demoConsole } from '../../js/device/console-device.js';
import { parseBanner } from '../../js/device/device.js';

const sleep = ms => new Promise(r => setTimeout(r, ms));

test('banner arrives unsolicited and parses; every line is logged as fox output', async () => {
  const link = new FakeConsoleLink({ callsign: 'W1ABC FOX DE W1ABC' });
  const d = new ConsoleDevice(link); const logs = []; d.onLog = (t, c) => logs.push([c, t]);
  await d.listen(); await link.open(); await sleep(30);
  const banner = logs.map(([, t]) => parseBanner(t)).find(Boolean);
  assert.ok(banner, 'a FOX banner line was logged');
  assert.equal(banner.board, 'picofox-foxlibc'); assert.equal(banner.foxlib, 'c-0.1.0'); assert.equal(banner.id, 'set'); assert.equal(banner.template, 'morse-songs/0.1.0');
});

test('command waits for ok, collects the lines before it; err rejects through bench()', async () => {
  const link = new FakeConsoleLink({ latency: 2 }); const d = new ConsoleDevice(link); d.onLog = () => {};
  await link.open(); await sleep(10);
  const r = await d.command('batt');
  assert.equal(r.ok, true); assert.match(r.lines.join(' '), /charging=no/);
  assert.match(await d.bench('batt'), /charger idle/);
  link.charging = true; assert.equal(await d.bench('batt'), 'charging');
  await assert.rejects(d.bench('key', { seconds: 99 }), /0 < s <= 60/);
  await assert.rejects(d.command('nonsense').then(r => { if (!r.ok) throw new Error(r.error); }), /unknown command/);
  assert.deepEqual(link.sent.slice(0, 2), ['batt', 'batt']);
});

test('key: the reply comes when the action ends (ok after the keyed time), and the status text is returned', async () => {
  const link = new FakeConsoleLink({ latency: 2 }); const d = new ConsoleDevice(link); const logs = []; d.onLog = (t, c) => logs.push([c, t]);
  await link.open(); await sleep(10);
  const t0 = Date.now();
  assert.equal(await d.bench('key', { seconds: 0.2 }), 'ok');
  assert.ok(Date.now() - t0 >= 180, 'waited for the keyed time');
  assert.ok(logs.some(([c, t]) => c === 'reply' && /keyed 0\.2 s/.test(t)), 'the immediate acknowledgement was logged');
  const st = await d.bench('status');
  assert.match(st, /revision=3/); assert.match(st, /i2c_write_us=\d+/);
});

test('commands are serialised: a second command waits for the first reply', async () => {
  const link = new FakeConsoleLink({ latency: 2 }); const d = new ConsoleDevice(link); d.onLog = () => {};
  await link.open(); await sleep(10);
  const a = d.bench('tone', { hz: 800, seconds: 0.15 }), b = d.bench('batt');
  const order = [];
  await Promise.all([a.then(() => order.push('tone')), b.then(() => order.push('batt'))]);
  assert.deepEqual(order, ['tone', 'batt']);
  assert.deepEqual(link.sent, ['tone 800 0.15', 'batt']);
});

test('a command with no reply times out with a readable error', async () => {
  const link = new FakeConsoleLink({ latency: 2 }); link._cmd = () => {};   // a dead firmware
  const d = new ConsoleDevice(link); d.onLog = () => {};
  await assert.rejects(d.command('status', { timeout: 50 }), /no reply to "status"/);
});

test('bootsel: sends the command, the port drops afterwards', async () => {
  const link = new FakeConsoleLink({ latency: 2 }); const d = new ConsoleDevice(link); d.onLog = () => {};
  let dropped = false; link.onDrop = () => { dropped = true; };
  await link.open(); await sleep(10);
  assert.equal(await d.bootsel(), true); assert.equal(link.bootsel, true);
  await sleep(80); assert.equal(dropped, true);
});

test('demoConsole follows the working config (template, callsign) and logs like a device', async () => {
  const { device, link } = demoConsole({ id: 'picofox-foxlibc' }, { template: 'popcorn', id: { callmessage: 'W1ABC FOX' } });
  const logs = []; device.onLog = (t, c) => logs.push([c, t]);
  await link.open(); await sleep(20);
  const b = logs.map(([, t]) => parseBanner(t)).find(Boolean);
  assert.equal(b.template, 'popcorn/0.1.0'); assert.equal(b.id, 'set');
  assert.equal(device.kind, 'demo');
  await device.close();
});

test('drawer send(): one write, after the fox has been quiet, and no second tx log line (the drawer logs it)', async () => {
  const link = new FakeConsoleLink({ latency: 5 }); const d = new ConsoleDevice(link); const logs = []; d.onLog = (t, cls) => logs.push([cls, t]);
  await link.open(); await sleep(50);
  link._emit('cycle 1 @ 146.5650 MHz\r\n');   // the fox is printing: the drawer must wait for ≥150 ms of silence
  const t0 = Date.now(); await d.send('status');
  assert.ok(Date.now() - t0 >= 120, `waited for quiet (${Date.now() - t0} ms)`);
  assert.deepEqual(link.sent.filter(l => l === 'status'), ['status'], 'written exactly once');
  assert.equal(logs.filter(([cls]) => cls === 'tx').length, 0, 'send() does not log a tx line itself');
});

test('files over the console: put is verified by size and crc, get reads it back, rm removes it, a put of fox.json reloads', async () => {
  const link = new FakeConsoleLink({ latency: 2 }); const d = new ConsoleDevice(link); const logs = []; d.onLog = (t, c) => logs.push([c, t]);
  await link.open(); await sleep(10);
  const text = JSON.stringify({ schema: 1, template: 'wifi-beacon', net: { kind: 'wifi-ap', ssid: 'W1ABC FOX DE W1ABC' }, note: 'x'.repeat(300) });
  assert.equal(await d.writeText('fox.json', text), text.length);
  assert.equal(await d.readText('fox.json'), text);
  const files = await d.list();
  assert.equal(files['fox.json'].size, text.length); assert.ok(files['README.txt']);
  assert.equal(await d.readText('images.bin'), null, 'a missing file reads as null, not an error');
  assert.equal(await d.remove('fox.json'), true); assert.equal(await d.readText('fox.json'), null);
  assert.equal(await d.remove('fox.json'), false, 'removing a missing file is not an error');
  await assert.rejects(d.writeText('code.py', 'print(1)'), /refused name/);
  const sent = link.sent.filter(l => l.startsWith('put ') || l === '.' || l.startsWith('get ') || l.startsWith('rm '));
  assert.deepEqual(sent.slice(0, 3), [`put fox.json ${text.length}`, '.', 'get fox.json'], 'the body went after the fox\'s `send`, ended by the dot line');
  await d.writeText('fox.json', text); await sleep(1100);
  assert.equal(link.reloads, 2, 'the fox reloads about a second after each fox.json put (two so far)');
  assert.ok(logs.some(([, t]) => /^FOX template=/.test(t)), 'and prints its banner again');
});

test('a get whose bytes do not match the announced size or crc is refused', async () => {
  const link = new FakeConsoleLink({ latency: 2 }); const d = new ConsoleDevice(link); d.onLog = () => {};
  await link.open(); await sleep(10);
  link.files.set('fox.json', new TextEncoder().encode('{"a":1}'));
  const orig = link._cmd.bind(link);
  link._cmd = line => { if (line === 'get fox.json') { link._emit('size=7 crc32=00000000\r\neyJhIjoxfQ==\r\n.\r\nok\r\n'); return; } orig(line); };
  await assert.rejects(d.readText('fox.json'), /crc/);
});

test('a console whose VFS doubles the carriage return (\\r\\r\\n per line) still deploys: `send` is matched and the body goes', async () => {
  // the ESP32 firmware before 0.1.18: every line reached the page as "...\r\r\n"; the page kept one \r and `send\r` was not `send`
  const link = new FakeConsoleLink({ boardId: 'esp32c3-foxlibc' });
  const feed = link._feed.bind(link); link._feed = bytes => feed(new TextEncoder().encode(new TextDecoder().decode(bytes).replace(/\r\n/g, '\r\r\n')));
  const d = new ConsoleDevice(link); await d.connect();
  const n = await d.writeText('fox.json', JSON.stringify({ template: 'wifi-beacon', id: { callmessage: 'W1ABC' } }));
  assert.ok(n > 0);
  const back = JSON.parse(new TextDecoder().decode(await d.readBytes('fox.json')));
  assert.equal(back.id.callmessage, 'W1ABC');
  await d.close();
});

test('setClock sends the page\'s wall time as `clock Y-M-DTh:m:s`; the fake reads it back and refuses a non-date', async () => {
  const link = new FakeConsoleLink({ latency: 2, boardId: 'esp32c3-foxlibc' }); const d = new ConsoleDevice(link); const sent = []; d.onLog = (t, c) => { if (c === 'tx') sent.push(t); };
  await d.setClock([2026, 12, 22, 0, 12, 34]);
  assert.ok(sent.includes('clock 2026-12-22T00:12:34'), sent.join('|'));
  const r = await d.command('clock'); assert.ok(r.ok && r.lines.join(' ').includes('clock=2026-12-22T00:12:34'), r.lines.join('|'));
  const bad = await d.command('clock now'); assert.ok(!bad.ok);
});
