// Ersatz für ESP Web Tools (install-button.js) im Test: verhält sich wie connect.ts –
// fragt navigator.serial.requestPort(), öffnet den Port, zeigt den Dialog, schließt am Ende den Port.
class InstallButton extends HTMLElement {
  connectedCallback() {
    if (this.renderRoot) return;
    this.renderRoot = this.attachShadow({ mode: 'open' });
    const slot = document.createElement('slot'); slot.name = 'activate';
    slot.addEventListener('click', async ev => {
      ev.preventDefault();
      let port;
      try { port = await navigator.serial.requestPort(); } catch (e) { window.__log.push('EWT requestPort error ' + e.message); return; }
      try { await port.open({ baudRate: 115200 }); } catch (e) { window.__log.push('EWT open error ' + e.message); return; }
      window.__log.push('EWT flasht ' + port.name);
      const el = document.createElement('ewt-install-dialog');
      el.textContent = 'Installer';
      document.body.appendChild(el);
      setTimeout(async () => { window.__flash(window.__FAKE.flashOk !== false); await port.close(); el.remove(); }, 700);
    });
    this.renderRoot.append(slot);
  }
}
customElements.define('esp-web-install-button', InstallButton);
