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
  const dev = { fw: P.fw, elf: P.elf, mode: P.mode || 'ok', rom: false, bootAt: 0, booted: false, sig: { dtr: false, rts: false }, held: false };
  let pushNow = null;                                  // an den gerade offenen Port senden
  const bootLines = () => pushNow && pushNow('ESP-ROM:esp32s3-20210327\nrst:0x1 (POWERON),boot:0x8 (SPI_FAST_FLASH_BOOT)\n# MicArray ' + dev.fw + ' (' + dev.elf + ') startet …\n');
  const romLines = () => pushNow && pushNow('ESP-ROM:esp32s3-20210327\nrst:0x1 (POWERON),boot:0x0 (DOWNLOAD(USB/UART0))\nwaiting for download\n');
  function signals(dtr, rts) {                         // Auto-Reset-Schaltung bzw. USB-Buchse des ESP
    dev.sig = { dtr, rts };
    if (rts && !dtr) { dev.held = true; return; }
    if (dev.held) {
      dev.held = false;
      if (dtr) { dev.mode = 'rom'; log('RESET Flash-Modus'); romLines(); }
      else { if (dev.mode === 'rom') dev.mode = 'ok'; dev.bootAt = Date.now() + (P.resetBootMs || 600); log('RESET normal'); bootLines(); }
    }
  }
  function opened(push) {
    pushNow = push;
    if (dev.mode === 'rom') setTimeout(romLines, 50);
    else if (P.lateMs && !dev.booted) { dev.booted = true; dev.bootAt = Date.now() + P.lateMs; setTimeout(bootLines, 50); }
  }
  const ROM = { usbVendorId: 0x303A, usbProductId: 0x1001 };
  // was die Firmware auf eine Zeile antwortet; push(text) schickt zurück
  function firmware(name, line, push) {
    log('> ' + name + ' ' + line);
    if (dev.rom || dev.mode === 'silent' || dev.mode === 'rom') return;
    if (Date.now() < dev.bootAt) return;               // startet noch
    if (line === 'BOOTLOADER') { window.__toRom(); return; }
    const tag = line.startsWith('@') ? line.slice(1).split(' ')[0] : null;
    const r = tag && P.replies[tag];
    if (tag === 'info') setTimeout(() => push('@info ' + JSON.stringify({ ...P.replies.info, fw: dev.fw, elf: dev.elf }) + '\n'), 30);
    else if (r) setTimeout(() => push('@' + tag + ' ' + JSON.stringify(r) + '\n'), 30);
  }
  window.__picks = 0;
  const ev = new EventTarget();

  // ---------- Web Serial (Computer) ----------
  function makePort(ids, name) {
    let push = null;
    const port = {
      name, readable: null, writable: null, opened: false,
      getInfo: () => ids,
      async open() {
        if (port.opened) throw Object.assign(new Error('already open'), { name: 'InvalidStateError' });
        if (!window.__present.includes(port)) throw Object.assign(new Error('device lost'), { name: 'NetworkError' });
        port.opened = true; log('open ' + name);
        port.readable = new ReadableStream({ start(c) { push = t => { try { c.enqueue(enc.encode(t)); } catch (e) { } }; port._close = () => { try { c.close(); } catch (e) { } }; } });
        port.writable = new WritableStream({ write(chunk) { for (const l of dec.decode(chunk).split('\n')) if (l) firmware(name, l, t => push && push(t)); } });
        opened(t => push && push(t));
      },
      async close() { if (!port.opened) throw Object.assign(new Error('not open'), { name: 'InvalidStateError' }); port.opened = false; port._close && port._close(); port.readable = null; port.writable = null; log('close ' + name); },
      async setSignals(s) {
        log('signals ' + JSON.stringify(s));
        signals(s.dataTerminalReady ?? dev.sig.dtr, s.requestToSend ?? dev.sig.rts);
      },
    };
    return port;
  }

  // ---------- WebUSB (Android): CDC-ACM-Gerät mit Steuer- und Datenschnittstelle ----------
  function makeUsb(ids, name) {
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
        d.opened = true; log('usb open ' + name); opened(pushData);
      },
      async close() { d.opened = false; d.claimed.clear(); queue = []; if (waiter) { const w = waiter; waiter = null; w(new DOMException('closed', 'AbortError')); } log('usb close ' + name); },
      async selectConfiguration() { d.configuration = cdc; },
      async claimInterface(n) { if (!d.opened) throw new DOMException('not open', 'InvalidStateError'); if (d.claimed.has(n)) throw new DOMException('claimed', 'InvalidStateError'); d.claimed.add(n); },
      async releaseInterface(n) { d.claimed.delete(n); },
      async controlTransferOut(setup) { if (!d.opened) throw new DOMException('not open', 'InvalidStateError'); if (setup.request === 0x22) { log('usb signals ' + setup.value); signals(!!(setup.value & 1), !!(setup.value & 2)); } return { status: 'ok' }; },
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
        for (const l of dec.decode(data).split('\n')) if (l) firmware(name, l, pushData);
        return { status: 'ok', bytesWritten: data.byteLength };
      },
    };
    return d;
  }

  const usb = P.transport === 'usb';
  const make = usb ? makeUsb : makePort;
  const main = make(P.ids, 'main');
  const rom = make(ROM, 'rom');
  window.__present = P.plugLater ? [] : [main];
  window.__plug = () => { window.__present = [main]; ev.dispatchEvent(Object.assign(new Event('connect'), { device: main, port: main })); };
  window.__granted = P.granted ? [main] : [];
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
