// English or German for the whole site. Loaded in <head> so the page never flashes the wrong language.
// The choice is remembered in this browser; the first visit follows the browser's language.
// ?lang=de or ?lang=en in a link sets it too.
//
// In the HTML:
//   <span data-l="en">Hello</span><span data-l="de">Hallo</span>   one of the two is shown
//   <h2 data-de="Teileliste">Parts list</h2>                         plain text swapped
//   data-de-alt, data-de-aria-label, data-de-title, data-de-placeholder   attributes swapped
// In scripts: pfLang.get() is "en" or "de"; pfLang.on(fn) runs fn after every switch.
(function () {
  var KEY = 'pf-lang', root = document.documentElement, subs = [];
  var ATTRS = ['alt', 'aria-label', 'title', 'placeholder'];
  function pick() {
    var q = /[?&]lang=(de|en)\b/.exec(location.search);
    if (q) { try { localStorage.setItem(KEY, q[1]); } catch (e) {} return q[1]; }
    try { var s = localStorage.getItem(KEY); if (s === 'de' || s === 'en') return s; } catch (e) {}
    var nav = (navigator.languages && navigator.languages[0]) || navigator.language || '';
    return /^de\b/i.test(nav) ? 'de' : 'en';
  }
  var cur = pick();
  function mark() {
    root.setAttribute('data-lang', cur);
    root.lang = cur === 'de' ? 'de-AT' : 'en';
  }
  function swap() {
    var sel = '[data-de]' + ATTRS.map(function (a) { return ',[data-de-' + a + ']'; }).join('');
    Array.prototype.forEach.call(document.querySelectorAll(sel), function (el) {
      if (el.hasAttribute('data-de')) {
        if (!el.hasAttribute('data-en')) el.setAttribute('data-en', el.textContent);
        el.textContent = el.getAttribute(cur === 'de' ? 'data-de' : 'data-en');
      }
      ATTRS.forEach(function (a) {
        if (!el.hasAttribute('data-de-' + a)) return;
        if (!el.hasAttribute('data-en-' + a)) el.setAttribute('data-en-' + a, el.getAttribute(a) || '');
        el.setAttribute(a, el.getAttribute((cur === 'de' ? 'data-de-' : 'data-en-') + a));
      });
    });
  }
  mark();
  if (document.readyState === 'loading') document.addEventListener('DOMContentLoaded', swap);
  else swap();
  window.pfLang = {
    get: function () { return cur; },
    locale: function () { return cur === 'de' ? 'de-AT' : 'en-GB'; },
    set: function (l) {
      if ((l !== 'de' && l !== 'en') || l === cur) return;
      cur = l;
      try { localStorage.setItem(KEY, l); } catch (e) {}
      mark(); swap();
      subs.forEach(function (f) { try { f(l); } catch (e) { console.error(e); } });
    },
    on: function (f) { subs.push(f); },
    refresh: swap
  };
})();
