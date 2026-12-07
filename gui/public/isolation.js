// The web engine's threads need SharedArrayBuffer, which a browser grants only
// to a cross-origin isolated page. The host should send the COOP and COEP
// headers (public/_headers); when it doesn't, a same-origin service worker
// (isolation-worker.js) adds them, at the cost of one reload, as wasmentry
// does. A browser that still isn't isolated after that reload gets the
// engine's own message instead of another reload.
(function () {
  "use strict";
  var reloadKey = "magpie-dioxus-isolation-reload";
  function forget() {
    try {
      sessionStorage.removeItem(reloadKey);
    } catch (error) {}
  }
  if (self.crossOriginIsolated) {
    forget();
    return;
  }
  if (!self.isSecureContext || !("serviceWorker" in navigator) || window.top !== window.self) {
    return;
  }
  try {
    if (sessionStorage.getItem(reloadKey)) {
      forget();
      return;
    }
  } catch (error) {
    return;
  }
  var script = document.currentScript.src.replace(/isolation\.js(\?.*)?$/, "isolation-worker.js");
  navigator.serviceWorker
    .register(script, { scope: "./", updateViaCache: "none" })
    .then(function () {
      return navigator.serviceWorker.ready;
    })
    .then(function () {
      try {
        sessionStorage.setItem(reloadKey, "1");
      } catch (error) {
        return;
      }
      location.reload();
    })
    .catch(function () {});
})();
