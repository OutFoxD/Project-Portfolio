// Nachgebautes Gerät hinter Web Serial (Computer) bzw. WebUSB (Android): Die Firmware antwortet auf
// @info/@status/@settings/@diag; "BOOTLOADER" schickt sie (TinyUSB) in den Flash-Modus = neues USB-Gerät;
// window.__flash(ok) ist das, was der Installer am Ende tut. __FAKE.transport: 'serial' (Standard) oder 'usb'.
(() => {
  const P = window.__FAKE;
  const enc = new TextEncoder(), dec = new TextDecoder();
  window.__log = [];
  const log = m => window.__log.push(m);
  // mode: 'ok', 'silent' (hängt), 'rom' (steht im Flash-Modus: "waiting for download", antwortet nie).
  // P.lateMs: die Firmware startet beim ersten Öffnen gerade erst und antwortet so lange nicht (Startmeldungen kommen).
  // P.lateAfterFlash: dasselbe nach dem Installieren. Steuerleitungen: RTS an + DTR aus = RESET gedrückt.
  const mkDev = (o, device) => ({ fw: o.fw, elf: o.elf, mode: o.mode || 'ok', rom: false, bootAt: 0, booted: false,
                                   sig: { dtr: false, rts: false }, held: false, push: null, device });
  const dev = mkDev(P, P.replies.info.device);
  const dev2 = P.second ? mkDev(P.second, P.second.device) : null;
  const bootLines = d => d.push && d.push('ESP-ROM:esp32s3-20210327\nrst:0x1 (POWERON),boot:0x8 (SPI_FAST_FLASH_BOOT)\n# MicArray ' + d.fw + ' (' + d.elf + ') startet …\n');
  const romLines = d => d.push && d.push('ESP-ROM:esp32s3-20210327\nrst:0x1 (POWERON),boot:0x0 (DOWNLOAD(USB/UART0))\nwaiting for download\n');
  function signals(d, dtr, rts) {                      // Auto-Reset-Schaltung bzw. USB-Buchse des ESP
    d.sig = { dtr, rts };
    if (rts && !dtr) { d.held = true; return; }
    if (d.held) {
      d.held = false;
      if (dtr) { d.mode = 'rom'; log('RESET Flash-Modus'); romLines(d); }
      else { if (d.mode === 'rom') d.mode = 'ok'; d.bootAt = Date.now() + (P.resetBootMs || 600); log('RESET normal'); bootLines(d); }
    }
  }
  function opened(d, push) {
    d.push = push;
    if (d.mode === 'rom') setTimeout(() => romLines(d), 50);
    else if (P.lateMs && d === dev && !d.booted) { d.booted = true; d.bootAt = Date.now() + P.lateMs; setTimeout(() => bootLines(d), 50); }
  }
  const ROM = { usbVendorId: 0x303A, usbProductId: 0x1001 };
  // was die Firmware auf eine Zeile antwortet; push(text) schickt zurück
  function firmware(d, name, line, push) {
    log('> ' + name + ' ' + line);
    if (d.rom || d.mode === 'silent' || d.mode === 'rom') return;
    if (Date.now() < d.bootAt) return;                 // startet noch
    if (line === 'BOOTLOADER') { window.__toRom(); return; }
    const tag = line.startsWith('@') ? line.slice(1).split(' ')[0] : null;
    if (tag && DYN[tag]) {                             // Antworten, die vom Zustand abhängen (ab Firmware 2.5)
      const out = DYN[tag](line.slice(tag.length + 2), d);
      setTimeout(() => push('@' + tag + ' ' + JSON.stringify(out) + '\n'), 20);
      return;
    }
    const r = tag && P.replies[tag];
    if (tag === 'info') setTimeout(() => push('@info ' + JSON.stringify({ ...P.replies.info, device: d.device, fw: d.fw, elf: d.elf }) + '\n'), 30);
    else if (tag === 'status') setTimeout(() => push('@status ' + JSON.stringify({ ...r, device: d.device, fw: d.fw,
        ...(P.clips ? { clips: { ready: true, busy: !!P.clipsRec, rec_s: 0, n: window.__clipList.length, free_kb: 8000, ...(P.clipMeta ? { rec: P.clipsRec || 0 } : {}) } } : {}) }) + '\n'), 30);
    else if (r) setTimeout(() => push('@' + tag + ' ' + JSON.stringify(r) + '\n'), 30);
  }
  // ---------- ab 2.5: Pegel 4×/s mit Richtung, Kurzaufnahmen ----------
  // P.lvl: {rms:[4 Werte], dir:{deg,conf}|null} – ohne P.lvl antwortet das Gerät wie ältere Firmware ("unbekannt").
  // window.__dir überschreibt die Richtung zur Laufzeit. P.clips: {name: Base64 der .ima-Datei}.
  window.__lvlN = 0; window.__dir = undefined;
  // P.clipMeta: {name: {rec, part, secs}} – Firmware ab 2.6 (Aufnahmen in Teilen); P.clipsRec: Aufnahme, die gerade läuft
  window.__clipList = P.clips ? Object.keys(P.clips).map((name, i) => ({ name, bytes: atob(P.clips[name]).length, secs: 1.0, time: 1765800000 + i * 60,
    ...(P.clipMeta ? { rec: 0, part: 1, ...(P.clipMeta[name] || {}) } : {}) })).reverse() : [];
  const clipBytes = {};
  const DYN = {
    lvl(arg, d) {
      window.__lvlN++;
      if (!P.lvl) return { ok: false, error: 'unbekannt' };
      const j = () => Math.random() * 2 - 1;
      return { ok: true, seq: window.__lvlN, level: Math.max(...P.lvl.rms) + j(), mics: P.lvl.rms.map(v => ({ rms: v + j(), peak: v + 9 + j(), clip: 0 })),
               dir: window.__dir !== undefined ? window.__dir : P.lvl.dir };
    },
    clips() {
      if (!P.clips) return { ok: false, error: 'unbekannt' };
      return { ready: true, busy: !!P.clipsRec, kind: P.clipsRec ? 'rec' : '', rec_s: 0, max_s: 30, back_s: 15, total_kb: 9216, free_kb: 8000, reserve_kb: 768, current: '',
               ...(P.clipMeta ? { rec: P.clipsRec || 0, part: 0 } : {}), clips: window.__clipList };
    },
    clipget(arg) {
      const [name, off, len] = arg.split(' '); window.__clipgets = (window.__clipgets || 0) + 1;
      if (!P.clips || !P.clips[name]) return { ok: false, error: 'nicht gefunden' };
      const b = clipBytes[name] = clipBytes[name] || atob(P.clips[name]);
      const part = b.slice(+off, +off + Math.min(2048, +len));
      return { ok: true, f: name, off: +off, n: part.length, total: b.length, b64: btoa(part) };
    },
    clipdel(arg) {
      const i = window.__clipList.findIndex(c => c.name === arg); if (i < 0) return { ok: false, error: 'Löschen fehlgeschlagen' };
      window.__clipList.splice(i, 1); return { ok: true };
    },
  };
  window.__picks = 0;
  const forgot = p => { window.__granted = window.__granted.filter(x => x !== p); };
  const ev = new EventTarget();

  // ---------- Web Serial (Computer) ----------
  function makePort(ids, name, d) {
    let push = null;
    const port = {
      name, readable: null, writable: null, opened: false,
      getInfo: () => ids,
      async open() {
        if (port.opened) throw Object.assign(new Error('already open'), { name: 'InvalidStateError' });
        if (!window.__present.includes(port)) throw Object.assign(new Error('device lost'), { name: 'NetworkError' });
        port.opened = true; log('open ' + name);
        port.readable = new ReadableStream({ start(c) { push = t => { try { c.enqueue(enc.encode(t)); } catch (e) { } }; port._close = () => { try { c.close(); } catch (e) { } }; } });
        port.writable = new WritableStream({ write(chunk) { for (const l of dec.decode(chunk).split('\n')) if (l) firmware(d, name, l, t => push && push(t)); } });
        opened(d, t => push && push(t));
      },
      async close() { if (!port.opened) throw Object.assign(new Error('not open'), { name: 'InvalidStateError' }); port.opened = false; port._close && port._close(); port.readable = null; port.writable = null; log('close ' + name); },
      ...(P.noForget ? {} : { async forget() { log('forget ' + name); if (port.opened) await port.close(); forgot(port); } }),
      async setSignals(s) {
        log('signals ' + JSON.stringify(s));
        signals(d, s.dataTerminalReady ?? d.sig.dtr, s.requestToSend ?? d.sig.rts);
      },
    };
    return port;
  }

  // ---------- WebUSB (Android): CDC-ACM-Gerät mit Steuer- und Datenschnittstelle ----------
  function makeUsb(ids, name, dv) {
    let queue = [], waiter = null;
    const pushData = t => { queue.push(enc.encode(t)); if (waiter) { const w = waiter; waiter = null; w(); } };
    const cdc = { interfaces: [
      { interfaceNumber: 0, alternates: [{ interfaceClass: 2, endpoints: [{ type: 'interrupt', direction: 'in', endpointNumber: 3, packetSize: 8 }] }] },
      { interfaceNumber: 1, alternates: [{ interfaceClass: 10, endpoints: [{ type: 'bulk', direction: 'in', endpointNumber: 1, packetSize: 64 }, { type: 'bulk', direction: 'out', endpointNumber: 2, packetSize: 64 }] }] }] };
    const d = {
      name, vendorId: ids.usbVendorId, productId: ids.usbProductId, deviceClass: 0, productName: name,
      configurations: [cdc], configuration: null, opened: false, claimed: new Set(),
      async open() {
        if (!window.__present.includes(d)) throw new DOMException('gone', 'NotFoundError');
        if (P.hangOpen) { log('usb open hängt'); return new Promise(() => { }); }       // z. B. Android wartet auf Freigabe
        if (d._opening) throw new DOMException('An operation that changes the device state is in progress.', 'InvalidStateError');
        d._opening = true; await new Promise(r => setTimeout(r, 80)); d._opening = false;  // dauert etwas
        d.opened = true; log('usb open ' + name); opened(dv, pushData);
      },
      async close() { d.opened = false; d.claimed.clear(); queue = []; if (waiter) { const w = waiter; waiter = null; w(new DOMException('closed', 'AbortError')); } log('usb close ' + name); },
      async selectConfiguration() { d.configuration = cdc; },
      ...(P.noForget ? {} : { async forget() { log('forget ' + name); if (d.opened) await d.close(); forgot(d); } }),
      async claimInterface(n) { if (!d.opened) throw new DOMException('not open', 'InvalidStateError'); if (d.claimed.has(n)) throw new DOMException('claimed', 'InvalidStateError'); d.claimed.add(n); },
      async releaseInterface(n) { d.claimed.delete(n); },
      async controlTransferOut(setup) { if (!d.opened) throw new DOMException('not open', 'InvalidStateError'); if (setup.request === 0x22) { log('usb signals ' + setup.value); signals(dv, !!(setup.value & 1), !!(setup.value & 2)); } return { status: 'ok' }; },
      async transferIn() {
        for (;;) {
          if (!d.opened) throw new DOMException('closed', 'AbortError');
          if (queue.length) { const b = queue.shift(); return { status: 'ok', data: new DataView(b.buffer) }; }
          const err = await new Promise(r => { waiter = r; });
          if (err) throw err;
        }
      },
      async transferOut(ep, data) {
        if (!d.opened || !d.claimed.has(1)) throw new DOMException('not claimed', 'InvalidStateError');
        for (const l of dec.decode(data).split('\n')) if (l) firmware(dv, name, l, pushData);
        return { status: 'ok', bytesWritten: data.byteLength };
      },
    };
    return d;
  }

  const usb = P.transport === 'usb';
  const make = usb ? makeUsb : makePort;
  const main = make(P.ids, 'main', dev);
  const rom = make(ROM, 'rom', dev);
  const second = dev2 ? make(P.second.ids, 'second', dev2) : null;
  window.__present = (P.plugLater ? [] : [main]).concat(second ? [second] : []);
  window.__plug = () => { window.__present = [main]; ev.dispatchEvent(Object.assign(new Event('connect'), { device: main, port: main })); };
  window.__granted = (P.granted ? [main] : []).concat(second && P.second.granted ? [second] : []);
  window.__toRom = () => {                           // TinyUSB-Firmware -> Flash-Modus: neues USB-Gerät
    log('-> Flash-Modus');
    window.__present = [rom]; dev.rom = true;
    if (usb && main.opened) main.close();
    if (window.__granted.includes(main) && P.romGranted) window.__granted.push(rom);
  };
  window.__flash = ok => {                            // was der Installer am Ende tut
    if (ok) { dev.fw = P.newFw; dev.elf = P.newElf; }
    dev.rom = false;
    if (P.lateAfterFlash) dev.bootAt = Date.now() + P.lateAfterFlash;
    if (P.afterIds) {                                 // ab 2.3: derselbe Port wie im Flash-Modus
      window.__present = [rom];
      if (P.sameDevice && window.__granted.includes(main) && !window.__granted.includes(rom)) window.__granted.push(rom);
      setTimeout(() => ev.dispatchEvent(Object.assign(new Event('connect'), { device: rom, port: rom })), 50);
    }
  };
  const pick = (filters) => {
    window.__picks++; log('PICKER ' + JSON.stringify(filters || {}));
    // Android: nach der Geräteauswahl wird die Seite wieder sichtbar (visibilitychange) – darf nicht doppelt verbinden
    if (P.visDuringPick) setTimeout(() => document.dispatchEvent(new Event('visibilitychange')), 0);
    const p = window.__present[0];
    if (!window.__granted.includes(p)) window.__granted.push(p);
    return p;
  };
  const evApi = { addEventListener: (t, f) => ev.addEventListener(t, f), removeEventListener: (t, f) => ev.removeEventListener(t, f) };
  if (usb) {
    // Android: Web Serial gibt es, aber nur für Bluetooth – USB-Geräte gibt es nur über WebUSB
    Object.defineProperty(navigator, 'serial', { configurable: true, value: { ...evApi,
      async requestPort() { log('BLUETOOTH-PICKER'); throw new DOMException('No port selected', 'NotFoundError'); },
      async getPorts() { return []; } } });
    Object.defineProperty(navigator, 'usb', { configurable: true, value: { ...evApi,
      async requestDevice(o) { return pick(o && o.filters); },
      async getDevices() { return window.__granted.filter(p => window.__present.includes(p)); } } });
  } else {
    Object.defineProperty(navigator, 'serial', { configurable: true, value: { ...evApi,
      async requestPort(opts) { return pick(opts && opts.filters); },
      async getPorts() { return window.__granted.filter(p => window.__present.includes(p)); } } });
  }
})();
