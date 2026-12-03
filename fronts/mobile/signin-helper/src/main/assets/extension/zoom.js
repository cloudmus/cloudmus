// The page's zoom from the bar's buttons (background.js keeps it in storage),
// as CSS zoom on the root: the page lays itself out again for it, as a
// browser's own zoom does, where a pinch would only magnify it past the edges.

function apply(zoom) {
  const root = document.documentElement;
  if (!root) {
    document.addEventListener("DOMContentLoaded", () => apply(zoom), {once: true});
    return;
  }
  root.style.zoom = zoom && zoom !== 1 ? String(zoom) : "";
}

browser.storage.local.get("zoom").then((stored) => apply(stored.zoom));
browser.storage.onChanged.addListener((changes, area) => {
  if (area === "local" && changes.zoom)
    apply(changes.zoom.newValue);
});
