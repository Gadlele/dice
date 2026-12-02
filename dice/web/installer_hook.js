
/* DICE's page (dice/web/installer.html): the build's card, its identity and the package to download, with its
 * SHA-256 once fetched (in the installer script's scope: meta, productOf) */
(async () => {
  const b = $("build");
  if (!b) return;
  b.innerHTML = `<b>{{NAME}} ${meta.version}</b> · identity ${meta.product}`;
  try {
    const r = await fetch(meta.pkg);
    if (!r.ok) throw new Error(`HTTP ${r.status}`);
    const raw = new Uint8Array(await r.arrayBuffer());
    const hex = [...new Uint8Array(await crypto.subtle.digest("SHA-256", raw))].map((x) => x.toString(16).padStart(2, "0")).join("");
    const ok = productOf(raw) === meta.product;
    b.innerHTML = `<span class="${ok ? "ok" : "bad"}">${ok ? "Ready" : "Damaged: reload the page"}</span> · ` +
      `<b>{{NAME}} ${meta.version}</b> · identity ${meta.product} · ${raw.length.toLocaleString("en")} bytes<br>` +
      `SHA-256 ${hex}<br><a href="${meta.pkg}" download>Download the .fwsc</a> (for <code>base/tools/fm1_install.py</code>)`;
  } catch (e) { b.innerHTML += ` · <span class="bad">the package could not be loaded: ${e.message}</span>`; }
})();
