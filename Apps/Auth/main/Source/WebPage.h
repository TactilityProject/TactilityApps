// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace auth {

// The browser turns a picture into grayscale pixels, so the device needs no image decoder
constexpr char WEB_PAGE[] = R"HTML(<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<meta name="referrer" content="no-referrer">
<title>Add 2FA accounts</title>
<style>
:root { color-scheme: light dark; }
body { font-family: system-ui, sans-serif; max-width: 32rem; margin: 0 auto; padding: 1rem; }
input, textarea, button { box-sizing: border-box; width: 100%; font: inherit; padding: .6rem; margin: .3rem 0; }
section { margin-bottom: 1.5rem; }
#result { font-weight: bold; }
</style>
</head>
<body>
<h1>Add 2FA accounts</h1>
<p id="result" role="status"></p>
<section>
<h2>Secret key or link</h2>
<label>Name (not needed for a link)<input id="name" autocomplete="off"></label>
<label>Secret key, otpauth:// or otpauth-migration:// link<textarea id="value" rows="4" autocomplete="off" spellcheck="false"></textarea></label>
<button id="send">Add</button>
</section>
<section>
<h2>Picture of a QR code</h2>
<label>Screenshot or photo<input id="file" type="file" accept="image/*"></label>
</section>
<script>
const base = location.pathname.replace(/\/?$/, '/');
const result = document.getElementById('result');

async function post(path, body) {
  const response = await fetch(base + path, { method: 'POST', body: body });
  return { ok: response.ok, status: response.status, text: await response.text() };
}

document.getElementById('send').onclick = async () => {
  const value = document.getElementById('value');
  try {
    const reply = await post('text', document.getElementById('name').value.replace(/\n/g, ' ') + '\n' + value.value);
    result.textContent = reply.text;
    if (reply.ok) value.value = '';
  } catch (error) {
    result.textContent = 'The device did not answer.';
  }
};

document.getElementById('file').onchange = async (event) => {
  const file = event.target.files[0];
  if (!file) return;
  result.textContent = 'Reading the picture...';
  try {
    const picture = await createImageBitmap(file);
    let reply;
    for (const limit of [640, 480, 320]) {
      const scale = Math.min(1, limit / Math.max(picture.width, picture.height));
      const canvas = document.createElement('canvas');
      canvas.width = Math.max(1, Math.round(picture.width * scale));
      canvas.height = Math.max(1, Math.round(picture.height * scale));
      const context = canvas.getContext('2d');
      context.fillStyle = '#fff';
      context.fillRect(0, 0, canvas.width, canvas.height);
      context.drawImage(picture, 0, 0, canvas.width, canvas.height);
      const rgba = context.getImageData(0, 0, canvas.width, canvas.height).data;
      const gray = new Uint8Array(canvas.width * canvas.height);
      for (let i = 0; i < gray.length; i++) {
        gray[i] = (rgba[4 * i] * 77 + rgba[4 * i + 1] * 150 + rgba[4 * i + 2] * 29) >> 8;
      }
      reply = await post('image?w=' + canvas.width + '&h=' + canvas.height, gray);
      if (reply.status !== 422 && reply.status !== 507) break;
    }
    result.textContent = reply.text;
  } catch (error) {
    result.textContent = 'The picture could not be sent.';
  }
  event.target.value = '';
};
</script>
</body>
</html>
)HTML";

}
