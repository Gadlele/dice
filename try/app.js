// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 the DICE contributors
// DICE in the browser, the page's half: the firmware's downloads. Each file comes from GitHub, as the FM-1 fetches it
// (raw.githubusercontent.com, the start of the file it can use); where the page cannot reach GitHub (a sandboxed
// page), from the copy beside it (copy/<kind>/<name>.json: the same FLAC, in base64), and the screen says so.
const GITHUB = "https://raw.githubusercontent.com";
let node = null;

export function attach(o) { node = o.node; }

function post(m, transfer) { if (node) node.port.postMessage({ type: "app", ...m }, transfer || []); }

async function fromGithub(path) {
  const r = await fetch(GITHUB + path, { headers: { Range: "bytes=0-262143" } });
  if (r.status === 404) return { notFound: true };
  if (!r.ok) throw new Error("http " + r.status);
  return { bytes: await r.arrayBuffer() };
}

async function fromCopy(path) {
  const tail = (path.split("/one-shots/")[1] || "").replace(/\.flac$/, ".json");
  const r = await fetch("copy/" + tail);
  if (!r.ok) return { notFound: r.status === 404 };
  const bin = atob((await r.json()).b64), b = new Uint8Array(bin.length);
  for (let i = 0; i < bin.length; i++) b[i] = bin.charCodeAt(i);
  return { bytes: b.buffer };
}

export async function message(m) {
  if (m.want === undefined) return;
  const lane = m.want, t0 = performance.now();
  let got = null, copy = false;
  try { got = await fromGithub(m.path); } catch (e) { got = null; }
  if (!got || !got.bytes) {
    try { const c = await fromCopy(m.path); if (c.bytes || !got) { got = c; copy = true; } } catch (e) { /* neither */ }
  }
  if (got && got.bytes) post({ got: lane, bytes: got.bytes, ms: Math.round(performance.now() - t0), copy }, [got.bytes]);
  else post({ fail: lane, notFound: !!(got && got.notFound) });
}
