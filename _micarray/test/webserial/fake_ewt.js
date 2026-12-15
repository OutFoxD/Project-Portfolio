// Ersatz für ESP Web Tools (install-button.js) im Test – verhält sich wie connect.ts / usb-serial:
// am Computer navigator.serial.requestPort() + port.open(), auf Android navigator.usb.requestDevice() und
// das USB-Gerät selbst öffnen. Dann Dialog, am Ende Port bzw. Gerät schließen und Dialog entfernen.
class InstallButton extends HTMLElement {
  connectedCallback() {
    if (this.renderRoot) return;
    this.renderRoot = this.attachShadow({ mode: 'open' });
    const slot = document.createElement('slot'); slot.name = 'activate';
    slot.addEventListener('click', async ev => {
      ev.preventDefault();
      const android = 'usb' in navigator && /Android/.test(navigator.userAgent);
      let port, done;
      try {
        if (android) {
          const d = await navigator.usb.requestDevice({ filters: [{ classCode: 2 }] });
          await d.open(); if (!d.configuration) await d.selectConfiguration(1);
          await d.claimInterface(0); await d.claimInterface(1);
          port = d; done = () => d.close();
        } else {
          port = await navigator.serial.requestPort();
          await port.open({ baudRate: 115200 }); done = () => port.close();
        }
      } catch (e) { window.__log.push('EWT Fehler ' + e.message); return; }
      window.__log.push('EWT flasht ' + port.name); window.__log.push('EWT manifest ' + this.getAttribute('manifest'));
      const el = document.createElement('ewt-install-dialog');
      el.textContent = 'Installer';
      document.body.appendChild(el);
      setTimeout(async () => { window.__flash(window.__FAKE.flashOk !== false); await done(); el.remove(); }, 700);
    });
    this.renderRoot.append(slot);
  }
}
customElements.define('esp-web-install-button', InstallButton);
