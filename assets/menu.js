// The three-bar menu on every page, with the EN/DE switch at the top.
// To add a page, add a line to PAGES: path, English title and line, German title and line.
// Closes with the X, Esc, a tap outside, a tap on a link, or a swipe to the right.
(function () {
  var PAGES = [
    ['', 'Home', 'Projects and how to reach me', 'Start', 'Projekte und wie du mich erreichst'],
    ['now/', 'Now', "What I'm up to at the moment", 'Jetzt', 'Was ich gerade mache'],
    ['bench/', 'Bench', "What's on the workbench", 'Werkbank', 'Was gerade auf der Werkbank liegt'],
    ['sds/', 'Safety – SDS', 'Werkstatt-Galaxie safety sheet (in German)', 'Safety – SDS', 'Werkstatt-Galaxie, Sicherheits-Merkblatt'],
    ['brompton/', 'Brompton build', 'Parts list with cost and weight', 'Brompton-Aufbau', 'Teileliste mit Preis und Gewicht'],
  ['brompton-colours/', 'Brompton colours', 'Try fork, frame and accent colours', 'Brompton-Farben', 'Gabel-, Rahmen- und Akzentfarben ausprobieren'],
    ['skitour/', 'Skitour', 'New snow, snow line and wind on a topo map', 'Skitour', 'Neuschnee, Schneefallgrenze und Wind auf der Topo-Karte'],
    ['bamlan/', 'BamLan', 'Web demo of my 3D printer app', 'BamLan', 'Web-Demo meiner 3D-Drucker-App'],
  ['micarray/', 'MicArray', 'Flash and set up the mic array over USB (in German)', 'MicArray', 'Mikrofon-Array im Browser über USB flashen und einstellen'],
    ['community/', 'Community ideas', 'Hackathon and maker meetup links', 'Community-Ideen', 'Links zu Hackathon und Maker-Treffen'],
  ];
  var ELSEWHERE = [
    ['https://shroomzn.app/', 'shroomzn.app', 'Mushroom weather for AT, DE, CH and CZ', 'shroomzn.app', 'Pilzwetter für AT, DE, CH und CZ'],
    ['#contact', 'Contact', 'Email, GitHub and Printables', 'Kontakt', 'E-Mail, GitHub und Printables'],
  ];
  var LANG = window.pfLang;

  var btn = document.querySelector('.pf-menu-btn');
  var me = document.currentScript;
  if (!btn || !me) return;
  var root = new URL('../', me.src);
  var here = location.pathname.replace(/index\.html$/, '');

  function both(en, de) {
    return '<span data-l="en">' + esc(en) + '</span><span data-l="de">' + esc(de) + '</span>';
  }
  function esc(t) { return String(t).replace(/&/g, '&amp;').replace(/</g, '&lt;'); }
  function item(href, title, desc, external, titleDe, descDe) {
    var a = document.createElement('a');
    a.href = href;
    if (external) a.rel = 'noopener';
    var url = new URL(href, location.href);
    if (!external && url.pathname.replace(/index\.html$/, '') === here && !url.hash) a.setAttribute('aria-current', 'page');
    a.innerHTML = '<span class="t">' + both(title, titleDe) + '</span><span class="d">' + both(desc, descDe) + '</span>';
    var li = document.createElement('li');
    li.appendChild(a);
    return li;
  }
  function list(rows, cls, build) {
    var ul = document.createElement('ul');
    ul.className = cls;
    rows.forEach(function (r) { ul.appendChild(build(r)); });
    return ul;
  }

  var wrap = document.createElement('div');
  wrap.className = 'pf-menu';
  wrap.id = 'pf-menu';
  wrap.hidden = true;
  wrap.innerHTML =
    '<div class="pf-menu-backdrop"></div>' +
    '<nav class="pf-menu-panel" role="dialog" aria-modal="true" aria-label="Menu" data-de-aria-label="Menü">' +
    '<div class="pf-menu-head">' +
    (LANG ? '<div class="pf-lang" role="group" aria-label="Language" data-de-aria-label="Sprache">' +
      '<button type="button" data-v="en" lang="en" aria-label="English">EN</button>' +
      '<button type="button" data-v="de" lang="de" aria-label="Deutsch">DE</button></div>' : '') +
    '<button type="button" class="pf-menu-close" aria-label="Close menu" data-de-aria-label="Menü schließen"><span></span><span></span></button></div>' +
    '</nav>';
  var panel = wrap.querySelector('.pf-menu-panel');
  var backdrop = wrap.querySelector('.pf-menu-backdrop');
  var closeBtn = wrap.querySelector('.pf-menu-close');
  panel.appendChild(list(PAGES, 'pf-menu-pages', function (r) {
    return item(new URL(r[0], root).href, r[1], r[2], false, r[3], r[4]);
  }));
  panel.appendChild(list(ELSEWHERE, 'pf-menu-else', function (r) {
    var ext = /^https?:/.test(r[0]);
    return item(ext ? r[0] : new URL(r[0], root).href, r[1], r[2], ext, r[3], r[4]);
  }));
  var hint = document.createElement('p');
  hint.className = 'pf-menu-hint';
  hint.innerHTML = both('Swipe right to close', 'Zum Schließen nach rechts wischen');
  panel.appendChild(hint);
  document.body.appendChild(wrap);

  // EN/DE switch. The contact section has its own anchor in each language.
  var contact = panel.querySelector('a[href$="#contact"]');
  function syncLang() {
    var l = LANG ? LANG.get() : 'en';
    Array.prototype.forEach.call(panel.querySelectorAll('.pf-lang button'), function (b) {
      b.setAttribute('aria-pressed', b.getAttribute('data-v') === l ? 'true' : 'false');
    });
    if (contact) contact.href = new URL(l === 'de' ? '#kontakt' : '#contact', root).href;
  }
  if (LANG) {
    Array.prototype.forEach.call(panel.querySelectorAll('.pf-lang button'), function (b) {
      b.addEventListener('click', function () { LANG.set(b.getAttribute('data-v')); });
    });
    LANG.on(syncLang);
    LANG.refresh();
  }
  syncLang();
  btn.hidden = false;
  btn.setAttribute('aria-controls', 'pf-menu');
  btn.setAttribute('aria-expanded', 'false');

  var still = window.matchMedia('(prefers-reduced-motion: reduce)');
  var inerted = [];
  var timer = null;

  function open() {
    clearTimeout(timer);
    wrap.hidden = false;
    panel.style.transform = '';
    backdrop.style.opacity = '';
    void wrap.offsetWidth;            // start the slide from off-screen
    wrap.classList.add('open');
    btn.setAttribute('aria-expanded', 'true');
    document.documentElement.classList.add('pf-menu-lock');
    Array.prototype.forEach.call(document.body.children, function (el) {
      if (el !== wrap && !el.inert) { el.inert = true; inerted.push(el); }
    });
    var cur = panel.querySelector('[aria-current="page"]');
    (cur || closeBtn).focus({ preventScroll: true });
  }
  function close(keepFocus) {
    if (wrap.hidden) return;
    wrap.classList.remove('open');
    btn.setAttribute('aria-expanded', 'false');
    document.documentElement.classList.remove('pf-menu-lock');
    inerted.forEach(function (el) { el.inert = false; });
    inerted = [];
    panel.style.transform = '';
    backdrop.style.opacity = '';
    timer = setTimeout(function () { wrap.hidden = true; }, still.matches ? 0 : 320);
    if (!keepFocus) btn.focus({ preventScroll: true });
  }

  btn.addEventListener('click', open);
  closeBtn.addEventListener('click', function () { close(); });
  backdrop.addEventListener('click', function () { close(); });
  document.addEventListener('keydown', function (e) {
    if (wrap.hidden) return;
    if (e.key === 'Escape') { e.preventDefault(); close(); return; }
    if (e.key !== 'Tab') return;
    var f = panel.querySelectorAll('a, button');
    var first = f[0], last = f[f.length - 1];
    if (e.shiftKey && document.activeElement === first) { e.preventDefault(); last.focus(); }
    else if (!e.shiftKey && document.activeElement === last) { e.preventDefault(); first.focus(); }
  });
  panel.addEventListener('click', function (e) {
    var a = e.target.closest('a');
    if (!a) return;
    if (dragged) { e.preventDefault(); return; }
    close(true);                       // same-page links (#contact) need the page back
  });

  // Swipe to close: the panel follows the finger, and closes if it went far or fast enough.
  var start = null, dragged = false, dx = 0;
  function down(e) {
    if (wrap.hidden || (e.pointerType === 'mouse' && e.button !== 0)) return;
    start = { x: e.clientX, y: e.clientY, id: e.pointerId, sliding: false, trail: [[e.timeStamp, e.clientX]] };
    dragged = false; dx = 0;
  }
  function move(e) {
    if (!start || e.pointerId !== start.id) return;
    dx = e.clientX - start.x;
    var dy = e.clientY - start.y;
    start.trail.push([e.timeStamp, e.clientX]);
    while (start.trail.length > 2 && e.timeStamp - start.trail[0][0] > 100) start.trail.shift();
    if (!start.sliding) {
      if (Math.abs(dx) < 8 || Math.abs(dx) < Math.abs(dy)) {
        if (Math.abs(dy) > 12) start = null;   // that was a scroll
        return;
      }
      start.sliding = true;
      wrap.classList.add('dragging');
      try { e.currentTarget.setPointerCapture(e.pointerId); } catch (err) {}
    }
    dragged = true;
    var x = Math.max(0, dx);
    panel.style.transform = 'translateX(' + x + 'px)';
    backdrop.style.opacity = String(Math.max(0, 1 - x / panel.offsetWidth));
  }
  function up(e) {
    if (!start || e.pointerId !== start.id) return;
    var s = start; start = null;
    wrap.classList.remove('dragging');
    if (!s.sliding) return;
    var t0 = s.trail[0];                 // speed over the last tenth of a second: a quick flick counts
    var speed = (e.clientX - t0[1]) / Math.max(1, e.timeStamp - t0[0]);
    if (dx > panel.offsetWidth * 0.28 || speed > 0.45) close();
    else { panel.style.transform = ''; backdrop.style.opacity = ''; }
    setTimeout(function () { dragged = false; }, 0);
  }
  [panel, backdrop].forEach(function (el) {
    el.addEventListener('pointerdown', down);
    el.addEventListener('pointermove', move);
    el.addEventListener('pointerup', up);
    el.addEventListener('pointercancel', up);
  });
})();
