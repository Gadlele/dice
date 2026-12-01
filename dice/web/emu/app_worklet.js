// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 the DICE contributors
// DICE in the browser, the worklet's half (fm1-base's app part: globalThis.fm1App). The firmware asks for its lanes'
// files (dice_web_want, dice_web_path in app.c); the worklet has no network, so it passes each ask to the page
// (app.js), and the bytes that come back into the firmware's memory, where conv.c makes the sound as on the FM-1.
globalThis.fm1App = {
  load(fm1) { fm1.ex.dice_web_seed((Math.random() * 4294967296) >>> 0); },   // the dice: other kits each visit
  process(fm1) {
    const ex = fm1.ex;
    let l;
    while ((l = ex.dice_web_want()) > 0) {
      const b = new Uint8Array(ex.memory.buffer);
      let p = ex.dice_web_path(l - 1), path = "";
      while (b[p]) path += String.fromCharCode(b[p++]);
      fm1.port.postMessage({ type: "app", want: l - 1, path });
    }
  },
  message(fm1, m) {
    const ex = fm1.ex;
    if (m.got !== undefined) {
      const src = new Uint8Array(m.bytes), ptr = ex.dice_web_buf(src.length);
      new Uint8Array(ex.memory.buffer, ptr, src.length).set(src);   // (after the malloc: the memory may have grown)
      ex.dice_web_got(m.got, ptr, src.length, m.ms | 0, m.copy ? 1 : 0);
    } else if (m.fail !== undefined) {
      ex.dice_web_fail(m.fail, m.notFound ? 1 : 0);
    }
  },
};
