(function () {
  var canUseYtApi = location.protocol === 'http:' || location.protocol === 'https:';
  var apiLoading = false;
  var apiWaiters = [];

  function loadYtApi(cb) {
    if (window.YT && window.YT.Player) {
      cb();
      return;
    }
    apiWaiters.push(cb);
    if (apiLoading) return;
    apiLoading = true;
    var prev = window.onYouTubeIframeAPIReady;
    window.onYouTubeIframeAPIReady = function () {
      if (typeof prev === 'function') prev();
      var list = apiWaiters.slice();
      apiWaiters.length = 0;
      list.forEach(function (fn) { fn(); });
    };
    var s = document.createElement('script');
    s.src = 'https://www.youtube.com/iframe_api';
    document.head.appendChild(s);
  }

  var entries = [];
  document.querySelectorAll('.video-card').forEach(function (card) {
    var btn = card.querySelector('.yt-facade');
    if (!btn) return;
    entries.push({
      card: card,
      btn: btn,
      kind: card.dataset.kind || 'yt',
      ytId: card.dataset.yt || '',
      start: parseInt(card.dataset.start || '0', 10) || 0,
      webSrc: card.dataset.src || '',
      title: btn.getAttribute('aria-label') || '',
      mounted: false,
      ready: false,
      player: null,
      iframe: null,
      readyCbs: []
    });
  });

  function flushReady(entry) {
    entry.ready = true;
    var list = entry.readyCbs.slice();
    entry.readyCbs.length = 0;
    list.forEach(function (fn) { fn(); });
  }

  function buildFallbackYtUrl(entry, muted) {
    var p = ['autoplay=1', 'rel=0', 'iv_load_policy=3'];
    if (entry.start > 0) p.push('start=' + entry.start);
    if (muted) p.push('mute=1');
    return 'https://www.youtube-nocookie.com/embed/' + entry.ytId + '?' + p.join('&');
  }

  function mountEntry(entry, opts, onReady) {
    if (entry.mounted) {
      if (entry.ready) {
        if (onReady) onReady();
      } else if (onReady) {
        entry.readyCbs.push(onReady);
      }
      return;
    }
    entry.mounted = true;
    if (onReady) entry.readyCbs.push(onReady);

    if (entry.kind === 'web') {
      var wf = document.createElement('iframe');
      wf.src = entry.webSrc + (opts.muted ? '&mute=1' : '');
      wf.title = entry.title;
      entry.btn.replaceWith(wf);
      entry.iframe = wf;
      flushReady(entry);
      return;
    }

    if (!canUseYtApi) {
      var yf = document.createElement('iframe');
      yf.src = buildFallbackYtUrl(entry, opts.muted);
      yf.title = entry.title;
      yf.referrerPolicy = 'strict-origin-when-cross-origin';
      yf.allow = 'accelerometer; autoplay; clipboard-write; encrypted-media; gyroscope; picture-in-picture; web-share';
      yf.allowFullscreen = true;
      entry.btn.replaceWith(yf);
      entry.iframe = yf;
      flushReady(entry);
      return;
    }

    var slot = document.createElement('div');
    entry.btn.replaceWith(slot);
    loadYtApi(function () {
      var pvars = {
        autoplay: opts.autoplay ? 1 : 0,
        rel: 0,
        iv_load_policy: 3,
        playsinline: 1,
        origin: location.origin
      };
      if (entry.start > 0) pvars.start = entry.start;
      if (opts.muted) pvars.mute = 1;
      new YT.Player(slot, {
        host: 'https://www.youtube-nocookie.com',
        videoId: entry.ytId,
        playerVars: pvars,
        events: {
          onReady: function (ev) {
            entry.player = ev.target;
            var ifr = ev.target.getIframe();
            if (ifr) {
              ifr.title = entry.title;
              ifr.referrerPolicy = 'strict-origin-when-cross-origin';
            }
            if (opts.muted) ev.target.mute();
            if (opts.autoplay) ev.target.playVideo();
            flushReady(entry);
          }
        }
      });
    });
  }

  function postWeb(entry, type) {
    if (entry.iframe && entry.iframe.contentWindow) {
      entry.iframe.contentWindow.postMessage({ type: type }, '*');
    }
  }

  var playAll = document.getElementById('play-all');
  var restartAll = document.getElementById('restart-all');
  var allPlaying = false;
  var opGen = 0;

  function startAllSynced(seekToStart) {
    var gen = ++opGen;
    allPlaying = true;
    var ytEntries = entries.filter(function (e) { return e.kind === 'yt'; });
    var webEntries = entries.filter(function (e) { return e.kind === 'web'; });

    function fireAll() {
      if (gen !== opGen) return;
      if (playAll) playAll.textContent = 'Pause all';
      ytEntries.forEach(function (e) {
        if (e.player) {
          e.player.mute();
          if (seekToStart) e.player.seekTo(e.start, true);
          e.player.playVideo();
        } else if (e.iframe) {
          e.iframe.src = buildFallbackYtUrl(e, true);
        }
      });
      webEntries.forEach(function (e) {
        if (!e.mounted) {
          mountEntry(e, { muted: true, autoplay: true });
        } else {
          postWeb(e, seekToStart ? 'ir4-restart' : 'ir4-resume');
        }
      });
    }

    var pending = ytEntries.length;
    if (pending === 0) {
      fireAll();
      return;
    }
    if (playAll && ytEntries.some(function (e) { return !e.ready; })) {
      playAll.textContent = 'Loading\u2026';
    }
    ytEntries.forEach(function (e) {
      mountEntry(e, { muted: true, autoplay: false }, function () {
        pending--;
        if (pending === 0) fireAll();
      });
    });
  }

  function pauseAll() {
    opGen++;
    allPlaying = false;
    if (playAll) playAll.textContent = 'Play all';
    entries.forEach(function (e) {
      if (e.kind === 'yt' && e.player && e.ready) {
        e.player.pauseVideo();
      } else if (e.kind === 'web' && e.mounted) {
        postWeb(e, 'ir4-pause');
      }
    });
  }

  entries.forEach(function (entry) {
    entry.btn.addEventListener('click', function () {
      mountEntry(entry, { muted: false, autoplay: true });
    });
  });

  if (playAll) {
    playAll.addEventListener('click', function () {
      if (allPlaying) {
        pauseAll();
      } else {
        startAllSynced(false);
      }
    });
  }

  if (restartAll) {
    restartAll.addEventListener('click', function () {
      startAllSynced(true);
    });
  }
})();
