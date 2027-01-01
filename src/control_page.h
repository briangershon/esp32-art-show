#pragma once

#include <pgmspace.h>

constexpr char controlPage[] PROGMEM = R"HTML(<!doctype html>
<html lang="en">
<head>
  <meta charset="utf-8">
  <meta name="viewport" content="width=device-width, initial-scale=1">
  <title>CoreS3 Art Slideshow</title>
  <style>
    :root { color-scheme: dark; font: 1em/1.5 system-ui, sans-serif; }
    body { margin: 0; background: #111820; color: #f0f5f9; }
    main { max-width: 28rem; margin: 0 auto; padding: 2rem 1rem; }
    h1 { margin: 0 0 1rem; font-size: 1.65rem; }
    section { padding: 1rem; border: 1px solid #476075; border-radius: .75rem; }
    h2 { margin: 0; font-size: 1.3rem; }
    p { margin: .5rem 0; color: #c3d2de; }
    a { color: #a3e7ef; }
    button { min-height: 44px; margin-top: 1rem; padding: .5rem .75rem;
      font: inherit; border: 1px solid #a3e7ef; border-radius: .5rem;
      background: #a3e7ef; color: #10343e; cursor: pointer; }
    button:disabled { opacity: .55; cursor: default; }
  </style>
</head>
<body>
  <main>
    <h1>CoreS3 Art Slideshow</h1>
    <section id="artwork" hidden>
      <h2 id="title"></h2>
      <p id="artist"></p>
      <a id="source">Art Institute of Chicago</a>
    </section>
    <button id="next" type="button" disabled>Next artwork</button>
    <p id="status" role="status">Connecting to CoreS3…</p>
  </main>
  <script>
    const artwork = document.querySelector('#artwork');
    const title = document.querySelector('#title');
    const artist = document.querySelector('#artist');
    const source = document.querySelector('#source');
    const next = document.querySelector('#next');
    const status = document.querySelector('#status');
    let advancing = false;
    let revision = 0;

    function render(state) {
      artwork.hidden = !state.artwork;
      if (state.artwork) {
        title.textContent = state.artwork.title;
        artist.textContent = state.artwork.artist;
        source.href = state.artwork.url;
      }
      next.disabled = !state.canAdvance;
      if (status.textContent !== state.status) status.textContent = state.status;
    }

    async function requestState(path, method) {
      const response = await fetch(path, { method, cache: 'no-store' });
      if (!response.ok) throw new Error();
      return response.json();
    }

    async function poll() {
      const before = revision;
      try {
        if (advancing) return;
        const state = await requestState('/api/state', 'GET');
        if (before === revision) render(state);
      } catch {
        if (before === revision) status.textContent = 'Connecting to CoreS3…';
      } finally {
        setTimeout(poll, 1000);
      }
    }

    next.addEventListener('click', async () => {
      if (advancing) return;
      advancing = true;
      ++revision;
      next.disabled = true;
      try {
        render(await requestState('/api/next', 'POST'));
      } catch {
        status.textContent = 'Connecting to CoreS3…';
      } finally {
        advancing = false;
      }
    });

    poll();
  </script>
</body>
</html>)HTML";
