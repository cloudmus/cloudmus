// The web remote's page (docs/web-remote.md). No framework and no build step:
// the app embeds these files as they are.

import { SoundDecoder } from "/sync/decode.js";
import { Speaker } from "/sync/speaker.js";

const ROW = 64;
const CHUNK = 100;
// Rows drawn past the edges of the screen.
const OVERSCAN = 8;
const RETRY_MS = [500, 1000, 2000, 4000];
// The server says something at least every 15 s.
const SILENCE_MS = 40000;
const PROBE_MS = 4000;
// How long a tapped track is taken to be on its way to playing.
const STARTING_MS = 8000;
const SOURCES_STORE = "cloudmus-sources-off";
const MAX_ZOOM = 4;
const KEY_STORE = "cloudmus-key";
const CLIENT_STORE = "cloudmus-client-id";
const ANIMAL_STORE = "cloudmus-animal";
const SPEAKER_STORE = "cloudmus-speaker";
const LATENCY_STORE = "cloudmus-speaker-latency";
let animals = [
  "🦊", "🐱", "🐶", "🐻", "🐼", "🐨", "🐯", "🦁", "🐮", "🐷", "🐸", "🐵", "🐰", "🐹",
  "🐭", "🐺", "🦝", "🦔", "🦉", "🐧", "🦆", "🐢", "🐙", "🐳", "🐝", "🦋", "🦄", "🦕",
];

const $ = (id) => document.getElementById(id);
const view = $("view");

// --- the key: from the link, else from the last visit (a bookmark without it)
let key = location.hash.slice(1);
try {
  if (key) localStorage.setItem(KEY_STORE, key);
  else key = localStorage.getItem(KEY_STORE) || "";
} catch { /* a private window: the link's own will do */ }

function newClientId() {
  const bytes = new Uint8Array(16);
  if (globalThis.crypto?.getRandomValues) crypto.getRandomValues(bytes);
  else for (let i = 0; i < bytes.length; ++i) bytes[i] = Math.floor(Math.random() * 256);
  return btoa(String.fromCharCode(...bytes)).replace(/\+/g, "-").replace(/\//g, "_").replace(/=+$/, "");
}
let clientId = "";
let animal = "";
try {
  clientId = localStorage.getItem(CLIENT_STORE) || "";
  if (!/^[A-Za-z0-9_-]{8,64}$/.test(clientId)) {
    clientId = newClientId();
    localStorage.setItem(CLIENT_STORE, clientId);
  }
  animal = localStorage.getItem(ANIMAL_STORE) || "";
  if (!animals.includes(animal)) {
    animal = animals[Math.floor(Math.random() * animals.length)];
    localStorage.setItem(ANIMAL_STORE, animal);
  }
} catch {
  if (!clientId) clientId = newClientId();
  if (!animals.includes(animal)) animal = animals[Math.floor(Math.random() * animals.length)];
}

// --- texts, by the English one
let texts = {};
let language = "en";
const t = (text, ...values) => values.reduce((out, value, i) => out.replace(`%${i + 1}`, () => value), texts[text] || text);

// --- elements
function el(tag, props = {}, ...children) {
  const [name, ...classes] = tag.split(".");
  const node = document.createElement(name || "div");
  if (classes.length) node.className = classes.join(" ");
  for (const [prop, value] of Object.entries(props)) {
    if (value === undefined || value === false) continue;
    if (prop.startsWith("on")) node.addEventListener(prop.slice(2), value);
    else if (prop in node && prop !== "role") node[prop] = value;
    else node.setAttribute(prop, value);
  }
  node.append(...children.flat().filter((child) => child !== undefined && child !== null && child !== false));
  return node;
}
function icon(name) {
  const node = el("i.icon", { "aria-hidden": "true" });
  setIcon(node, name);
  return node;
}
function setIcon(node, name) {
  if (node.dataset.shown === name) return;
  node.dataset.shown = name;
  node.style.setProperty("--icon", `url(/icons/${name}.svg)`);
}
const iconButton = (name, label, onclick, cls = "") =>
  el(`button.icon-button${cls}`, { type: "button", title: label, "aria-label": label, onclick }, icon(name));

const time = (ms) => {
  const s = Math.max(0, Math.round(ms / 1000));
  const h = Math.floor(s / 3600);
  const two = (n) => String(n).padStart(2, "0");
  return h ? `${h}:${two(Math.floor(s / 60) % 60)}:${two(s % 60)}` : `${Math.floor(s / 60)}:${two(s % 60)}`;
};
const names = (artists) => (artists || []).map((artist) => artist.name).join(", ");

// Once what moves `node` now has stopped, or was taken over.
const settled = (node) => Promise.allSettled(node.getAnimations().map((animation) => animation.finished));

function toast(text) {
  const node = el("p", {}, text);
  $("toasts").replaceChildren(node);
  setTimeout(() => {
    node.classList.add("leaving");
    settled(node).then(() => node.remove());
  }, 3200);
}

// A swipe down on `area` that takes `box` with the finger, and `done` once it's
// let go past a quarter of the box's height, or thrown.
function pullDown(area, box, can, done) {
  area.addEventListener("pointerdown", (down) => {
    if (down.button || !can(down)) return;
    const stop = new AbortController();
    let pulled = 0;
    let speed = 0;
    let last = down;
    addEventListener("pointermove", (move) => {
      if (move.pointerId !== down.pointerId) return;
      const by = move.clientY - down.clientY;
      if (!box.classList.contains("pulled")) {
        if (by < 8 || by < Math.abs(move.clientX - down.clientX)) return;
        box.classList.add("pulled");
      }
      speed = (move.clientY - last.clientY) / Math.max(1, move.timeStamp - last.timeStamp);
      last = move;
      pulled = Math.max(0, by);
      box.style.translate = `0 ${pulled}px`;
    }, { signal: stop.signal });
    const end = (up) => {
      if (up.pointerId !== down.pointerId) return;
      stop.abort();
      if (!box.classList.contains("pulled")) return;
      swallowClick();
      box.classList.remove("pulled");
      const thrown = speed > .5 && up.timeStamp - last.timeStamp < 100;
      if (up.type === "pointerup" && (pulled > box.offsetHeight / 4 || thrown)) done();
      // Together with what `done` changed: it goes on from where the finger left it.
      box.style.translate = "";
    };
    addEventListener("pointerup", end, { signal: stop.signal });
    addEventListener("pointercancel", end, { signal: stop.signal });
  });
}
// The click that ends a drag isn't a tap on what was under the finger.
function swallowClick() {
  const eat = (event) => {
    event.stopPropagation();
    event.preventDefault();
  };
  addEventListener("click", eat, { capture: true, once: true });
  setTimeout(() => removeEventListener("click", eat, true), 0);
}

// --- asking the app
class Refused extends Error {
  constructor(status) { super(`HTTP ${status}`); this.status = status; }
}

async function ask(path, options = {}) {
  const response = await fetch(path, {
    ...options,
    headers: {
      Authorization: `Bearer ${key}`,
      "X-CloudMus-Client": clientId,
      ...(options.body ? { "Content-Type": "application/json" } : {}),
    },
  });
  if (response.status === 401) expired();
  if (response.status === 403) {
    let reason = "";
    try { reason = (await response.clone().json()).error || ""; } catch { /* ignore */ }
    if (reason === "blocked") blocked();
    else if (reason === "disconnected") disconnected();
  }
  if (!response.ok) throw new Refused(response.status);
  return response;
}
const get = async (path, signal) => (await ask(path, { signal })).json();

// True once done; says what went wrong otherwise.
async function act(path, body = {}) {
  try {
    await ask(`/api/${path}`, { method: "POST", body: JSON.stringify(body) });
    return true;
  } catch (error) {
    if (error.status === 401 || error.status === 403) return false;
    if (error.status === 409) {
      queue.reload();
      toast(t("The queue has changed. Try again."));
    } else if (error.status === 410) {
      toast(t("This list is out of date. Open it again."));
    } else {
      toast(t("Couldn't do that. Try again."));
    }
    return false;
  }
}

// --- covers: they need the key too, so they're fetched rather than linked
const covers = new Map(); // handle -> Promise of a blob: URL, the latest used last
const atHand = new Map(); // the same, once it has come
const COVERS_KEPT = 300;
function coverUrl(handle, large) {
  const name = handle + (large ? "/large" : "");
  let url = covers.get(name);
  covers.delete(name);
  if (!url) {
    url = ask(`/api/cover/${handle}${large ? "?size=large" : ""}`)
      .then((response) => response.blob()).then((blob) => URL.createObjectURL(blob));
    url.then((src) => { if (covers.get(name) === url) atHand.set(name, src); }, () => covers.delete(name));
  }
  covers.set(name, url);
  if (covers.size > COVERS_KEPT) {
    const [oldest, old] = covers.entries().next().value;
    covers.delete(oldest);
    atHand.delete(oldest);
    old.then(URL.revokeObjectURL, () => {});
  }
  return url;
}

// What stands for a missing cover: colors made from a name, the same each time.
function aura(seed) {
  let hash = 7;
  for (const char of seed || "") hash = (hash * 31 + char.codePointAt(0)) >>> 0;
  const hue = hash % 360;
  return `radial-gradient(circle at 25% 20%, hsl(${hue} 52% 46%), transparent 65%),`
    + `radial-gradient(circle at 80% 75%, hsl(${(hue + 50) % 360} 48% 36%), transparent 65%), hsl(${(hue + 20) % 360} 40% 26%)`;
}
function loadCover(handle, large, node) {
  if (!handle) return;
  const show = (src, anew) => {
    const image = el(`img${large ? ".large" : ""}${anew ? ".anew" : ""}`, { alt: "", draggable: false, decoding: "sync" });
    image.addEventListener("load", () => shaped(node, image));
    image.src = src;
    // The small one never over the large one, whichever came first.
    node.insertBefore(image, large ? null : node.querySelector("img.large"));
  };
  const src = atHand.get(handle + (large ? "/large" : ""));
  // One that's at hand is just there: a list drawn anew mustn't blink.
  if (src) {
    coverUrl(handle, large);
    show(src, false);
  } else {
    coverUrl(handle, large).then((url) => show(url, true), () => {});
  }
}
// A picture that isn't square lies whole over a blurred copy of itself, as in
// the apps (Covers::fitCover), unless the place crops it.
function shaped(node, image) {
  const aspect = image.naturalWidth / image.naturalHeight;
  if (!node.cropped && Math.abs(aspect - 1) >= .02 && !node.querySelector(".under")) {
    node.classList.add("inset");
    node.prepend(el("img.under", { src: image.src, alt: "", draggable: false }));
  }
  if (node.caption && !node.classList.contains("openable")) {
    node.classList.add("openable");
    node.removeAttribute("aria-hidden");
    node.setAttribute("role", "button");
    node.setAttribute("aria-label", t("Show the picture"));
    node.tabIndex = 0;
    node.addEventListener("click", () => openPicture(node));
    node.addEventListener("keydown", (event) => {
      if (event.key !== "Enter" && event.key !== " ") return;
      event.preventDefault();
      openPicture(node);
    });
  }
}
// Fetched once it comes near the screen: lists hold many.
const nearScreen = new IntersectionObserver((entries) => {
  for (const { isIntersecting, target } of entries) {
    if (!isIntersecting) continue;
    nearScreen.unobserve(target);
    loadCover(target.dataset.cover, false, target);
    if (target.dataset.large) loadCover(target.dataset.cover, true, target);
  }
}, { rootMargin: "200px" });
// `caption`: the picture opens over the screen, with these lines on it.
function cover(handle, seed, { symbol = "music_note", large = false, round = false, crop = round, caption } = {}) {
  const node = el(`.cover${round ? ".round" : ""}`, { "aria-hidden": "true" }, icon(symbol));
  node.style.setProperty("--aura", aura(seed));
  node.cropped = crop;
  node.caption = caption;
  if (handle) {
    node.dataset.cover = handle;
    node.dataset.large = large ? "1" : "";
    // The small one at once, if it's here; the large one comes over it.
    if (atHand.has(handle)) {
      loadCover(handle, false, node);
      if (large) loadCover(handle, true, node);
    } else {
      nearScreen.observe(node);
    }
  }
  return node;
}
const trackCover = (track, options) => cover(track.cover, track.album?.title || track.title, options);

// --- the pages: the queue, search, an artist, an album. The address keeps
// the key, so a page is a state of the history.
let page = { name: "queue" };
let leave = () => {};
const loaded = new Map(); // what artist and album pages showed, for Back

function open(next, replace = false) {
  history.replaceState({ ...history.state, scroll: scrollY }, "");
  history[replace ? "replaceState" : "pushState"]({ page: next }, "");
  show(next, 0);
}
// Asked once: a second tap before the first Back has landed mustn't go further.
let backing = false;
let afterBack = null;
function goBack(then) {
  if (backing) return;
  backing = true;
  afterBack = then || null;
  history.back();
}
addEventListener("popstate", (event) => {
  backing = false;
  const state = event.state || {};
  // A picture closes by itself, leaving the sheet it was opened from.
  if (viewer.shown && !state.picture) closePicture();
  else if (!state.picture) closeSheet();
  if (state.player) showPlayer();
  else closePlayer();
  const next = state.page || { name: "queue" };
  // Folding the player or closing a picture leaves the page as it stands.
  if (JSON.stringify(next) !== JSON.stringify(page)) show(next, state.scroll || 0);
  const then = afterBack;
  afterBack = null;
  then?.();
  // Forward, to a picture that's no longer there.
  if (state.picture && !viewer.shown) goBack();
});

function show(next, scroll) {
  leave();
  leave = () => {};
  page = next;
  const searching = page.name === "search";
  $("back").hidden = page.name === "queue";
  if (searching) $("search").value = page.q;
  else $("search").value = "";
  $("search-clear").hidden = !$("search").value;
  ({ queue: showQueue, search: showSearch, artist: showArtist, album: showAlbum })[page.name](scroll);
  queue.updateJump();
}

function fail(error, retry, into = view) {
  if (error.name === "AbortError" || error.status === 401 || error.status === 403) return;
  const gone = error.status === 410;
  into.classList.remove("stale");
  into.replaceChildren(el(".empty", {}, icon(gone ? "history" : "cloud_off"),
    el("b", {}, gone ? t("This page is out of date") : t("Couldn't load this")),
    el("p", {}, gone ? t("CloudMus was restarted since. Find it again by searching.") : t("The music service didn't answer.")),
    !gone && el("button.button", { type: "button", onclick: retry }, t("Try again"))));
}

function remember(path, data) {
  loaded.set(path, data);
  if (loaded.size > 30) loaded.delete(loaded.keys().next().value);
}

// Runs `load` for the page shown now; what comes after it was left is dropped.
function fill(path, draw, scroll) {
  const cached = loaded.get(path);
  if (cached) {
    draw(cached);
    scrollTo(0, scroll);
    return;
  }
  const abort = new AbortController();
  leave = () => abort.abort();
  view.replaceChildren(el(".spinner"));
  scrollTo(0, 0);
  get(path, abort.signal).then((data) => {
    if (abort.signal.aborted) return;
    remember(path, data);
    draw(data);
    scrollTo(0, scroll);
  }).catch((error) => { if (!abort.signal.aborted) fail(error, () => show(page, 0)); });
}

// --- the queue: thousands of tracks maybe, so only the rows on the screen
// exist, and the rest is loaded by parts as it's scrolled to
const queue = {
  revision: -1, total: 0, current: -1, editable: true,
  chunks: new Map(), // number -> entries, or null on its way
  nodes: new Map(), // index -> row
  box: null,
  drag: null,
  placed: false, // scrolled to what plays, once

  update(state) {
    const moved = state.current !== this.current;
    const changed = state.revision !== this.revision;
    Object.assign(this, { revision: state.revision, total: state.total, current: state.current });
    if (changed) this.reload();
    else if (moved) this.redraw();
  },
  // What's drawn stays until its part comes anew.
  reload() {
    this.stale = this.chunks;
    this.chunks = new Map();
    this.generation = (this.generation || 0) + 1;
    this.endDrag(false);
    this.redraw();
  },
  entry(index) {
    const at = Math.floor(index / CHUNK);
    return this.chunks.get(at)?.[index % CHUNK] ?? this.stale?.get(at)?.[index % CHUNK];
  },
  async load(chunk) {
    if (this.chunks.has(chunk)) return;
    this.chunks.set(chunk, null);
    const generation = this.generation;
    try {
      const part = await get(`/api/queue?offset=${chunk * CHUNK}&limit=${CHUNK}`);
      if (generation !== this.generation) return;
      this.chunks.set(chunk, part.entries);
      this.stale?.delete(chunk);
      this.editable = part.editable;
      Object.assign(this, { total: part.total, current: part.current });
      this.redraw();
    } catch {
      // Asked for again by the next redraw, which a reconnection brings too.
      if (generation === this.generation) this.chunks.delete(chunk);
    }
  },
  redraw() {
    for (const node of this.nodes.values()) node.remove();
    this.nodes.clear();
    this.draw();
  },
  draw() {
    if (!this.box) return;
    this.count.textContent = this.total || "";
    this.empty.hidden = this.total > 0 || this.revision < 0;
    this.box.style.height = `${this.total * ROW}px`;
    if (!this.placed && this.total) {
      this.placed = true;
      if (this.current > 3) scrollTo(0, this.offset(this.current) - innerHeight / 3);
    }
    const top = scrollY - this.box.offsetTop;
    const first = Math.max(0, Math.floor(top / ROW) - OVERSCAN);
    const last = Math.min(this.total - 1, Math.ceil((top + innerHeight) / ROW) + OVERSCAN);
    for (const [index, node] of this.nodes) {
      if ((index < first || index > last) && index !== this.drag?.from) {
        node.remove();
        this.nodes.delete(index);
      }
    }
    for (let index = first; index <= last; ++index) {
      if (index % CHUNK === 0 || index === first) this.load(Math.floor(index / CHUNK));
      if (this.nodes.has(index)) continue;
      const node = this.row(index);
      this.nodes.set(index, node);
      this.box.append(node);
    }
    this.place();
    this.updateJump();
  },
  offset(index) { return this.box.offsetTop + index * ROW; },
  row(index) {
    const entry = this.entry(index);
    if (!entry) return el(".row.blank", {}, el(".cover"), el(".names", {}, el("b"), el("small")));
    const { track } = entry;
    const current = index === this.current;
    const node = trackRow(track, {
      label: t("Play %1", track.title),
      onopen: () => act("queue/play", this.editable ? { uid: entry.uid } : { index }),
    },
      iconButton("more_vert", t("More"), () => trackSheet(track, { entry, index })),
      this.editable && !entry.fixed && el("div.grip", {
        title: t("Drag to move"), "aria-hidden": "true",
        onpointerdown: (event) => this.startDrag(event, index, node),
      }));
    if (this.editable && !entry.fixed) node.addEventListener("pointerdown", (event) => this.startSwipe(event, node, entry));
    node.classList.toggle("current", current);
    node.classList.toggle("played", index < this.current);
    node.classList.toggle("unavailable", entry.unavailable === true);
    if (current) node.querySelector(".cover").append(el(".bars", {}, el("i"), el("i"), el("i")));
    return node;
  },
  // Rows where they belong, with a gap where the dragged one would go.
  place() {
    for (const [index, node] of this.nodes) {
      let at = index;
      if (this.drag) {
        const { from, to } = this.drag;
        if (index === from) continue;
        if (index > from && index <= to) at -= 1;
        else if (index < from && index >= to) at += 1;
      }
      node.style.transform = `translateY(${at * ROW}px)`;
    }
    if (this.drag) this.drag.node.style.transform = `translateY(${this.drag.y}px)`;
  },
  startDrag(event, index, node) {
    if (event.button) return;
    event.preventDefault();
    const grip = event.currentTarget;
    grip.setPointerCapture(event.pointerId);
    this.drag = { from: index, to: index, node, y: index * ROW, pointer: event.clientY,
      grab: event.clientY + scrollY - this.offset(index) };
    node.classList.add("dragged");
    this.box.classList.add("dragging");
    const drag = this.drag;
    drag.listening = new AbortController();
    const { signal } = drag.listening;
    const follow = () => {
      if (this.drag !== drag) return;
      // The closer to an edge of what's seen, the faster.
      const edge = 72;
      const near = (distance) => Math.min(1, Math.max(0, (edge - distance) / edge));
      scrollBy(0, Math.round(16 * (near(innerHeight - playerHeight() - drag.pointer) - near(drag.pointer - topEdge()))));
      const end = (this.total - 1) * ROW;
      drag.y = Math.min(end, Math.max(0, drag.pointer + scrollY - this.box.offsetTop - drag.grab));
      drag.to = Math.round(drag.y / ROW);
      this.draw();
      requestAnimationFrame(follow);
    };
    grip.addEventListener("pointermove", (move) => { drag.pointer = move.clientY; }, { signal });
    grip.addEventListener("pointerup", () => this.endDrag(true), { signal });
    grip.addEventListener("pointercancel", () => this.endDrag(false), { signal });
    addEventListener("keydown", (pressed) => { if (pressed.key === "Escape") this.endDrag(false); }, { signal });
    requestAnimationFrame(follow);
  },
  endDrag(drop) {
    const drag = this.drag;
    if (!drag) return;
    this.drag = null;
    drag.listening.abort();
    drag.node.classList.remove("dragged");
    this.box?.classList.remove("dragging");
    if (drop && drag.to !== drag.from) this.move(drag.from, drag.to);
    else this.place();
  },
  // A swipe across a row takes it out of the queue: it follows the finger, and
  // let go past a third of its width, or thrown, it leaves; else it comes back.
  // Up and down stays the page's (the rows are `touch-action: pan-y`).
  startSwipe(down, node, entry) {
    if (down.button || this.drag || down.target.closest(".grip")) return;
    const stop = new AbortController();
    let swiping = false;
    let by = 0;
    let speed = 0;
    let last = down;
    addEventListener("pointermove", (move) => {
      if (move.pointerId !== down.pointerId) return;
      const dx = move.clientX - down.clientX;
      const dy = move.clientY - down.clientY;
      if (!swiping) {
        if (Math.abs(dy) > 10 && Math.abs(dy) > Math.abs(dx)) {
          stop.abort(); // a scroll
          return;
        }
        if (Math.abs(dx) < 10 || Math.abs(dx) < Math.abs(dy) * 1.5 || this.drag) return;
        swiping = true;
        node.classList.add("swiping");
      }
      speed = (move.clientX - last.clientX) / Math.max(1, move.timeStamp - last.timeStamp);
      last = move;
      by = dx;
      node.style.translate = `${dx}px 0`;
      node.style.opacity = String(Math.max(.2, 1 - Math.abs(dx) / node.offsetWidth));
    }, { signal: stop.signal });
    const end = (up) => {
      if (up.pointerId !== down.pointerId) return;
      stop.abort();
      if (!swiping) return;
      swallowClick();
      const thrown = Math.abs(speed) > .5 && speed * by > 0 && up.timeStamp - last.timeStamp < 100;
      const leaves = up.type === "pointerup" && (Math.abs(by) > node.offsetWidth / 3 || thrown);
      node.classList.add("settling");
      const back = () => {
        node.style.translate = "";
        node.style.opacity = "";
        settled(node).then(() => node.classList.remove("swiping", "settling"));
      };
      if (!leaves) {
        back();
        return;
      }
      node.style.translate = `${Math.sign(by) * node.offsetWidth}px 0`;
      node.style.opacity = "0";
      // The queue the app then sends is what counts; refused, the row is back.
      settled(node).then(() => act("queue/remove", { uid: entry.uid })).then((done) => { if (!done) back(); });
    };
    addEventListener("pointerup", end, { signal: stop.signal });
    addEventListener("pointercancel", end, { signal: stop.signal });
  },
  // Shown at once; the queue the app then sends is what counts.
  move(from, to) {
    const entry = this.entry(from);
    const before = this.entry(to > from ? to + 1 : to);
    // Its neighbor hasn't loaded: there's nothing to name the place by.
    if (!entry || (!before && to !== this.total - 1)) {
      this.redraw();
      return;
    }
    const all = [];
    for (let i = Math.min(from, to); i <= Math.max(from, to); ++i) all.push(this.entry(i));
    if (to > from) all.push(all.shift());
    else all.unshift(all.pop());
    all.forEach((item, i) => {
      const index = Math.min(from, to) + i;
      const chunk = this.chunks.get(Math.floor(index / CHUNK));
      if (chunk) chunk[index % CHUNK] = item;
    });
    if (from < this.current && to >= this.current) this.current -= 1;
    else if (from > this.current && to <= this.current) this.current += 1;
    this.redraw();
    act("queue/move", { uid: entry.uid, before: to === this.total - 1 ? 0 : before.uid })
      .then((done) => { if (!done) this.reload(); });
  },
  // The way back to what plays, when it's off the screen.
  updateJump() {
    const button = $("to-current");
    let shown = false;
    if (page.name === "queue" && this.box && this.current >= 0 && this.current < this.total && !this.drag) {
      const y = this.offset(this.current) - scrollY;
      const seen = Math.min(y + ROW, innerHeight - playerHeight()) - Math.max(y, topEdge());
      shown = seen < ROW / 2;
      if (shown) setIcon(button.firstChild, y < topEdge() ? "arrow_upward" : "arrow_downward");
    }
    button.classList.toggle("shown", shown);
  },
  showCurrent() {
    const middle = (topEdge() + innerHeight - playerHeight()) / 2;
    scrollTo({ top: this.offset(this.current) + ROW / 2 - middle, behavior: "smooth" });
  },
};
addEventListener("scroll", () => queue.draw(), { passive: true });
addEventListener("resize", () => queue.draw());

function showQueue(scroll) {
  queue.count = el("span");
  queue.box = el("div", { id: "queue" });
  queue.empty = el(".empty", { hidden: true }, icon("playlist_play"), el("b", {}, t("The queue is empty")),
    el("p", {}, t("Find a track above and tap it to play it.")));
  queue.nodes.clear();
  view.replaceChildren(el(".list-head", {}, el("h1", {}, t("Queue")), queue.count), queue.empty, queue.box);
  leave = () => {
    queue.endDrag(false);
    queue.nodes.clear();
    queue.box = null;
  };
  // The list's height first: there's nowhere to scroll to without it.
  queue.box.style.height = `${queue.total * ROW}px`;
  if (queue.placed) scrollTo(0, scroll);
  queue.draw();
}

// --- tracks
// `source`: where it's from, to be marked, when more than one is searched.
function trackRow(track, { label, onopen, source }, ...buttons) {
  const marks = [
    track.video && el("span.video", { role: "img", "aria-label": t("Video"), title: t("Video") }, icon("videocam")),
    source && sourceMark(source),
  ].filter(Boolean);
  return el(".row", {},
    el("button.open", {
      type: "button", onclick: onopen,
      "aria-label": [label, names(track.artists), source?.name].filter(Boolean).join(", "),
    },
      trackCover(track),
      el(".names", {}, el("b", {}, track.title), el("small", {}, names(track.artists))),
      el(".end", {}, marks.length ? el(".marks", {}, marks) : null, el("time", {}, time(track.durationMs)))),
    ...buttons);
}

// The track just tapped, till the app says it plays.
let starting = null;
let startingTimer = 0;
function markRow(row) {
  const current = row.dataset.track === (starting ?? player.state.track?.id);
  row.classList.toggle("current", current);
  const bars = row.querySelector(".cover > .bars");
  if (current && !bars) row.querySelector(".cover").append(el(".bars", {}, el("i"), el("i"), el("i")));
  else if (!current) bars?.remove();
}
function markFound() {
  for (const row of view.querySelectorAll(".row[data-track]")) markRow(row);
}
function setStarting(id) {
  clearTimeout(startingTimer);
  starting = id;
  if (id) startingTimer = setTimeout(() => setStarting(null), STARTING_MS);
  markFound();
}
async function playNow(track) {
  if (player.state.track?.id !== track.id) setStarting(track.id);
  if (!await act("queue/add", { track: track.id, where: "now" }) && starting === track.id) setStarting(null);
}

// A track found: a tap plays it, the queue staying.
function foundRow(track, source) {
  const row = trackRow(track, { label: t("Play %1", track.title), onopen: () => playNow(track), source },
    iconButton("playlist_add", t("Add to the end"), () => add(track, "end")),
    iconButton("more_vert", t("More"), () => trackSheet(track)));
  row.dataset.track = track.id;
  markRow(row);
  return row;
}
async function add(track, where) {
  if (await act("queue/add", { track: track.id, where }))
    toast(where === "next" ? t("Plays next: %1", track.title) : t("Added to the queue: %1", track.title));
}

// --- the sheet, from the bottom of a phone, in the middle of a wide screen
const sheet = $("sheet");
function openSheet(...children) {
  sheet.replaceChildren(el(".grabber", { "aria-hidden": "true" }), ...children);
  if (!sheet.open) sheet.showModal();
  sheet.scrollTop = 0;
  void sheet.offsetHeight; // where it comes from first
  sheet.classList.add("up");
  sheet.focus(); // rather than the first action, which would look chosen
}
function closeSheet() {
  if (!sheet.open || !sheet.classList.contains("up")) return;
  sheet.classList.remove("up");
  settled(sheet).then(() => { if (!sheet.classList.contains("up")) sheet.close(); });
}
sheet.addEventListener("click", (event) => { if (event.target === sheet) closeSheet(); });
sheet.addEventListener("cancel", (event) => {
  event.preventDefault();
  closeSheet();
});
// Anywhere while there's nothing to scroll, else by the head.
pullDown(sheet, sheet,
  (event) => !wide.matches && (sheet.scrollHeight <= sheet.clientHeight || !!event.target.closest(".grabber, .sheet-head")),
  closeSheet);

// What comes after the sheet is up grows into its place.
const grows = (...children) => el(".grows", {}, el("div", {}, ...children));

function trackSheet(track, queued) {
  const action = (symbol, text, run, cls = "") => el(`button.action${cls}`, {
    type: "button", onclick: () => { closeSheet(); run(); },
  }, icon(symbol), text);
  const actions = [];
  if (!queued) {
    actions.push(action("playlist_play", t("Play next"), () => add(track, "next")),
      action("playlist_add", t("Add to the end"), () => add(track, "end")));
  } else {
    const { entry, index } = queued;
    const next = queue.entry(queue.current + 1);
    if (queue.editable && !entry.fixed) {
      if (queue.current >= 0 && index !== queue.current + 1)
        actions.push(action("playlist_play", t("Play next"),
          () => act("queue/move", { uid: entry.uid, before: next ? next.uid : 0 })));
      if (index !== queue.total - 1)
        actions.push(action("playlist_add", t("Add to the end"), () => act("queue/move", { uid: entry.uid, before: 0 })));
      actions.push(action("close", t("Remove from the queue"), () => act("queue/remove", { uid: entry.uid })));
    }
  }
  for (const artist of track.artists || []) {
    if (artist.id) actions.push(action("person", artist.name, () => openPage("artist", artist.id)));
  }
  const toAlbum = track.album?.id ? () => openPage("album", track.album.id) : null;
  if (toAlbum) actions.push(action("album", track.album.title, toAlbum));

  const fact = (label, ...value) => el(".fact", {}, el("span", {}, label), el("span", {}, ...value));
  const quality = el("span");
  const qualityFact = grows(el(".fact", {}, el("span", {}, t("Quality")), quality));
  const webPage = grows();
  const known = sources?.find((source) => source.id === track.sourceId);
  openSheet(
    el(".sheet-head", {},
      cover(track.cover, track.album?.title || track.title, { caption: () => trackCaption(track) }),
      el("div", {}, el("h2", {}, track.title), el("p", {}, names(track.artists)),
        track.explicit ? el("small", {}, t("Explicit")) : null)),
    el(".facts", {},
      track.album?.title ? fact(t("Album"), toAlbum
        ? el("button.link", { type: "button", onclick: toAlbum }, track.album.title) : track.album.title) : null,
      track.durationMs ? fact(t("Duration"), time(track.durationMs)) : null,
      qualityFact,
      fact(t("Source"), sourceMark(known || { id: track.sourceId, name: track.source, hasIcon: true }), track.source)),
    ...actions, webPage);
  details(track, (found) => {
    if (found.quality) {
      quality.textContent = found.quality;
      qualityFact.classList.add("grown");
    }
    if (isWeb(found.webUrl)) {
      webPage.firstChild.append(el("a.action", {
        href: found.webUrl, target: "_blank", rel: "noopener noreferrer", onclick: closeSheet,
      }, icon("open_in_new"), t("Open track page")));
      webPage.classList.add("grown");
    }
  });
}
// An answer for a sheet that shows something else by now is dropped.
let asked = 0;
async function details(track, draw) {
  const mine = ++asked;
  try {
    const found = await get(`/api/track/${track.id}`);
    if (mine === asked && sheet.open) draw(found);
  } catch { /* the sheet stands as it is */ }
}
const isWeb = (url) => /^https?:\/\//i.test(url || "");

function drawAnimalButton() {
  const button = $("animal-button");
  button.textContent = animal;
  const label = t("Your icon");
  button.title = label;
  button.setAttribute("aria-label", label);
}

function animalSheet() {
  asked += 1;
  const choices = animals.map((emoji) => el(`button.animal-choice${emoji === animal ? ".selected" : ""}`, {
    type: "button",
    "aria-pressed": String(emoji === animal),
    onclick: () => {
      animal = emoji;
      try { localStorage.setItem(ANIMAL_STORE, animal); } catch { /* ignore */ }
      drawAnimalButton();
      closeSheet();
      act("guest", { animal });
    },
  }, emoji));
  openSheet(
    el("h2.sheet-title", {}, t("Choose your animal")),
    el(".animal-grid", {}, ...choices));
}

function openPage(name, id) {
  // In place of the open player: Back goes to what was under it.
  const over = up;
  closePlayer();
  closeSheet();
  if (page.name !== name || page.id !== id) open({ name, id }, over);
  else if (over) goBack();
}

// --- a picture over the whole screen (the apps' FullScreenPicture): it grows
// out of its place and back, and zooms under two fingers, a double tap, a wheel
const viewer = {
  box: $("picture"),
  shown: null, // what's shown: its place, its shape
  zoom: 1,
  pan: { x: 0, y: 0 },
};
const trackCaption = (track) => {
  const artists = (track.artists || []).filter((artist) => artist.id);
  const toAlbum = track.album?.id ? () => openPage("album", track.album.id) : null;
  return [
    { icon: "music_note", text: track.title, run: toAlbum },
    { icon: "person", text: names(track.artists), run: artists.length === 1 ? () => openPage("artist", artists[0].id) : null },
    { icon: "album", text: track.album?.title, run: toAlbum },
  ];
};

const pictureLines = (origin) => origin.caption().filter((line) => line.text);
const captionButtons = (lines) => lines.map((line) => el("button", {
  type: "button",
  // Without a page of its own it only closes, as a tap anywhere does.
  onclick: () => goBack(line.run),
}, icon(line.icon), el("span", {}, line.text)));

// The playing track's picture goes on with what plays: `origin` is its new place.
function followPicture(origin) {
  const shown = viewer.shown;
  const lines = pictureLines(origin);
  shown.origin = origin;
  viewer.box.querySelector(".caption").replaceChildren(...captionButtons(lines));
  viewer.box.setAttribute("aria-label", lines[0]?.text || t("Show the picture"));
  // The one before stays till this one is here.
  coverUrl(origin.dataset.cover, true).then(async (src) => {
    const image = el("img", { src, alt: lines[0]?.text || "", draggable: false });
    await image.decode();
    if (viewer.shown !== shown || shown.origin !== origin) return;
    shown.aspect = image.naturalWidth / image.naturalHeight;
    shown.frame.replaceChildren(image);
    zoomTo(1, { x: 0, y: 0 }, { x: 0, y: 0 });
    put(shown.frame, screenRect(shown));
    if (!origin.classList.contains("inset")) origin.style.visibility = "hidden";
  }).catch(() => {});
}

function openPicture(origin) {
  const small = origin.querySelector("img:not(.under):not(.large)") || origin.querySelector("img.large");
  if (!small || viewer.shown || backing) return;
  const large = origin.querySelector("img.large");
  const lines = pictureLines(origin);
  const frame = el(".frame", {}, el("img", { src: small.src, alt: lines[0]?.text || "", draggable: false }));
  const zoomer = el(".zoomer", {}, frame);
  const shown = { origin, frame, zoomer, aspect: small.naturalWidth / small.naturalHeight };
  const sharper = (src) => {
    const image = el("img.large", { src, alt: "", draggable: false });
    image.decode().then(() => frame.append(image), () => {});
  };
  if (large) sharper(large.src);
  else coverUrl(origin.dataset.cover, true).then(sharper, () => {});
  viewer.box.replaceChildren(el(".backdrop"), zoomer,
    el(".caption", {}, captionButtons(lines)),
    el("button.sr", { type: "button", onclick: () => goBack() }, t("Close")));
  viewer.box.setAttribute("aria-label", lines[0]?.text || t("Show the picture"));

  history.replaceState({ ...history.state, scroll: scrollY }, "");
  history.pushState({ ...history.state, picture: true }, "");
  viewer.shown = shown;
  viewer.zoom = 1;
  viewer.pan = { x: 0, y: 0 };
  viewer.box.classList.remove("up");
  if (!viewer.box.open) viewer.box.showModal();
  viewer.box.focus();
  put(frame, placeRect(shown));
  // Seen over the screen instead of in its place; one with a blurred copy around stays.
  if (!origin.classList.contains("inset")) origin.style.visibility = "hidden";
  void frame.offsetHeight;
  viewer.box.classList.add("up");
  put(frame, screenRect(shown));
}
// Where the picture lies in its place: all of a cropped square, else the part
// of the square that is the picture.
function placeRect({ origin, aspect }) {
  const box = origin.getBoundingClientRect();
  const side = Math.min(box.width, box.height);
  const inset = origin.classList.contains("inset");
  const width = inset && aspect < 1 ? side * aspect : side;
  const height = inset && aspect > 1 ? side / aspect : side;
  return {
    left: box.left + (box.width - width) / 2, top: box.top + (box.height - height) / 2, width, height,
    radius: inset ? "0px" : getComputedStyle(origin).borderRadius,
  };
}
// Whole, in the middle of the screen.
function screenRect({ aspect }) {
  const room = { width: viewer.box.clientWidth, height: viewer.box.clientHeight };
  const width = Math.min(room.width - 32, (room.height - 32) * aspect);
  return { left: (room.width - width) / 2, top: (room.height - width / aspect) / 2, width, height: width / aspect, radius: "0px" };
}
function put(frame, { left, top, width, height, radius }) {
  Object.assign(frame.style, {
    left: `${left}px`, top: `${top}px`, width: `${width}px`, height: `${height}px`, borderRadius: radius,
  });
}
function closePicture() {
  const shown = viewer.shown;
  if (!shown) return;
  viewer.shown = null;
  clearTimeout(tapped.closing);
  const { origin, frame, zoomer } = shown;
  viewer.box.classList.remove("up", "pulled");
  viewer.box.style.removeProperty("--pulled");
  zoomer.classList.add("gliding");
  zoomer.style.transform = "";
  frame.style.translate = "";
  const seen = origin.isConnected && origin.getClientRects().length;
  if (seen) put(frame, placeRect(shown));
  else frame.style.opacity = "0";
  Promise.all([settled(frame), settled(zoomer)]).then(() => {
    origin.style.visibility = "";
    // Another one may have opened meanwhile.
    if (!viewer.shown) viewer.box.close();
  });
}
addEventListener("resize", () => { if (viewer.shown) put(viewer.shown.frame, screenRect(viewer.shown)); });
viewer.box.addEventListener("cancel", (event) => {
  event.preventDefault();
  goBack();
});

// Larger or smaller, with what was under `from` now under `to`.
function zoomTo(zoom, from, to, oldZoom = viewer.zoom, oldPan = viewer.pan) {
  const next = Math.max(1, Math.min(MAX_ZOOM, zoom));
  viewer.zoom = next;
  panTo(to.x - (from.x - oldPan.x) * next / oldZoom, to.y - (from.y - oldPan.y) * next / oldZoom);
}
// No further than the picture's edges.
function panTo(x, y) {
  const { frame, zoomer } = viewer.shown;
  const room = (size, screen) => Math.max(0, (size * viewer.zoom - screen) / 2);
  const roomX = room(frame.offsetWidth, viewer.box.clientWidth);
  const roomY = room(frame.offsetHeight, viewer.box.clientHeight);
  viewer.pan = { x: Math.max(-roomX, Math.min(roomX, x)), y: Math.max(-roomY, Math.min(roomY, y)) };
  zoomer.style.transform = `translate(${viewer.pan.x}px, ${viewer.pan.y}px) scale(${viewer.zoom})`;
}
const fromMiddle = ({ x, y }) => ({ x: x - viewer.box.clientWidth / 2, y: y - viewer.box.clientHeight / 2 });
const fingers = new Map();
let gesture = null;
const tapped = { at: 0, x: 0, y: 0, closing: 0 };
// The fingers as one: where their middle is and how far apart they are.
function hold() {
  const [a, b = a] = [...fingers.values()];
  return {
    middle: fromMiddle({ x: (a.x + b.x) / 2, y: (a.y + b.y) / 2 }),
    apart: Math.hypot(a.x - b.x, a.y - b.y),
  };
}
viewer.box.addEventListener("pointerdown", (event) => {
  if (!viewer.shown || event.button || event.target.closest("button")) return;
  // One left over from a gesture that never ended.
  if (event.isPrimary) fingers.clear();
  viewer.box.setPointerCapture(event.pointerId);
  clearTimeout(tapped.closing);
  viewer.shown.zoomer.classList.remove("gliding");
  fingers.set(event.pointerId, { x: event.clientX, y: event.clientY });
  gesture = {
    ...hold(), zoom: viewer.zoom, pan: viewer.pan, x: event.clientX, y: event.clientY,
    moved: false, many: fingers.size > 1, pulled: 0, speed: 0, last: event, target: event.target,
  };
});
viewer.box.addEventListener("pointermove", (event) => {
  if (!viewer.shown || !fingers.has(event.pointerId)) return;
  fingers.set(event.pointerId, { x: event.clientX, y: event.clientY });
  const now = hold();
  if (fingers.size > 1) {
    zoomTo(gesture.zoom * now.apart / gesture.apart, gesture.middle, now.middle, gesture.zoom, gesture.pan);
    return;
  }
  const by = { x: event.clientX - gesture.x, y: event.clientY - gesture.y };
  if (!gesture.moved && Math.hypot(by.x, by.y) < 10) return;
  gesture.moved = true;
  if (viewer.zoom > 1) {
    panTo(gesture.pan.x + by.x, gesture.pan.y + by.y);
  } else if (!gesture.many) {
    gesture.speed = (event.clientY - gesture.last.clientY) / Math.max(1, event.timeStamp - gesture.last.timeStamp);
    gesture.last = event;
    gesture.pulled = Math.max(0, by.y);
    viewer.box.classList.add("pulled");
    viewer.box.style.setProperty("--pulled", gesture.pulled / viewer.box.clientHeight);
    viewer.shown.frame.style.translate = `0 ${gesture.pulled}px`;
  }
});
function lift(event) {
  if (!viewer.shown || !fingers.delete(event.pointerId)) return;
  if (fingers.size) {
    // The one that stays goes on from here, without a jump.
    const [rest] = fingers.values();
    Object.assign(gesture, hold(), { zoom: viewer.zoom, pan: viewer.pan, x: rest.x, y: rest.y, moved: true });
    return;
  }
  const { pulled, speed, last, moved, many, target } = gesture;
  if (pulled) {
    viewer.box.classList.remove("pulled");
    if (event.type === "pointerup" && (pulled > viewer.box.clientHeight / 4 || (speed > .5 && event.timeStamp - last.timeStamp < 100))) {
      goBack();
    } else {
      viewer.box.style.removeProperty("--pulled");
      viewer.shown.frame.style.translate = "";
    }
    return;
  }
  if (moved || many || event.type !== "pointerup") return;
  // Beside the picture there's nothing to wait for.
  if (!target.closest(".frame")) {
    goBack();
    return;
  }
  const again = event.timeStamp - tapped.at < 350 && Math.hypot(event.clientX - tapped.x, event.clientY - tapped.y) < 80;
  Object.assign(tapped, { at: again ? 0 : event.timeStamp, x: event.clientX, y: event.clientY });
  if (again) {
    viewer.shown.zoomer.classList.add("gliding");
    const at = fromMiddle(tapped);
    zoomTo(viewer.zoom > 1 ? 1 : 2.5, at, at);
  } else {
    // A moment late, to be sure no second tap follows.
    tapped.closing = setTimeout(() => goBack(), 300);
  }
}
viewer.box.addEventListener("pointerup", lift);
viewer.box.addEventListener("pointercancel", lift);
viewer.box.addEventListener("wheel", (event) => {
  event.preventDefault();
  if (!viewer.shown) return;
  viewer.shown.zoomer.classList.remove("gliding");
  const at = fromMiddle({ x: event.clientX, y: event.clientY });
  zoomTo(viewer.zoom * Math.exp(-event.deltaY / 400), at, at);
}, { passive: false });

// --- search
let typing = 0;
$("search").addEventListener("input", () => {
  $("search-clear").hidden = !$("search").value;
  clearTimeout(typing);
  typing = setTimeout(search, 450);
});
$("search").addEventListener("keydown", (event) => {
  if (event.key !== "Enter") return;
  clearTimeout(typing);
  search();
  $("search").blur(); // the keyboard away
});
$("search-clear").addEventListener("click", () => {
  clearTimeout(typing);
  $("search").value = "";
  $("search-clear").hidden = true;
  if (page.name === "search") back();
  $("search").focus();
});
function search() {
  const q = $("search").value.trim();
  if (q === (page.name === "search" ? page.q : "")) return;
  if (!q) back();
  else open({ name: "search", q }, page.name === "search");
}
function back() {
  if (history.state?.page) history.back();
  else open({ name: "queue" }, true);
}
$("back").addEventListener("click", back);

// --- the services search goes over, each on or off; kept by name, as a handle
// only lasts as long as the app runs
let sources = null; // as the app last listed them
let off = new Set();
try { off = new Set(JSON.parse(sessionStorage.getItem(SOURCES_STORE) || "[]")); } catch { /* all of them */ }
const sourceIcons = new Map(); // handle -> Promise of a blob: URL

// Its icon tinted like the text, or its first letter where it has none.
function sourceMark(source) {
  const node = el("span.source", { role: "img", "aria-label": source.name, title: source.name });
  const letter = () => {
    node.classList.add("letter");
    node.textContent = [...source.name][0] || "";
  };
  if (!source.hasIcon) {
    letter();
    return node;
  }
  let url = sourceIcons.get(source.id);
  if (!url) {
    url = ask(`/api/source-icon/${source.id}`)
      .then((response) => response.blob()).then((blob) => URL.createObjectURL(blob));
    url.catch(() => sourceIcons.delete(source.id));
    sourceIcons.set(source.id, url);
  }
  url.then((src) => {
    const mask = el("i.icon", { "aria-hidden": "true" });
    mask.style.setProperty("--icon", `url("${src}")`);
    node.append(mask);
  }, letter);
  return node;
}
const searched = () => (sources || []).filter((source) => !off.has(source.name));

const artistTile = (artist, source) => el("button.tile.artist", { type: "button", onclick: () => openPage("artist", artist.id) },
  tileArt(cover(artist.cover, artist.name, { symbol: "person", round: true }), source), el("b", {}, artist.name));
const albumTile = (album, about, source) => el("button.tile", { type: "button", onclick: () => openPage("album", album.id) },
  tileArt(cover(album.cover, album.title, { symbol: "album", crop: true }), source),
  el("b", {}, album.title), el("small", {}, about));
const tileArt = (art, source) => el("span.art-box", {}, art, source ? sourceMark(source) : null);
const shelf = (title, tiles) => tiles.length ? [el("h2", {}, title), el(".shelf", {}, tiles)] : [];
const albumAbout = (album) => [names(album.artists), album.year].filter(Boolean).join(" · ");

// The query over the services that are on.
async function searchFor(q, signal, anew = false) {
  const path = `/api/search?q=${encodeURIComponent(q)}`;
  if (off.size && !sources) sources = (await get("/api/search?q=", signal)).sources;
  // None left on (renamed, gone): all of them.
  const on = searched();
  const chosen = off.size && on.length ? on.map((source) => `&source=${encodeURIComponent(source.id)}`).join("") : "";
  try {
    const found = await get(path + chosen, signal);
    sources = found.sources || [];
    return found;
  } catch (error) {
    // The app was restarted: its handles are new.
    if (error.status !== 410 || anew) throw error;
    sources = null;
    return searchFor(q, signal, true);
  }
}

function showSearch(scroll) {
  const { q } = page;
  const chips = el(".chips.sources", { role: "group", "aria-label": t("Search") });
  const results = el("div");
  let running = null;
  view.replaceChildren(chips, results);
  leave = () => running?.abort();

  const drawChips = () => {
    chips.hidden = !sources || sources.length < 2;
    if (chips.hidden) return;
    // Made once for a list of services: a chip keeps its focus and place.
    const listed = sources.map((source) => source.id).join();
    if (chips.dataset.listed !== listed) {
      chips.dataset.listed = listed;
      chips.replaceChildren(...sources.map((source) => el("button.chip", {
        type: "button",
        onclick: () => {
          if (!off.has(source.name) && searched().length < 2) return;
          if (!off.delete(source.name)) off.add(source.name);
          try { sessionStorage.setItem(SOURCES_STORE, JSON.stringify([...off])); } catch { /* for this page only */ }
          drawChips();
          load();
        },
      }, sourceMark(source), source.name)));
    }
    sources.forEach((source, i) => chips.children[i].setAttribute("aria-pressed", String(!off.has(source.name))));
  };

  const draw = (found) => {
    const { artists, albums, tracks, failed = [] } = found;
    const missing = failed.length ? el("p.hint", {}, t("Couldn't search in: %1", failed.join(", "))) : null;
    results.classList.remove("stale");
    if (!artists.length && !albums.length && !tracks.length) {
      results.replaceChildren(el(".empty", {}, icon("search"), el("b", {}, t("Nothing found")), missing));
      return;
    }
    const marked = searched().length > 1;
    const from = (item) => (marked ? sources.find((source) => source.id === item.sourceId) : undefined);
    const row = (track) => foundRow(track, from(track));
    results.replaceChildren(...[missing,
      ...(tracks.length ? [el("h2", {}, t("Tracks")), ...tracks.slice(0, 5).map(row)] : []),
      ...shelf(t("Artists"), artists.map((artist) => artistTile(artist, from(artist)))),
      ...shelf(t("Albums"), albums.map((album) => albumTile(album, albumAbout(album), from(album)))),
      ...(tracks.length > 5 ? [el("h2", {}, t("More tracks")), ...tracks.slice(5).map(row)] : []),
    ].filter(Boolean));
  };

  const load = async (restore) => {
    running?.abort();
    const abort = running = new AbortController();
    const name = `search:${q}:${[...off].sort().join()}`;
    let found = loaded.get(name);
    if (!found) {
      // What's there stays till the next comes.
      if (results.querySelector("h2")) results.classList.add("stale");
      else results.replaceChildren(el(".spinner"));
      try {
        found = await searchFor(q, abort.signal);
      } catch (error) {
        if (!abort.signal.aborted) fail(error, () => show(page, 0), results);
        return;
      }
      if (abort.signal.aborted) return;
      remember(name, found);
    } else {
      sources = found.sources || [];
    }
    drawChips();
    draw(found);
    if (restore !== undefined) scrollTo(0, restore);
  };
  drawChips();
  scrollTo(0, 0);
  load(scroll);
}

// --- an artist, an album
function about(text, read = false) {
  if (!text) return [];
  const node = el(`p.about${read ? "" : ".short"}`, {}, text);
  const more = el("button.more", { type: "button", hidden: true, onclick: () => { node.classList.remove("short"); more.remove(); } },
    t("Read more"));
  requestAnimationFrame(() => { more.hidden = node.scrollHeight <= node.clientHeight + 2; });
  return read ? [node] : [node, more];
}
// Where else to read about an artist or an album, as on the apps' page.
function webLinks(links, webUrl) {
  const chip = (symbol, text, url) => el("a.chip", { href: url, target: "_blank", rel: "noopener noreferrer" },
    icon(symbol), text);
  const chips = links.filter((link) => isWeb(link.url) && (link.kind === "official" || link.title))
    .map((link) => chip("public", link.kind === "official" ? t("Official site") : link.title, link.url));
  if (isWeb(webUrl)) chips.push(chip("open_in_new", t("Artist page"), webUrl));
  return chips.length ? el(".chips.links", {}, chips) : "";
}
function showArtist(scroll) {
  fill(`/api/artist/${page.id}`, ({ artist, description, facts, albums = [], similar = [], popular = [], links = [], webUrl }) => {
    const caption = () => [{ icon: "person", text: artist.name }];
    view.replaceChildren(
      el(".page-head", {}, cover(artist.cover, artist.name, { symbol: "person", round: true, large: true, caption }),
        el("div", {}, el("h1", {}, artist.name), el("p", {}, facts || artist.source))),
      ...about(description),
      webLinks(links, webUrl),
      ...(popular.length ? [el("h2", {}, t("Popular tracks")), ...popular.map((track) => foundRow(track))] : []),
      ...shelf(t("Albums"), albums.map((album) => albumTile(album, album.year ? String(album.year) : ""))),
      ...shelf(t("Similar artists"), similar.map((similarTo) => artistTile(similarTo))));
  }, scroll);
}
function artistLinks(artists) {
  return (artists || []).flatMap((artist, i) => [i ? ", " : "", artist.id
    ? el("button.link", { type: "button", onclick: () => openPage("artist", artist.id) }, artist.name) : artist.name]);
}
function drawAlbum({ album, description, links = [], tracks = [], more }) {
  const artists = (album.artists || []).filter((artist) => artist.id);
  const caption = () => [
    { icon: "album", text: album.title },
    { icon: "person", text: names(album.artists), run: artists.length === 1 ? () => openPage("artist", artists[0].id) : null },
  ];
  const read = view.querySelector(".about") && !view.querySelector(".about.short");
  view.replaceChildren(
    el(".page-head", {}, cover(album.cover, album.title, { symbol: "album", large: true, caption }),
      el("div", {}, el("h1", {}, album.title), el("p", {}, ...artistLinks(album.artists)),
        el("p", {}, [album.year, album.source].filter(Boolean).join(" · ")))),
    ...about(description, read),
    webLinks(links),
    el("h2", {}, t("Tracks")),
    ...tracks.map((track) => foundRow(track)),
    more ? el("p.hint", {}, t("Only the first tracks are shown.")) : "");
}
// The tracks the app has saved are asked for beside the service's own, and
// shown meanwhile, or instead when the service doesn't answer.
function showAlbum(scroll) {
  const path = `/api/album/${page.id}`;
  const cached = loaded.get(path);
  if (cached) {
    drawAlbum(cached);
    scrollTo(0, scroll);
    return;
  }
  const abort = new AbortController();
  leave = () => abort.abort();
  view.replaceChildren(el(".spinner"));
  scrollTo(0, 0);
  let shown = false;
  const saved = get(`${path}?saved=1`, abort.signal).then((data) => {
    if (abort.signal.aborted || shown) return;
    shown = true;
    drawAlbum(data);
    scrollTo(0, scroll);
  }, () => {});
  get(path, abort.signal).then((data) => {
    if (abort.signal.aborted) return;
    remember(path, data);
    const at = shown ? scrollY : scroll;
    shown = true;
    drawAlbum(data);
    scrollTo(0, at);
  }, async (error) => {
    await saved;
    if (!abort.signal.aborted && !shown) fail(error, () => show(page, 0));
  });
}

// --- the player
const player = { state: {}, at: 0, shown: null };
const playerBox = $("player");
let parts = {};
const wide = matchMedia("(min-width: 900px)");
// The bar's height as it's drawn, the screen's inset under it included.
const barProbe = el("div.bar-probe", { "aria-hidden": "true" });
document.body.append(barProbe);
const playerHeight = () => barProbe.offsetHeight;
const topEdge = () => $("top").getBoundingClientRect().bottom;

function position() {
  const { playing, loading, positionMs = 0, durationMs = 0 } = player.state;
  const passed = playing && !loading ? performance.now() - player.at : 0;
  return Math.min(durationMs || Infinity, positionMs + passed);
}

// A slider being moved isn't moved by what the app says meanwhile, nor just after.
function slider(label, onmove, ondrop) {
  const input = el("input", { type: "range", min: 0, max: 100, step: 1, "aria-label": label });
  let held = 0;
  input.held = () => performance.now() < held;
  input.show = (value) => {
    input.value = value;
    input.style.setProperty("--fill", `${((input.value - input.min) / (input.max - input.min || 1)) * 100}%`);
  };
  input.addEventListener("input", () => {
    held = performance.now() + 60000;
    input.show(input.value);
    onmove(Number(input.value));
  });
  input.addEventListener("change", () => {
    held = performance.now() + 800;
    ondrop(Number(input.value));
  });
  return input;
}

function buildPlayer() {
  const toggle = () => {
    const playing = !player.state.playing;
    player.state = { ...player.state, positionMs: position(), playing };
    player.at = performance.now();
    drawPlayer(); // at once, whatever the network
    act(playing ? "player/play" : "player/pause");
  };
  let volumeSent = 0;
  let volumeLast = 0;
  const sendVolume = (value) => {
    clearTimeout(volumeSent);
    const wait = Math.max(0, volumeLast + 120 - performance.now());
    volumeSent = setTimeout(() => {
      volumeLast = performance.now();
      act("player/volume", { volume: value });
    }, wait);
  };
  parts = {
    barCover: el("div"),
    barTitle: el("b"), barArtist: el("small"),
    line: el("i"),
    // Fills the screen whatever its shape: no blurred copy under it.
    glow: Object.assign(el(".glow"), { cropped: true }),
    art: el(".art"),
    open: el("button.open", { type: "button", "aria-label": t("Open the player"), onclick: openPlayer }),
    fold: iconButton("expand_more", t("Close"), foldPlayer, ".fold"),
    title: el("h1"), artist: el("p"),
    seek: slider(t("Position"), (value) => { parts.passed.textContent = time(value); }, (value) => {
      player.state = { ...player.state, positionMs: value };
      player.at = performance.now();
      act("player/seek", { positionMs: value });
    }),
    passed: el("span"), length: el("span"),
    shuffle: iconButton("shuffle", t("Shuffle"), () => act("player/shuffle", { on: !player.state.shuffle })),
    repeat: iconButton("repeat", t("Repeat"), () => {
      const modes = player.state.radio ? ["off", "one"] : ["off", "all", "one"];
      act("player/repeat", { mode: modes[(modes.indexOf(player.state.repeat) + 1) % modes.length] });
    }),
    volume: slider(t("Volume"), sendVolume, sendVolume),
    speaker: iconButton("speaker", t("This device as a speaker"), () => {
      speaking.invited = false;
      speakerSheet();
    }),
    more: iconButton("more_vert", t("More"), () => trackSheet(player.state.track, { entry: { fixed: true } })),
    plays: [0, 1].map(() => iconButton("play_arrow", t("Play"), toggle, ".play")),
    moves: [],
  };
  const step = (name, label, path) => {
    const button = iconButton(name, label, () => act(path));
    parts.moves.push(button);
    return button;
  };
  parts.head = el(".head", {}, parts.fold, el(".head-end", {}, parts.speaker, parts.more));
  parts.open.append(parts.barCover, el(".names", {}, parts.barTitle, parts.barArtist));
  parts.volumeBox = el(".volume", {}, icon("volume_down"), parts.volume, icon("volume_up"));
  playerBox.setAttribute("aria-label", t("Player"));
  playerBox.replaceChildren(
    el(".line", {}, parts.line),
    el(".bar", {}, parts.open, parts.plays[0], step("skip_next", t("Next"), "player/next")),
    el(".full", {}, parts.glow,
      parts.head,
      parts.art,
      el(".title", {}, parts.title, parts.artist),
      el("div", {}, parts.seek, el(".times", {}, parts.passed, parts.length)),
      el(".controls", {}, parts.shuffle, step("skip_previous", t("Previous"), "player/previous"),
        parts.plays[1], step("skip_next", t("Next"), "player/next"), parts.repeat),
      parts.volumeBox));
  for (const area of [parts.head, parts.art]) pullDown(area, playerBox, () => up, foldPlayer);
}

// A phone's player, over the page: it slides up from the bar and back into it.
let up = false;
let folds = 0;
function openPlayer() {
  if (up || backing || !player.state.track) return;
  history.replaceState({ ...history.state, scroll: scrollY }, "");
  history.pushState({ ...history.state, player: true }, "");
  showPlayer();
}
function showPlayer() {
  if (up || wide.matches || !player.state.track) return;
  up = true;
  folds += 1;
  // Folded first, to slide up from there, and at once: getting there would be
  // a transition too, one that starts from the top.
  playerBox.classList.add("open", "pulled");
  void playerBox.offsetHeight;
  playerBox.classList.remove("pulled");
  playerBox.classList.add("up");
  behind(true);
  parts.fold.focus({ preventScroll: true });
}
function closePlayer() {
  if (!up) return;
  up = false;
  const mine = ++folds;
  const focused = playerBox.contains(document.activeElement);
  playerBox.scrollTop = 0;
  playerBox.classList.remove("up");
  behind(false);
  if (focused) parts.open.focus({ preventScroll: true });
  settled(playerBox).then(() => { if (mine === folds) playerBox.classList.remove("open"); });
}
function behind(covered) {
  document.body.style.overflow = covered ? "hidden" : "";
  $("top").inert = view.inert = covered;
}
// By the arrow, a swipe, Escape, or because there's nothing left to show.
function foldPlayer() {
  if (!up) return;
  closePlayer();
  if (history.state?.player) goBack();
}
addEventListener("keydown", (event) => {
  if (event.key === "Escape" && !sheet.open && !viewer.box.open) foldPlayer();
});
// Beside the list there's nothing to fold.
wide.addEventListener("change", () => {
  if (!wide.matches) return;
  foldPlayer();
  playerBox.classList.remove("open");
});

function drawPlayer() {
  const { track, playing = false, loading = false, durationMs = 0, shuffle, repeat, radio, volume } = player.state;
  document.title = track ? `${track.title} — ${names(track.artists)}` : "CloudMus";
  if (!track) foldPlayer();
  if (track && track.id === starting) setStarting(null);
  else markFound();
  const shown = track ? track.id : "";
  if (player.shown !== shown) {
    player.shown = shown;
    parts.barTitle.textContent = track ? track.title : t("Nothing is playing");
    parts.barArtist.textContent = track ? names(track.artists) : "";
    parts.title.textContent = parts.barTitle.textContent;
    parts.artist.replaceChildren(...(track ? artistLinks(track.artists) : []));
    parts.barCover.replaceChildren(track ? trackCover(track) : cover("", "", {}));
    const following = viewer.shown && parts.art.contains(viewer.shown.origin);
    parts.art.replaceChildren(track ? trackCover(track, { large: true, caption: () => trackCaption(track) }) : cover("", ""));
    if (following) {
      if (track?.cover) followPicture(parts.art.firstChild);
      else goBack();
    }
    parts.glow.replaceChildren();
    parts.glow.style.setProperty("--aura", aura(track?.album?.title || track?.title));
    if (track) loadCover(track.cover, false, parts.glow);
  }
  document.body.classList.toggle("playing", playing);
  for (const button of parts.plays) {
    const label = playing ? t("Pause") : t("Play");
    setIcon(button.firstChild, playing ? "pause" : "play_arrow");
    button.title = label;
    button.setAttribute("aria-label", label);
    button.setAttribute("aria-busy", String(loading));
    button.disabled = !track;
  }
  for (const button of parts.moves) button.disabled = !track;
  parts.more.hidden = !track;
  drawSpeakerButton();
  parts.shuffle.hidden = radio === true;
  parts.shuffle.classList.toggle("on", shuffle === true);
  parts.shuffle.setAttribute("aria-pressed", String(shuffle === true));
  parts.repeat.classList.toggle("on", !!repeat && repeat !== "off");
  parts.repeat.setAttribute("aria-label", { all: t("Repeat: list"), one: t("Repeat: track") }[repeat] || t("Repeat: off"));
  setIcon(parts.repeat.firstChild, repeat === "one" ? "repeat_one" : "repeat");
  parts.volumeBox.hidden = volume === undefined;
  if (volume !== undefined && !parts.volume.held()) parts.volume.show(volume);
  parts.seek.disabled = !durationMs;
  parts.seek.max = durationMs || 1;
  parts.length.textContent = durationMs ? time(durationMs) : "";
  drawPosition();
}
function drawPosition() {
  const { durationMs } = player.state;
  const at = position();
  parts.line.style.transform = `scaleX(${durationMs ? at / durationMs : 0})`;
  if (parts.seek.held()) return;
  parts.seek.show(at);
  parts.seek.setAttribute("aria-valuetext", time(at));
  parts.passed.textContent = durationMs ? time(at) : "";
}

// --- this device as a speaker
// Remember the room place, timing correction and volume for the next join.
const speaking = { wanted: false, event: null, state: { status: "stopped" }, saved: { place: "stereo", offsetMs: 0, volume: 100 }, draw: () => {} };
try { Object.assign(speaking.saved, JSON.parse(localStorage.getItem(SPEAKER_STORE) || "{}")); } catch { /* as it is */ }
const OFFSET_MAX = 1000;
const decoder = new SoundDecoder();
let knownLatencyMs = 0;
try { knownLatencyMs = Number(localStorage.getItem(LATENCY_STORE)); } catch { /* measured anew */ }
const speaker = new Speaker({
  decoder,
  knownLatencyMs,
  onLatency: (ms) => { try { localStorage.setItem(LATENCY_STORE, ms); } catch { /* for this time only */ } },
  getTime: (signal) => get("/api/time", signal),
  getSound: async ({ stream, format, from, frames, report }, signal) => {
    const params = new URLSearchParams({ format, from });
    if (frames !== undefined) params.set("frames", frames);
    if (report) {
      for (const [name, value] of Object.entries(report)) {
        if (value !== undefined) params.set(name, value);
      }
    }
    const response = await ask(`/api/sound/${stream}?${params}`, { signal });
    const bytes = await response.arrayBuffer();
    const header = response.headers.get("X-Sound-Frames");
    return {
      bytes,
      frames: format === "pcm" ? bytes.byteLength / 4 : (/^\d+$/.test(header ?? "") ? Number(header) : NaN),
    };
  },
  sendTelemetry: (report) => ask("/api/speaker/telemetry", {
    method: "POST", body: JSON.stringify(report), keepalive: true, signal: AbortSignal.timeout(5000),
  }),
  sendPace: (report) => ask("/api/speaker/pace", {
    method: "POST", body: JSON.stringify(report), signal: AbortSignal.timeout(5000),
  }),
  onState: (state) => {
    speaking.state = state;
    speaking.draw();
  },
  // The buttons of the lock screen: the player's, but for stop.
  onMediaAction: (action) => action === "stop" ? stopSpeaker() : act(`player/${action}`),
});

// The front of the room at the top, the listener's back at the bottom.
const placeName = (place) => ({
  frontLeft: t("Front left"), center: t("Center"), frontRight: t("Front right"),
  front: t("Front"), stereo: t("Stereo"), subwoofer: t("Subwoofer"),
  rearLeft: t("Rear left"), rear: t("Rear"), rearRight: t("Rear right"),
}[place]);
const ROOM = ["frontLeft", "center", "frontRight", "front", "stereo", "subwoofer", "rearLeft", "rear", "rearRight"];

const joinSpeakers = async () => {
  const formats = await decoder.supported();
  return speaking.wanted && act("speaker", { on: true, ...speaking.saved, formats });
};
async function startSpeaker() {
  speaking.wanted = true;
  speaking.invited = false;
  drawSpeakerButton();
  speaking.draw();
  try {
    // Before anything is waited for: a browser starts sound only from a tap.
    const started = speaker.start();
    void decoder.supported();
    await started;
  } catch {
    if (!speaking.wanted) return; // stopped meanwhile
    stopSpeaker();
    toast(t("This browser can't play the sound"));
    return;
  }
  if (speaking.wanted && !await joinSpeakers()) stopSpeaker();
}
function stopSpeaker(tell = true) {
  if (!speaking.wanted) return;
  speaking.wanted = false;
  speaking.event = null;
  speaker.stop();
  if (tell) act("speaker", { on: false });
  drawSpeakerButton();
  speaking.draw();
}
// Switched on at the player. A browser lets a page start the sound by itself
// only once it has been tapped, some only from the tap.
function onSpeakerAsk() {
  if (speaking.wanted) return;
  const invite = () => {
    speaking.invited = true;
    speakerSheet();
    act("speaker", { waiting: true });
  };
  if (!navigator.userActivation?.hasBeenActive) {
    invite();
    return;
  }
  startSpeaker();
  setTimeout(() => {
    if (!speaking.wanted || speaker.context?.state === "running") return;
    stopSpeaker();
    invite();
  }, 1500);
}
let speakerEdits = Promise.resolve();
let pendingSpeakerEdits = 0;
let speakerEditSettle = null;

function saveSpeakerSettings() {
  try { localStorage.setItem(SPEAKER_STORE, JSON.stringify(speaking.saved)); } catch { /* for this time only */ }
}

function takeSpeakerSettings() {
  // The calibration tries corrections out: they aren't this device's until it's over.
  if (!speaking.wanted || !speaking.event?.on || speaking.event.calibrating) return;
  const { place, offsetMs, volume = 100 } = speaking.event;
  if (place === speaking.saved.place && offsetMs === speaking.saved.offsetMs && volume === speaking.saved.volume) return;
  Object.assign(speaking.saved, { place, offsetMs, volume });
  saveSpeakerSettings();
}

function onSpeaker(event) {
  if (!speaking.wanted) return;
  if (!event.on) {
    stopSpeaker(false);
    toast(t("This device is no longer a speaker"));
    return;
  }
  const wasTooQuiet = !!speaking.event?.tooQuiet;
  speaking.event = event;
  if (!pendingSpeakerEdits && speakerEditSettle === null) takeSpeakerSettings();
  speaker.update(event);
  speaking.draw();
  if (wasTooQuiet === !!event.tooQuiet) return;
  drawSpeakerButton();
  // Only a hand on this device can help, so ask here and not just at the player.
  // An open sheet hides the toasts and tells it by itself.
  if (sheet.open) return;
  if (event.tooQuiet) speakerSheet();
  else toast(t("Loud enough now"));
}
function setSpeaker(change) {
  Object.assign(speaking.saved, change);
  saveSpeakerSettings();
  if (speaking.wanted) {
    ++pendingSpeakerEdits;
    clearTimeout(speakerEditSettle);
    speakerEditSettle = null;
    const answered = () => {
      if (--pendingSpeakerEdits) return;
      // The last event leaves the server before the POST reply but travels
      // separately. Give it a moment to catch up before showing the result.
      speakerEditSettle = setTimeout(() => {
        speakerEditSettle = null;
        takeSpeakerSettings();
        speaking.draw();
      }, 150);
    };
    // Preserve the order of edits even when HTTP would use separate sockets.
    speakerEdits = speakerEdits.then(() => speaking.wanted && act("speaker", change)).then(answered, answered);
  }
  speaking.draw();
}

function drawSpeakerButton() {
  parts.speaker.hidden = !player.state.speakers;
  if (player.state.speakers) void decoder.supported();
  parts.speaker.classList.toggle("on", speaking.wanted);
  parts.speaker.classList.toggle("asks", !!speaking.event?.tooQuiet);
  parts.speaker.setAttribute("aria-pressed", String(speaking.wanted));
}

function speakerSheet() {
  asked += 1;
  const toggle = el("button.button", { type: "button", onclick: () => speaking.wanted ? stopSpeaker() : startSpeaker() });
  const status = el("p.sheet-note", { role: "status" });
  let toldQuiet = false;
  const quietText = el("p");
  const recheck = el("button.button", { type: "button", onclick: async () => {
    recheck.disabled = true;
    await act("speaker/calibrate");
    speaking.draw();
  } }, t("Check again"));
  const quiet = el(".too-quiet", { role: "status" }, quietText, recheck);
  const test = el("button.quiet-button", { type: "button", onclick: () => speaker.playTest() }, icon("music_note"), t("Play a test sound"));
  const places = ROOM.map((place) => el("button.place", {
    type: "button", onclick: () => setSpeaker({ place }),
  }, placeName(place)));
  const offset = slider(t("Correction"), (value) => { shown.textContent = signed(value); }, (value) => setSpeaker({ offsetMs: value }));
  const shown = el("output");
  const signed = (value) => t("%1 ms", (value > 0 ? "+" : "") + Math.round(value));
  offset.min = -OFFSET_MAX;
  offset.max = OFFSET_MAX;
  const nudge = (name, label, by) => iconButton(name, label, () =>
    setSpeaker({ offsetMs: Math.max(-OFFSET_MAX, Math.min(OFFSET_MAX, speaking.saved.offsetMs + by)) }));
  speaking.draw = () => {
    if (!sheet.contains(toggle)) return;
    test.hidden = !speaking.wanted;
    test.disabled = !!speaking.event?.calibrating;
    toggle.textContent = speaking.wanted ? t("Stop") : t("Play on this device");
    status.textContent = !speaking.wanted
      ? speaking.invited ? t("The player asks this device to play the music too. The browser needs a tap for that.")
        : t("The music plays here too, together with the player. Keep this page open.")
      : { playing: t("Playing together with the player"), silent: t("Nothing is playing") }[speaking.state.status] || t("Getting in step…");
    const { tooQuiet = false, calibrating = false } = speaking.event || {};
    toldQuiet = speaking.wanted && (toldQuiet || tooQuiet);
    quiet.hidden = !toldQuiet;
    recheck.hidden = !tooQuiet;
    quietText.textContent = !tooQuiet ? t("Loud enough now") : calibrating
      ? t("Checking… The speakers play all at once.")
      : t("This device is too quiet next to the others. Turn up its own volume and check again.");
    recheck.disabled = calibrating;
    places.forEach((button, i) => {
      const chosen = ROOM[i] === speaking.saved.place;
      button.classList.toggle("selected", chosen);
      button.setAttribute("aria-pressed", String(chosen));
    });
    if (!offset.held()) {
      offset.show(speaking.saved.offsetMs);
      shown.textContent = signed(speaking.saved.offsetMs);
    }
  };
  openSheet(
    el("h2.sheet-title", {}, t("This device as a speaker")),
    quiet,
    status,
    el(".sheet-body", {}, toggle, test),
    el("h3.sheet-label", {}, t("Place in the room")),
    el(".room", {}, ...places),
    el("h3.sheet-label", {}, t("Correction"), shown),
    el(".offset", {}, nudge("remove", t("Earlier"), -5), offset, nudge("add", t("Later"), 5)),
    el("p.sheet-note", {}, t("If this speaker is heard late, move towards the minus until the echo is gone. Bluetooth speakers need it.")));
  speaking.draw();
}

// --- what the app tells
let stream = null;
let failures = 0;
let hosts = [];
let retry = 0;
let over = false;

function onEvent(name, data) {
  if (name === "player") {
    player.state = data;
    player.at = performance.now();
    speaker.setMediaTitle(data.track ? [data.track.title, names(data.track.artists)].filter(Boolean).join(" — ") : "");
    drawPlayer();
  } else if (name === "queue") {
    queue.update(data);
  } else if (name === "speaker") {
    onSpeaker(data);
  } else if (name === "speaker-ask") {
    onSpeakerAsk();
  } else if (name === "kicked") {
    if (data.reason === "blocked") blocked();
    else disconnected();
  }
}

async function listen(manual = false) {
  clearTimeout(retry);
  stream?.abort();
  if (over) return;
  const abort = stream = new AbortController();
  let silence = 0;
  const heard = () => {
    clearTimeout(silence);
    silence = setTimeout(() => abort.abort(), SILENCE_MS);
  };
  heard();
  try {
    const query = `animal=${encodeURIComponent(animal)}${manual ? "&manual=1" : ""}`;
    const response = await ask(`/api/events?${query}`, { signal: abort.signal });
    online();
    const reader = response.body.pipeThrough(new TextDecoderStream()).getReader();
    let buffer = "";
    for (;;) {
      const { value, done } = await reader.read();
      if (done) break;
      heard();
      buffer += value;
      for (let end; (end = buffer.indexOf("\n\n")) >= 0; buffer = buffer.slice(end + 2)) {
        let name = "message";
        let data = "";
        for (const line of buffer.slice(0, end).split("\n")) {
          if (line.startsWith("event:")) name = line.slice(6).trim();
          else if (line.startsWith("data:")) data += line.slice(5).trim();
        }
        if (data) onEvent(name, JSON.parse(data));
      }
    }
  } catch { /* lost, as below */ }
  clearTimeout(silence);
  // Another one took its place already.
  if (stream !== abort || over) return;
  failures += 1;
  if (failures === 1) speaker.telemetry.event("connection-lost");
  if (failures > 1) offline();
  if (failures > 1) findElsewhere();
  retry = setTimeout(() => listen(false), RETRY_MS[Math.min(failures, RETRY_MS.length) - 1]);
}

function online() {
  const was = failures;
  failures = 0;
  if (was) speaker.telemetry.event("connected");
  $("offline").hidden = true;
  if (was) queue.reload();
  // Leaving goes with the connection; the sound here goes on meanwhile.
  if (speaking.wanted) joinSpeakers().then((joined) => { if (!joined) onSpeaker({ on: false }); });
  get("/api/hello").then((hello) => {
    hosts = hello.hosts || [];
    if (Array.isArray(hello.animals) && hello.animals.length) {
      animals = hello.animals;
      if (!animals.includes(animal)) {
        animal = animals[Math.floor(Math.random() * animals.length)];
        try { localStorage.setItem(ANIMAL_STORE, animal); } catch { /* ignore */ }
        drawAnimalButton();
      }
    }
  }, () => {});
}
function offline() {
  $("offline").textContent = t("No connection to CloudMus. Looking for it… If it doesn't come back, check that this device is on the same network and scan the code again.");
  $("offline").hidden = false;
}

// The device may have changed networks, or this one may have: it has an
// address in each, and any that answers will do.
let probing = false;
async function findElsewhere() {
  const others = hosts.filter((host) => host !== location.host);
  if (probing || !others.length) return;
  probing = true;
  try {
    const host = await Promise.any(others.map(async (candidate) => {
      const response = await fetch(`http://${candidate}/api/hello`, {
        headers: { Authorization: `Bearer ${key}`, "X-CloudMus-Client": clientId },
        signal: AbortSignal.timeout(PROBE_MS),
      });
      if (!response.ok) throw new Refused(response.status);
      return candidate;
    }));
    if (failures) location.replace(`http://${host}/#${key}`);
  } catch { /* none: the one here is tried on */ }
  probing = false;
}

// A phone stops a page that's out of sight, and what it was told.
// As a speaker it's kept running, and a new connection would only break the sound.
document.addEventListener("visibilitychange", () => { if (!document.hidden && speaking.state.status !== "playing") listen(false); });
addEventListener("online", () => listen(false));
// Another link opened in this tab.
addEventListener("hashchange", () => { if (location.hash.slice(1) !== key) location.reload(); });

function expired() {
  over = true;
  stream?.abort();
  clearTimeout(retry);
  try { localStorage.removeItem(KEY_STORE); } catch { /* none there */ }
  notice(t("This link doesn't work any more"), t("Scan the code in CloudMus again: Settings, Remote and speakers."));
}
function disconnected() {
  over = true;
  stream?.abort();
  clearTimeout(retry);
  notice(t("You were disconnected"), t("The owner disconnected this device."),
    el("button.button", {
      type: "button",
      onclick: () => {
        over = false;
        failures = 0;
        $("notice").hidden = true;
        $("app").hidden = false;
        listen(true);
      },
    }, t("Reconnect")));
}
function blocked() {
  over = true;
  stream?.abort();
  clearTimeout(retry);
  notice(t("Access blocked"), t("The owner blocked this device from controlling CloudMus."));
}
function notice(title, text, extra) {
  stopSpeaker(false);
  $("app").hidden = true;
  sheet.close();
  viewer.box.close();
  viewer.shown = null;
  $("notice").replaceChildren(el("img", { src: "/icons/logo.svg", alt: "" }), el("h1", {}, title), el("p", {}, text),
    ...(extra ? [extra] : []));
  $("notice").hidden = false;
}

async function start() {
  try {
    const answer = await (await fetch("/api/texts")).json();
    texts = answer.texts;
    language = answer.language;
  } catch { /* in English then */ }
  document.documentElement.lang = language;
  for (const node of document.querySelectorAll("[data-icon]")) setIcon(node, node.dataset.icon);
  $("search").placeholder = t("Tracks, artists, albums");
  $("search").setAttribute("aria-label", t("Search"));
  for (const [id, label] of [["back", t("Back")], ["search-clear", t("Clear")]]) {
    $(id).title = label;
    $(id).setAttribute("aria-label", label);
  }
  if (!key) {
    notice(t("Open the remote by its code"), t("Scan the code in CloudMus: Settings, Remote and speakers."));
    return;
  }
  $("to-current").append(icon("arrow_downward"));
  $("to-current").title = t("To the current track");
  $("to-current").setAttribute("aria-label", t("To the current track"));
  $("to-current").addEventListener("click", () => queue.showCurrent());
  drawAnimalButton();
  $("animal-button").addEventListener("click", animalSheet);
  buildPlayer();
  drawPlayer();
  $("app").hidden = false;
  history.scrollRestoration = "manual";
  // A reload keeps the page it was on, but not the open player or a picture.
  const state = history.state;
  if (state?.player || state?.picture) history.replaceState({ ...state, player: undefined, picture: undefined }, "");
  show(state?.page || { name: "queue" }, 0);
  setInterval(() => { if (!document.hidden) drawPosition(); }, 500);
  listen(true);
}
start();
