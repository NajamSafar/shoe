/* Shared interactive Quake Terminal overlay for Shoe landing page & docs */
(function () {
  var siteRoot = document.body.getAttribute('data-site-root') || '';
  var quake = document.getElementById('quake');

  if (!quake) {
    quake = document.createElement('dialog');
    quake.id = 'quake';
    quake.setAttribute('aria-label', 'Quake terminal');
    quake.innerHTML =
      '<div class="quake-term">' +
      '  <div id="quake-out"></div>' +
      '  <form class="quake-line" id="quake-form">' +
      '    <label for="quake-in">~ ❯</label>' +
      '    <input id="quake-in" autocomplete="off" autocapitalize="off" autocorrect="off" spellcheck="false" aria-label="Command">' +
      '  </form>' +
      '</div>';
    document.body.appendChild(quake);
  }
  if (!quake.showModal) return;

  var out = document.getElementById('quake-out');
  var input = document.getElementById('quake-in');
  var form = document.getElementById('quake-form');
  var docsCache = null;
  var history = [];
  var histIdx = 0;

  function loadDocs() {
    if (docsCache) return Promise.resolve(docsCache);
    return fetch(siteRoot + 'docs/search.json')
      .then(function (r) { return r.json(); })
      .then(function (data) { docsCache = data; return data; })
      .catch(function () { return []; });
  }

  function docUrl(slug) {
    return siteRoot + 'docs/' + (slug ? slug + '/' : '');
  }

  function docSlug(doc) {
    return doc.slug || 'overview';
  }

  function findDoc(docs, query) {
    var q = (query || '').toLowerCase().trim();
    if (!q) return null;
    if (q === 'index' || q === 'overview' || q === 'shoe' || q === 'what-is-shoe') {
      return docs.find(function (d) { return !d.slug; }) || docs[0];
    }
    return (
      docs.find(function (d) { return d.slug === q; }) ||
      docs.find(function (d) { return d.slug.indexOf(q) === 0; }) ||
      docs.find(function (d) { return d.title.toLowerCase().indexOf(q) !== -1; })
    );
  }

  function print(text, color) {
    var d = document.createElement('div');
    d.textContent = text;
    if (color) d.style.color = 'var(--t-' + color + ')';
    out.appendChild(d);
    return d;
  }

  function printLink(prefix, label, href, suffix) {
    var d = document.createElement('div');
    if (prefix) d.appendChild(document.createTextNode(prefix));
    var a = document.createElement('a');
    a.className = 'quake-link';
    a.href = href;
    a.textContent = label;
    d.appendChild(a);
    if (suffix) {
      var s = document.createElement('span');
      s.style.color = 'var(--t-b0)';
      s.textContent = suffix;
      d.appendChild(s);
    }
    out.appendChild(d);
    return d;
  }

  function scrollBottom() {
    input.scrollIntoView({ block: 'nearest' });
  }

  function runDocsList() {
    return loadDocs().then(function (docs) {
      if (!docs.length) {
        print('Docs index unavailable.', 'r1');
        return;
      }
      docs.forEach(function (d) {
        var name = docSlug(d);
        var pad = ' '.repeat(Math.max(2, 20 - name.length));
        printLink('', name, docUrl(d.slug), pad + d.title);
      });
      print('Tip: run "man <topic>", "grep <query>", or "open <topic>".', 'b0');
    });
  }

  function runMan(args) {
    var topic = args.join(' ').trim();
    if (!topic) return runDocsList();
    return loadDocs().then(function (docs) {
      var doc = findDoc(docs, topic);
      if (!doc) {
        print('No manual entry for "' + topic + '". Run "docs" to list topics.', 'r1');
        return;
      }
      print(doc.title + ' (' + doc.section + ')', 'r3');
      print(doc.description);
      if (doc.headings && doc.headings.length) {
        print('');
        print('Sections:', 'b0');
        doc.headings.forEach(function (h) {
          print('  • ' + h);
        });
      }
      print('');
      printLink('Read full page → ', docUrl(doc.slug).replace(/^(\.\.\/)+/, '/'), docUrl(doc.slug), '');
    });
  }

  function runGrep(args) {
    var q = args.join(' ').trim().toLowerCase();
    if (!q) {
      print('Usage: grep <query>  (e.g. grep quake, grep 7501, grep ssh)', 'b0');
      return Promise.resolve();
    }
    var terms = q.split(/\s+/);
    return loadDocs().then(function (docs) {
      var matches = [];
      docs.forEach(function (doc) {
        var titleL = doc.title.toLowerCase();
        var headsL = (doc.headings || []).join(' ').toLowerCase();
        var bodyL = (doc.text || '').toLowerCase();
        var score = 0;
        for (var i = 0; i < terms.length; i++) {
          var t = terms[i];
          var hit = false;
          if (titleL.indexOf(t) !== -1) { score += 10; hit = true; }
          if (headsL.indexOf(t) !== -1) { score += 6; hit = true; }
          if (bodyL.indexOf(t) !== -1) { score += 2; hit = true; }
          if (!hit) return;
        }
        var snippet = doc.description;
        var pos = bodyL.indexOf(terms[0]);
        if (pos !== -1) {
          var start = Math.max(0, pos - 36);
          var end = Math.min(doc.text.length, pos + 84);
          snippet = (start > 0 ? '…' : '') + doc.text.slice(start, end).trim() + (end < doc.text.length ? '…' : '');
        }
        matches.push({ doc: doc, score: score, snippet: snippet });
      });
      matches.sort(function (a, b) { return b.score - a.score; });
      if (!matches.length) {
        print('No matches for "' + q + '".', 'r1');
        return;
      }
      matches.slice(0, 6).forEach(function (m) {
        printLink('', docSlug(m.doc), docUrl(m.doc.slug), '  ' + m.doc.title);
        print('  ' + m.snippet, 'b0');
      });
    });
  }

  function runOpen(args) {
    var target = (args[0] || '').toLowerCase().trim();
    if (!target || target === 'docs') {
      window.location.href = siteRoot + 'docs/';
      return Promise.resolve();
    }
    if (target === 'home' || target === '/' || target === '~') {
      window.location.href = siteRoot || './';
      return Promise.resolve();
    }
    return loadDocs().then(function (docs) {
      var doc = findDoc(docs, target);
      if (!doc) {
        print('Unknown topic: ' + target + ' (try "docs")', 'r1');
        return;
      }
      window.location.href = docUrl(doc.slug);
    });
  }

  var cmds = {
    help: function () {
      print('docs             list documentation topics (alias: ls)');
      print('man <topic>      preview a docs topic (e.g. man ssh, man cli)');
      print('grep <query>     search all docs (e.g. grep 7501, grep quake)');
      print('open <topic>     navigate to a docs page or "open home"');
      print('shoe             about Shoe 1.0.1');
      print('install          show Homebrew install command');
      print('bench            compare Shoe against kitty and Ghostty');
      if (window.shoeApplyTheme) {
        print('theme <name>     preview a terminal theme (e.g. theme nord)');
      }
      print('quake            show shoe.ini options for the Quake terminal');
      print('clear            clear output');
      print('exit             close (or press Esc)');
    },
    docs: function (args) { return args.length ? runMan(args) : runDocsList(); },
    ls: function () { return runDocsList(); },
    man: runMan,
    cat: runMan,
    grep: runGrep,
    search: runGrep,
    open: runOpen,
    cd: runOpen,
    shoe: function () {
      print('Shoe 1.0.1: The persistent terminal for Mac', 'r3');
      print('Stack:   AppKit · Core Animation · CoreText · pixman · shoed');
      print('Speed:   75 ms startup · 31 MiB idle · 0.04% idle CPU');
      print('License: MIT (github.com/gobijan/shoe)', 'b0');
    },
    install: function () {
      print('brew install --cask gobijan/tap/shoe', 'r2');
      print('or download Shoe.app from github.com/gobijan/shoe/releases');
    },
    theme: function (args) {
      var name = args[0];
      var themes = window.FOOT_THEMES || {};
      var names = Object.keys(themes).sort();
      if (!window.shoeApplyTheme || !names.length) {
        print('Theme preview is available on Home ("open home").', 'b0');
        return;
      }
      if (!name) {
        print(names.slice(0, 18).join('  ') + '  … (' + names.length + ' total)');
      } else if (name === 'default' || themes[name]) {
        window.shoeApplyTheme(name === 'default' ? '' : name);
        print('Applied theme: ' + name, 'r2');
      } else {
        print('Unknown theme: ' + name, 'r1');
      }
    },
    bench: function () {
      print('                     Shoe    kitty  Ghostty');
      print('startup (ms)           75      683      155');
      print('idle memory (MiB)      31       86       62');
      print('idle CPU (%)         0.04     0.29     0.65');
      print('idle wakeups (/s)     0.3      2.3     16.2');
      print('scrolling (MiB/s)      48        9       46');
    },
    quake: function () {
      print('[main]', 'r4');
      print('macos-quake-hotkey=Option+grave');
      print('macos-quake-position=top');
      print('macos-quake-size=50');
      print('macos-quake-auto-hide=yes');
    },
    clear: function () { out.replaceChildren(); },
    exit: function () { hide(); }
  };

  function hide() {
    if (!quake.open || quake.classList.contains('hiding')) return;
    quake.classList.add('hiding');
    quake.addEventListener('animationend', function () {
      quake.classList.remove('hiding');
      quake.close();
    }, { once: true });
  }

  function toggleQuake() {
    if (quake.open) return hide();
    if (!out.childNodes.length) {
      print('Shoe 1.0.1 · Quake Terminal. Press Option+` anywhere on macOS.');
      print('Type help, docs, man <topic>, or grep <query>. Esc to close.', 'b0');
    }
    quake.showModal();
    input.focus();
  }

  form.addEventListener('submit', function (e) {
    e.preventDefault();
    var raw = input.value.trim();
    var parts = raw ? raw.split(/\s+/) : [];
    var name = (parts[0] || '').toLowerCase();
    var args = parts.slice(1);

    var line = document.createElement('div');
    line.innerHTML = '<b style="color:var(--t-r5)">~ ❯</b> ';
    line.appendChild(document.createTextNode(raw));
    out.appendChild(line);

    if (raw) {
      history.push(raw);
      histIdx = history.length;
    }

    input.value = '';
    if (name) {
      if (Object.prototype.hasOwnProperty.call(cmds, name)) {
        var res = cmds[name](args);
        if (res && typeof res.then === 'function') {
          res.then(scrollBottom);
          return;
        }
      } else {
        print(name + ': command not found (try help or docs)', 'r1');
      }
    }
    scrollBottom();
  });

  input.addEventListener('keydown', function (e) {
    if (e.key === 'ArrowUp') {
      if (histIdx > 0) {
        e.preventDefault();
        histIdx--;
        input.value = history[histIdx];
      }
    } else if (e.key === 'ArrowDown') {
      if (histIdx < history.length) {
        e.preventDefault();
        histIdx++;
        input.value = histIdx < history.length ? history[histIdx] : '';
      }
    } else if (e.key === 'Tab') {
      e.preventDefault();
      var val = input.value;
      var tokens = val.split(/\s+/);
      if (tokens.length === 1) {
        var hit = Object.keys(cmds).find(function (c) { return c.indexOf(tokens[0].toLowerCase()) === 0; });
        if (hit) input.value = hit + ' ';
      } else if (tokens.length === 2 && /^(man|cat|open|cd|docs)$/.test(tokens[0].toLowerCase())) {
        loadDocs().then(function (docs) {
          var q = tokens[1].toLowerCase();
          var doc = docs.find(function (d) { return docSlug(d).indexOf(q) === 0; });
          if (doc) input.value = tokens[0] + ' ' + docSlug(doc);
        });
      }
    }
  });

  quake.addEventListener('cancel', function (e) { e.preventDefault(); hide(); });
  quake.addEventListener('click', function (e) {
    if (e.target === quake) hide();
    else if (e.target.closest('a')) return;
    else if (!window.getSelection().toString()) input.focus();
  });

  var navQuake = document.getElementById('nav-quake');
  if (navQuake) navQuake.addEventListener('click', toggleQuake);

  var quakeShowBtn = document.getElementById('quake-show');
  if (quakeShowBtn) quakeShowBtn.addEventListener('click', toggleQuake);

  document.addEventListener('keydown', function (e) {
    if (e.code !== 'Backquote' && e.code !== 'IntlBackslash') return;
    if (e.metaKey || e.ctrlKey) return;
    if (!quake.open && e.target.closest && e.target.closest('input, textarea, select, [contenteditable]')) return;
    e.preventDefault();
    toggleQuake();
  });

  window.shoeToggleQuake = toggleQuake;
})();
