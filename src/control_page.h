#pragma once

#include <pgmspace.h>

constexpr char controlPage[] PROGMEM = R"HTML(<!doctype html>
<html lang="en">
<head>
  <meta charset="utf-8">
  <meta name="viewport" content="width=device-width, initial-scale=1">
  <title>CoreS3 Hello World</title>
  <style>
    :root { color-scheme: dark; font: 1em/1.5 system-ui, sans-serif; }
    body { margin: 0; background: #111820; color: #f0f5f9; }
    main { max-width: 28rem; margin: 0 auto; padding: 2rem 1rem; }
    h1 { margin: 0 0 1rem; font-size: 1.65rem; }
    .preview { padding: 1rem; border: 1px solid #476075; border-radius: .75rem; }
    #greeting { display: block; min-height: 1.6em; overflow-wrap: anywhere;
      font-size: 1.35rem; font-weight: 650; }
    .angle { margin: .5rem 0 0; color: #c3d2de; }
    label { display: block; margin: 1.5rem 0 .4rem; }
    input, button { box-sizing: border-box; min-height: 44px; font: inherit;
      border: 1px solid #6a8196; border-radius: .5rem; padding: .5rem .75rem; }
    input { width: 100%; background: #19252f; color: inherit; }
    button { background: #233442; color: inherit; cursor: pointer; }
    button[type=submit] { background: #a3e7ef; color: #10343e; border-color: #a3e7ef; }
    button:disabled { opacity: .55; cursor: default; }
    .row { display: flex; flex-wrap: wrap; gap: .5rem; margin-top: .75rem; }
    #status { min-height: 1.5em; color: #ffd2a1; }
  </style>
</head>
<body>
  <main>
    <h1>CoreS3 Hello World</h1>
    <div class="preview">
      <span id="greeting"></span>
      <p class="angle">Display angle <span id="angle">—</span></p>
    </div>
    <form id="controls">
      <label for="message">Greeting on the device</label>
      <input id="message" name="greeting" maxlength="24" required autocomplete="off">
      <div class="row">
        <button type="submit" disabled>Update greeting</button>
        <button type="button" id="rotate" disabled>Rotate 10°</button>
        <button type="button" id="reset" disabled>Reset angle</button>
      </div>
    </form>
    <p id="status" role="status"></p>
  </main>
  <script>
    const form = document.querySelector('#controls');
    const message = document.querySelector('#message');
    const greeting = document.querySelector('#greeting');
    const angle = document.querySelector('#angle');
    const status = document.querySelector('#status');
    const buttons = form.querySelectorAll('button');
    let saving = false;
    let revision = 0;

    function render(state, updatedGreeting = false) {
      if (updatedGreeting || message.value === greeting.textContent) {
        message.value = state.greeting;
      }
      greeting.textContent = state.greeting;
      angle.textContent = state.angle + '°';
    }

    async function poll() {
      const before = revision;
      try {
        if (saving) return;
        const response = await fetch('/api/state', { cache: 'no-store' });
        if (!response.ok) throw new Error();
        const state = await response.json();
        if (before === revision) {
          render(state);
          if (status.textContent === 'Connecting to CoreS3…') status.textContent = '';
          buttons.forEach(button => button.disabled = false);
        }
      } catch {
        if (before === revision) status.textContent = 'Connecting to CoreS3…';
      } finally {
        setTimeout(poll, 1000);
      }
    }

    async function post(action) {
      if (saving) return;
      saving = true;
      ++revision;
      buttons.forEach(button => button.disabled = true);
      message.readOnly = action === 'greeting';
      status.textContent = '';
      const body = new URLSearchParams({ action });
      if (action === 'greeting') body.set('greeting', message.value);
      try {
        const response = await fetch('/api/action', { method: 'POST', body });
        if (!response.ok) {
          status.textContent = await response.text();
          return;
        }
        render(await response.json(), action === 'greeting');
      } catch {
        status.textContent = 'Connecting to CoreS3…';
      } finally {
        message.readOnly = false;
        buttons.forEach(button => button.disabled = false);
        saving = false;
      }
    }

    form.addEventListener('submit', event => {
      event.preventDefault();
      post('greeting');
    });
    document.querySelector('#rotate').addEventListener('click', () => post('rotate'));
    document.querySelector('#reset').addEventListener('click', () => post('reset'));
    poll();
  </script>
</body>
</html>)HTML";
