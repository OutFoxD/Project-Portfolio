// Nachgebautes Gerät hinter Web Serial: Firmware antwortet auf @info/@status/@settings/@diag,
// "BOOTLOADER" schickt es (bei TinyUSB) in den Flash-Modus = neuer Port; ein falscher Installer "flasht".
(() => {
  const P = window.__FAKE;
  const enc = new TextEncoder(), dec = new TextDecoder();
  window.__log = [];
  const log = m => window.__log.push(m);
  const dev = { fw: P.fw, elf: P.elf, mode: P.mode || 'ok', rom: false };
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
        port.writable = new WritableStream({ write(chunk) {
          for (const l of dec.decode(chunk).split('\n')) {
            if (!l) continue;
            log('> ' + name + ' ' + l);
            if (dev.rom || dev.mode === 'silent') continue;
            if (l === 'BOOTLOADER') { window.__toRom(); continue; }
            const tag = l.startsWith('@') ? l.slice(1).split(' ')[0] : null;
            const r = tag && P.replies[tag];
            if (tag === 'info') setTimeout(() => push && push('@info ' + JSON.stringify({ ...P.replies.info, fw: dev.fw, elf: dev.elf }) + '\n'), 30);
            else if (r) setTimeout(() => push && push('@' + tag + ' ' + JSON.stringify(r) + '\n'), 30);
          }
        } });
      },
      async close() { if (!port.opened) throw Object.assign(new Error('not open'), { name: 'InvalidStateError' }); port.opened = false; port._close && port._close(); port.readable = null; port.writable = null; log('close ' + name); },
      async setSignals(s) { log('signals ' + JSON.stringify(s)); },
    };
    return port;
  }
  const main = makePort(P.ids, 'main');
  const rom = makePort({ usbVendorId: 0x303A, usbProductId: 0x1001 }, 'rom');
  window.__present = [main];
  window.__granted = P.granted ? [main] : [];
  window.__toRom = () => {                           // TinyUSB-Firmware -> Flash-Modus: neues USB-Gerät
    log('-> Flash-Modus');
    window.__present = [rom]; dev.rom = true;
    if (window.__granted.includes(main) && P.romGranted) window.__granted.push(rom);
  };
  window.__flash = ok => {                            // was der Installer am Ende tut
    if (ok) { dev.fw = P.newFw; dev.elf = P.newElf; }
    dev.rom = false;
    if (P.afterIds) { window.__present = [rom]; }     // ab 2.3: derselbe Port wie im Flash-Modus
  };
  window.__picks = 0;
  Object.defineProperty(navigator, 'serial', { configurable: true, value: {
    async requestPort(opts) {
      window.__picks++; log('PICKER ' + JSON.stringify(opts || {}));
      const p = window.__present[0];
      if (!window.__granted.includes(p)) window.__granted.push(p);
      return p;
    },
    async getPorts() { return window.__granted.filter(p => window.__present.includes(p)); },
  } });
})();
