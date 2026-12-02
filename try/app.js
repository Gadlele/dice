// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 the DICE contributors
// DICE in the browser, the page's half: the firmware's downloads. The index and each sound come from GitHub, as the
// FM-1 fetches them (raw.githubusercontent.com, the repository's "sounds" branch); where the page cannot reach GitHub
// (a sandboxed page), from the copy beside it (copy/index.json and copy/<lane>.json: the same files, in base64, a
// lane's in one file), and the screen says so.
const GITHUB = "https://raw.githubusercontent.com";
let node = null;
const lanes = {};                                    // the copy's lanes, as fetched

export function attach(o) { node = o.node; }

function post(m, transfer) { if (node) node.port.postMessage({ type: "app", ...m }, transfer || []); }
function bytesOf(b64) {
  const bin = atob(b64), b = new Uint8Array(bin.length);
  for (let i = 0; i < bin.length; i++) b[i] = bin.charCodeAt(i);
  return b.buffer;
}

async function fromGithub(path) {
  const r = await fetch(GITHUB + path, { cache: "no-store" });
  if (r.status === 404) return { notFound: true };
  if (!r.ok) throw new Error("http " + r.status);
  return { bytes: await r.arrayBuffer() };
}

async function fromCopy(path) {                      // .../sounds/index.txt, or .../sounds/<lane>/<NNNN>.dice
  const m = path.match(/\/sounds\/(?:(index)\.txt|(\w+)\/(\d+)\.dice)$/);
  if (!m) return { notFound: true };
  if (m[1]) {
    const r = await fetch("copy/index.json");
    return r.ok ? { bytes: bytesOf((await r.json()).b64) } : { notFound: r.status === 404 };
  }
  if (!lanes[m[2]]) {
    const r = await fetch(`copy/${m[2]}.json`);
    if (!r.ok) return { notFound: r.status === 404 };
    lanes[m[2]] = (await r.json()).b64;
  }
  const b64 = lanes[m[2]][+m[3]];
  return b64 ? { bytes: bytesOf(b64) } : { notFound: true };
}

export async function message(m) {
  if (m.want === undefined) return;
  const what = m.want, t0 = performance.now();
  let got = null, copy = false;
  try { got = await fromGithub(m.path); } catch (e) { got = null; }
  if (!got || !got.bytes) {
    try { const c = await fromCopy(m.path); if (c.bytes || !got) { got = c; copy = true; } } catch (e) { /* neither */ }
  }
  if (got && got.bytes) post({ got: what, bytes: got.bytes, ms: Math.round(performance.now() - t0), copy }, [got.bytes]);
  else post({ fail: what, notFound: !!(got && got.notFound) });
}
