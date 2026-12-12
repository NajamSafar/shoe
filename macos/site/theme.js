/* Shared System / Light / Dark appearance toggle for Shoe website & docs */
(function () {
  var root = document.documentElement;
  var modeBtn = document.getElementById('mode-toggle');
  if (!modeBtn) return;

  var colorScheme = window.matchMedia
    ? window.matchMedia('(prefers-color-scheme: dark)')
    : { matches: false };

  var systemSvg = '<svg width="16" height="16" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><circle cx="12" cy="12" r="9"/><path d="M12 3a9 9 0 0 1 0 18z" fill="currentColor" stroke="none"/></svg>';
  var sunSvg = '<svg width="16" height="16" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><circle cx="12" cy="12" r="5"/><line x1="12" y1="1" x2="12" y2="3"/><line x1="12" y1="21" x2="12" y2="23"/><line x1="4.22" y1="4.22" x2="5.64" y2="5.64"/><line x1="18.36" y1="18.36" x2="19.78" y2="19.78"/><line x1="1" y1="12" x2="3" y2="12"/><line x1="21" y1="12" x2="23" y2="12"/><line x1="4.22" y1="19.78" x2="5.64" y2="18.36"/><line x1="18.36" y1="5.64" x2="19.78" y2="4.22"/></svg>';
  var moonSvg = '<svg width="16" height="16" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="M21 12.79A9 9 0 1 1 11.21 3 7 7 0 0 0 21 12.79z"/></svg>';

  function getSavedMode() {
    try {
      var m = localStorage.getItem('shoe-site-mode');
      return m === 'light' || m === 'dark' ? m : 'system';
    } catch (e) {
      return 'system';
    }
  }

  function applyMode(pref) {
    var isDark = pref === 'dark' || (pref === 'system' && colorScheme.matches);
    if (isDark) root.setAttribute('data-mode', 'dark');
    else root.removeAttribute('data-mode');

    modeBtn.innerHTML = pref === 'system' ? systemSvg : pref === 'dark' ? moonSvg : sunSvg;
    var label = pref === 'system'
      ? 'Theme: System (auto)'
      : pref === 'dark'
        ? 'Theme: Dark'
        : 'Theme: Light';
    modeBtn.setAttribute('aria-label', label);
    modeBtn.setAttribute('title', label);

    var meta = document.querySelector('meta[name="theme-color"]');
    if (meta) meta.setAttribute('content', isDark ? '#080809' : '#ffffff');
  }

  applyMode(getSavedMode());

  if (colorScheme.addEventListener) {
    colorScheme.addEventListener('change', function () {
      if (getSavedMode() === 'system') applyMode('system');
    });
  }

  modeBtn.addEventListener('click', function () {
    var cur = getSavedMode();
    var order = colorScheme.matches ? ['system', 'light', 'dark'] : ['system', 'dark', 'light'];
    var next = order[(order.indexOf(cur) + 1) % order.length];
    try {
      if (next === 'system') localStorage.removeItem('shoe-site-mode');
      else localStorage.setItem('shoe-site-mode', next);
    } catch (e) {}
    applyMode(next);
  });
})();
