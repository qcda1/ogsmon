// Ajouté à la page standard d'ESPHome (/?diag=1) : lien de retour vers l'accueil.
(function () {
  var a = document.createElement("a");
  a.href = "/";
  a.textContent = "‹ Accueil";
  a.style.cssText = "position:fixed;top:12px;left:12px;z-index:9999;padding:6px 12px;border-radius:8px;" +
    "background:#1d2128;color:#58a6ff;font:600 15px -apple-system,BlinkMacSystemFont,sans-serif;" +
    "text-decoration:none;border:1px solid #2b313b";
  document.body.appendChild(a);
})();
