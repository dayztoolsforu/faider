// Faider for Stream Deck: keys that send Faider commands over its WebSocket (127.0.0.1:7290, or
// FAIDER_PORT). No dependencies: Stream Deck's own Node runs it, and the WebSocket client is here.
//
// Actions (settings come from the property inspector, pi.html):
//   dev.faider.param   set a parameter:   { node, slot, param, value }
//   dev.faider.bypass  toggle a section:  { node, slot }
//   dev.faider.mute    toggle a device's mute: { device }
'use strict';

const net = require('net');
const crypto = require('crypto');

// ---- a minimal WebSocket client (RFC 6455, text frames) ----
function connect(port, onOpen, onMessage, onClose) {
  const key = crypto.randomBytes(16).toString('base64');
  const socket = net.connect(port, '127.0.0.1');
  let open = false;
  let buffer = Buffer.alloc(0);
  let partial = '';
  const ws = {
    send(text) {
      if (!open) return false;
      const payload = Buffer.from(text, 'utf8');
      const mask = crypto.randomBytes(4);
      let head;
      if (payload.length < 126) head = Buffer.from([0x81, 0x80 | payload.length]);
      else if (payload.length < 65536) {
        head = Buffer.alloc(4);
        head[0] = 0x81; head[1] = 0x80 | 126; head.writeUInt16BE(payload.length, 2);
      } else {
        head = Buffer.alloc(10);
        head[0] = 0x81; head[1] = 0x80 | 127; head.writeBigUInt64BE(BigInt(payload.length), 2);
      }
      const body = Buffer.alloc(payload.length);
      for (let i = 0; i < payload.length; i++) body[i] = payload[i] ^ mask[i % 4];
      socket.write(Buffer.concat([head, mask, body]));
      return true;
    },
    close() { socket.destroy(); },
  };
  socket.on('connect', () => {
    socket.write(`GET / HTTP/1.1\r\nHost: 127.0.0.1:${port}\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n` +
                 `Sec-WebSocket-Key: ${key}\r\nSec-WebSocket-Version: 13\r\n\r\n`);
  });
  socket.on('data', (chunk) => {
    buffer = Buffer.concat([buffer, chunk]);
    if (!open) {
      const end = buffer.indexOf('\r\n\r\n');
      if (end < 0) return;
      const head = buffer.slice(0, end).toString();
      buffer = buffer.slice(end + 4);
      const expected = crypto.createHash('sha1').update(key + '258EAFA5-E914-47DA-95CA-C5AB0DC85B11').digest('base64');
      if (!/ 101 /.test(head.split('\r\n')[0]) || !head.includes(expected)) { socket.destroy(); return; }
      open = true;
      onOpen(ws);
    }
    for (;;) {
      if (buffer.length < 2) return;
      const fin = (buffer[0] & 0x80) !== 0, opcode = buffer[0] & 0x0f;
      let n = buffer[1] & 0x7f, at = 2;
      if (n === 126) { if (buffer.length < 4) return; n = buffer.readUInt16BE(2); at = 4; }
      else if (n === 127) { if (buffer.length < 10) return; n = Number(buffer.readBigUInt64BE(2)); at = 10; }
      if (buffer.length < at + n) return;
      const payload = buffer.slice(at, at + n);
      buffer = buffer.slice(at + n);
      if (opcode === 0x8) { socket.destroy(); return; }
      if (opcode === 0x1 || opcode === 0x0) {
        partial += payload.toString('utf8');
        if (fin) { const text = partial; partial = ''; onMessage(text); }
      }
    }
  });
  socket.on('close', () => { const was = open; open = false; onClose(was); });
  socket.on('error', () => {});
  return ws;
}

// ---- arguments from Stream Deck: -port P -pluginUUID U -registerEvent E -info I ----
const args = {};
for (let i = 2; i + 1 < process.argv.length; i += 2) args[process.argv[i].replace(/^-/, '')] = process.argv[i + 1];
const faiderPort = Number(process.env.FAIDER_PORT || 7290);

let deck = null;
let faider = null;
const settings = new Map();   // context -> settings
const bypassed = new Map();   // context -> last known state
const muted = new Map();
const pending = new Map();    // request id -> context
let nextId = 1;

function toDeck(message) { if (deck) deck.send(JSON.stringify(message)); }

function toFaider(context, command) {
  if (!faider || !faider.send(JSON.stringify({ ...command, id: nextId }))) {
    toDeck({ event: 'showAlert', context });
    return;
  }
  pending.set(nextId++, context);
}

function connectFaider() {
  faider = connect(faiderPort, () => {}, (text) => {
    let reply;
    try { reply = JSON.parse(text); } catch { return; }
    if (reply.event) { followEvent(reply); return; }
    const context = pending.get(reply.id);
    pending.delete(reply.id);
    if (context) toDeck({ event: reply.ok ? 'showOk' : 'showAlert', context });
  }, () => { faider = null; setTimeout(connectFaider, 2000); });
}

// Something else changed what a key shows (the console, MIDI, another key): follow it.
function followEvent(e) {
  for (const [context, s] of settings) {
    if (e.event === 'bypass' && Number(s.node) === e.node && Number(s.slot) === e.slot && bypassed.has(context)) {
      bypassed.set(context, e.bypassed);
      toDeck({ event: 'setState', context, payload: { state: e.bypassed ? 1 : 0 } });
    }
    if (e.event === 'deviceMuted' && String(s.device) === e.device && muted.has(context)) {
      muted.set(context, e.muted);
      toDeck({ event: 'setState', context, payload: { state: e.muted ? 1 : 0 } });
    }
  }
}

function keyDown(action, context) {
  const s = settings.get(context) || {};
  const num = (v) => Number(v);
  if (action === 'dev.faider.param') {
    toFaider(context, { cmd: 'setParam', node: num(s.node), slot: num(s.slot), param: num(s.param), value: num(s.value) });
  } else if (action === 'dev.faider.bypass') {
    const next = !bypassed.get(context);
    bypassed.set(context, next);
    toFaider(context, { cmd: 'setBypassed', node: num(s.node), slot: num(s.slot), bypassed: next });
    toDeck({ event: 'setState', context, payload: { state: next ? 1 : 0 } });
  } else if (action === 'dev.faider.mute') {
    const next = !muted.get(context);
    muted.set(context, next);
    toFaider(context, { cmd: 'setMuted', device: String(s.device || ''), muted: next });
    toDeck({ event: 'setState', context, payload: { state: next ? 1 : 0 } });
  }
}

if (args.port) {
  deck = connect(Number(args.port), (ws) => {
    ws.send(JSON.stringify({ event: args.registerEvent, uuid: args.pluginUUID }));
  }, (text) => {
    let m;
    try { m = JSON.parse(text); } catch { return; }
    if (m.payload && m.payload.settings) settings.set(m.context, m.payload.settings);
    if (m.event === 'willAppear' && m.action === 'dev.faider.bypass' && !bypassed.has(m.context)) bypassed.set(m.context, false);
    if (m.event === 'willAppear' && m.action === 'dev.faider.mute' && !muted.has(m.context)) muted.set(m.context, false);
    if (m.event === 'keyDown') keyDown(m.action, m.context);
    if (m.event === 'willDisappear') settings.delete(m.context);
  }, () => process.exit(0));  // Stream Deck went away: so does the plugin
  connectFaider();
}

module.exports = { connect };
