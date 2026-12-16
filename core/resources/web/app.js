// The web remote's page (docs/web-remote.md). No framework and no build step:
// the app embeds these files as they are.

const ROW = 64;
const CHUNK = 100;
// Rows drawn past the edges of the screen.
const OVERSCAN = 8;
const RETRY_MS = [500, 1000, 2000, 4000];
// The server says something at least every 15 s.
const SILENCE_MS = 40000;
const PROBE_MS = 4000;
const KEY_STORE = "cloudmus-key";
const CLIENT_STORE = "cloudmus-client-id";
const ANIMAL_STORE = "cloudmus-animal";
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

function toast(text) {
  const node = el("p", {}, text);
  $("toasts").replaceChildren(node);
  setTimeout(() => node.remove(), 3200);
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
const COVERS_KEPT = 300;
function coverUrl(handle, large) {
  const name = handle + (large ? "/large" : "");
  let url = covers.get(name);
  covers.delete(name);
  if (!url) {
    url = ask(`/api/cover/${handle}${large ? "?size=large" : ""}`)
      .then((response) => response.blob()).then((blob) => URL.createObjectURL(blob));
    url.catch(() => covers.delete(name));
  }
  covers.set(name, url);
  if (covers.size > COVERS_KEPT) {
    const [oldest, old] = covers.entries().next().value;
    covers.delete(oldest);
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
function picture(handle, large, node) {
  if (!handle) return;
  coverUrl(handle, large).then((src) => {
    node.append(el("img", { src, alt: "", draggable: false }));
  }, () => {});
}
// Fetched once it comes near the screen: lists hold many.
const nearScreen = new IntersectionObserver((entries) => {
  for (const { isIntersecting, target } of entries) {
    if (!isIntersecting) continue;
    nearScreen.unobserve(target);
    picture(target.dataset.cover, target.dataset.large === "1", target);
  }
}, { rootMargin: "200px" });
function cover(handle, seed, { symbol = "music_note", large = false, round = false } = {}) {
  const node = el(`.cover${round ? ".round" : ""}`, { "aria-hidden": "true" }, icon(symbol));
  node.style.setProperty("--aura", aura(seed));
  if (handle) {
    node.dataset.cover = handle;
    node.dataset.large = large ? "1" : "";
    nearScreen.observe(node);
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
addEventListener("popstate", (event) => {
  closePlayer();
  show(event.state?.page || { name: "queue" }, event.state?.scroll || 0);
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

function fail(error, retry) {
  if (error.name === "AbortError" || error.status === 401 || error.status === 403) return;
  const gone = error.status === 410;
  view.replaceChildren(el(".empty", {}, icon(gone ? "history" : "cloud_off"),
    el("b", {}, gone ? t("This page is out of date") : t("Couldn't load this")),
    el("p", {}, gone ? t("CloudMus was restarted since. Find it again by searching.") : t("The music service didn't answer.")),
    !gone && el("button.button", { type: "button", onclick: retry }, t("Try again"))));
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
    loaded.set(path, data);
    if (loaded.size > 30) loaded.delete(loaded.keys().next().value);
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
    const follow = () => {
      if (this.drag !== drag) return;
      const edge = 90;
      const bottom = innerHeight - playerHeight();
      if (drag.pointer < edge + 60) scrollBy(0, (drag.pointer - edge - 60) / 6);
      else if (drag.pointer > bottom - edge) scrollBy(0, (drag.pointer - bottom + edge) / 6);
      const end = (this.total - 1) * ROW;
      drag.y = Math.min(end, Math.max(0, drag.pointer + scrollY - this.box.offsetTop - drag.grab));
      drag.to = Math.round(drag.y / ROW);
      this.draw();
      requestAnimationFrame(follow);
    };
    grip.addEventListener("pointermove", (move) => { drag.pointer = move.clientY; });
    grip.addEventListener("pointerup", () => this.endDrag(true), { once: true });
    grip.addEventListener("pointercancel", () => this.endDrag(false), { once: true });
    requestAnimationFrame(follow);
  },
  endDrag(drop) {
    const drag = this.drag;
    if (!drag) return;
    this.drag = null;
    drag.node.classList.remove("dragged");
    this.box?.classList.remove("dragging");
    if (drop && drag.to !== drag.from) this.move(drag.from, drag.to);
    else this.place();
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
    if (page.name !== "queue" || !this.box || this.current < 0 || this.drag) {
      button.hidden = true;
      return;
    }
    const y = this.offset(this.current) - scrollY;
    button.hidden = y > 0 && y < innerHeight - playerHeight() - ROW / 2;
  },
  showCurrent() {
    scrollTo({ top: this.offset(this.current) - innerHeight / 3, behavior: "smooth" });
  },
};
addEventListener("scroll", () => queue.draw(), { passive: true });
addEventListener("resize", () => queue.draw());

function showQueue(scroll) {
  queue.count = el("span");
  queue.box = el("div", { id: "queue" });
  queue.empty = el(".empty", { hidden: true }, icon("playlist_play"), el("b", {}, t("The queue is empty")),
    el("p", {}, t("Find a track above and add it to the queue.")));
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
function trackRow(track, { label, onopen }, ...buttons) {
  return el(".row", {},
    el("button.open", { type: "button", "aria-label": `${label}, ${names(track.artists)}`, onclick: onopen },
      trackCover(track),
      el(".names", {}, el("b", {}, track.title), el("small", {}, names(track.artists))),
      el("time", {}, time(track.durationMs))),
    ...buttons);
}
// A track that isn't in the queue (yet): a tap adds it.
function foundRow(track) {
  return trackRow(track, { label: t("Add %1 to the queue", track.title), onopen: () => add(track, "end") },
    iconButton("playlist_add", t("Add to the queue"), () => add(track, "end")),
    iconButton("more_vert", t("More"), () => trackSheet(track)));
}
async function add(track, where) {
  if (await act("queue/add", { track: track.id, where }))
    toast(where === "next" ? t("Plays next: %1", track.title) : t("Added to the queue: %1", track.title));
}

function trackSheet(track, queued) {
  const sheet = $("sheet");
  const action = (symbol, text, run, cls = "") => el(`button.action${cls}`, {
    type: "button", onclick: () => { sheet.close(); run(); },
  }, icon(symbol), text);
  const actions = [];
  if (!queued) {
    actions.push(action("playlist_play", t("Play next"), () => add(track, "next")),
      action("playlist_add", t("Add to the queue"), () => add(track, "end")));
  } else {
    const { entry, index } = queued;
    const next = queue.entry(queue.current + 1);
    if (queue.editable && !entry.fixed) {
      if (queue.current >= 0 && index !== queue.current + 1)
        actions.push(action("playlist_play", t("Play next"),
          () => act("queue/move", { uid: entry.uid, before: next ? next.uid : 0 })));
      actions.push(action("delete", t("Remove from the queue"), () => act("queue/remove", { uid: entry.uid }), ".danger"));
    }
  }
  for (const artist of track.artists || []) {
    if (artist.id) actions.push(action("person", artist.name, () => openPage("artist", artist.id)));
  }
  if (track.album?.id) actions.push(action("album", track.album.title, () => openPage("album", track.album.id)));
  sheet.replaceChildren(
    el(".row", {}, trackCover(track), el(".names", {}, el("b", {}, track.title), el("small", {}, names(track.artists)))),
    ...(actions.length ? actions : [el("p.hint", {}, track.source)]));
  sheet.showModal();
  sheet.focus(); // rather than the first action, which would look chosen
}
$("sheet").addEventListener("click", (event) => { if (event.target === $("sheet")) $("sheet").close(); });

function drawAnimalButton() {
  const button = $("animal-button");
  button.textContent = animal;
  const label = t("Your icon");
  button.title = label;
  button.setAttribute("aria-label", label);
}

function animalSheet() {
  const sheet = $("sheet");
  const choices = animals.map((emoji) => el(`button.animal-choice${emoji === animal ? ".selected" : ""}`, {
    type: "button",
    "aria-pressed": String(emoji === animal),
    onclick: () => {
      animal = emoji;
      try { localStorage.setItem(ANIMAL_STORE, animal); } catch { /* ignore */ }
      drawAnimalButton();
      sheet.close();
      act("guest", { animal });
    },
  }, emoji));
  sheet.replaceChildren(
    el("h2.sheet-title", {}, t("Choose your animal")),
    el(".animal-grid", {}, ...choices));
  sheet.showModal();
  sheet.focus();
}

function openPage(name, id) {
  // In place of the open player: Back goes to what was under it.
  const over = playerBox.classList.contains("open");
  closePlayer();
  open({ name, id }, over);
}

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

const artistTile = (artist) => el("button.tile.artist", { type: "button", onclick: () => openPage("artist", artist.id) },
  cover(artist.cover, artist.name, { symbol: "person", round: true }), el("b", {}, artist.name));
const albumTile = (album, about) => el("button.tile", { type: "button", onclick: () => openPage("album", album.id) },
  cover(album.cover, album.title, { symbol: "album" }), el("b", {}, album.title), el("small", {}, about));
const shelf = (title, tiles) => tiles.length ? [el("h2", {}, title), el(".shelf", {}, tiles)] : [];
const albumAbout = (album) => [names(album.artists), album.year].filter(Boolean).join(" · ");

function showSearch(scroll) {
  fill(`/api/search?q=${encodeURIComponent(page.q)}`, (found) => {
    const { artists, albums, tracks, failed = [] } = found;
    const missing = failed.length ? el("p.hint", {}, t("Couldn't search in: %1", failed.join(", "))) : null;
    if (!artists.length && !albums.length && !tracks.length) {
      view.replaceChildren(el(".empty", {}, icon("search"), el("b", {}, t("Nothing found")), missing));
      return;
    }
    view.replaceChildren(...[missing,
      ...(tracks.length ? [el("h2", {}, t("Tracks")), ...tracks.slice(0, 5).map(foundRow)] : []),
      ...shelf(t("Artists"), artists.map(artistTile)),
      ...shelf(t("Albums"), albums.map((album) => albumTile(album, albumAbout(album)))),
      ...(tracks.length > 5 ? [el("h2", {}, t("More tracks")), ...tracks.slice(5).map(foundRow)] : []),
    ].filter(Boolean));
  }, scroll);
}

// --- an artist, an album
function about(text) {
  if (!text) return [];
  const node = el("p.about.short", {}, text);
  const more = el("button.more", { type: "button", hidden: true, onclick: () => { node.classList.remove("short"); more.remove(); } },
    t("Read more"));
  requestAnimationFrame(() => { more.hidden = node.scrollHeight <= node.clientHeight + 2; });
  return [node, more];
}
function showArtist(scroll) {
  fill(`/api/artist/${page.id}`, ({ artist, description, facts, albums = [], similar = [], popular = [] }) => {
    view.replaceChildren(
      el(".page-head", {}, cover(artist.cover, artist.name, { symbol: "person", round: true, large: true }),
        el("div", {}, el("h1", {}, artist.name), el("p", {}, facts || artist.source))),
      ...about(description),
      ...(popular.length ? [el("h2", {}, t("Popular tracks")), ...popular.map(foundRow)] : []),
      ...shelf(t("Albums"), albums.map((album) => albumTile(album, album.year ? String(album.year) : ""))),
      ...shelf(t("Similar artists"), similar.map(artistTile)));
  }, scroll);
}
function artistLinks(artists) {
  return (artists || []).flatMap((artist, i) => [i ? ", " : "", artist.id
    ? el("button.link", { type: "button", onclick: () => openPage("artist", artist.id) }, artist.name) : artist.name]);
}
function showAlbum(scroll) {
  fill(`/api/album/${page.id}`, ({ album, description, tracks = [], more }) => {
    view.replaceChildren(
      el(".page-head", {}, cover(album.cover, album.title, { symbol: "album", large: true }),
        el("div", {}, el("h1", {}, album.title), el("p", {}, ...artistLinks(album.artists)),
          el("p", {}, [album.year, album.source].filter(Boolean).join(" · ")))),
      ...about(description),
      el("h2", {}, t("Tracks")),
      ...tracks.map(foundRow),
      more ? el("p.hint", {}, t("Only the first tracks are shown.")) : "");
  }, scroll);
}

// --- the player
const player = { state: {}, at: 0, shown: null };
const playerBox = $("player");
let parts = {};
const wide = matchMedia("(min-width: 900px)");
const playerHeight = () => (wide.matches ? 0 : 72);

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
    glow: el(".glow"),
    art: el(".art"),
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
    more: iconButton("more_vert", t("More"), () => trackSheet(player.state.track)),
    plays: [0, 1].map(() => iconButton("play_arrow", t("Play"), toggle, ".play")),
    moves: [],
  };
  const step = (name, label, path) => {
    const button = iconButton(name, label, () => act(path));
    parts.moves.push(button);
    return button;
  };
  parts.volumeBox = el(".volume", {}, icon("volume_down"), parts.volume, icon("volume_up"));
  playerBox.setAttribute("aria-label", t("Player"));
  playerBox.replaceChildren(
    el(".line", {}, parts.line),
    el(".bar", {},
      el("button.open", { type: "button", "aria-label": t("Open the player"), onclick: openPlayer },
        parts.barCover, el(".names", {}, parts.barTitle, parts.barArtist)),
      parts.plays[0], step("skip_next", t("Next"), "player/next")),
    el(".full", {}, parts.glow,
      iconButton("expand_more", t("Close"), () => history.back(), ".fold"),
      parts.art,
      el(".title", {}, parts.title, parts.artist),
      el("div", {}, parts.seek, el(".times", {}, parts.passed, parts.length)),
      el(".controls", {}, parts.shuffle, step("skip_previous", t("Previous"), "player/previous"),
        parts.plays[1], step("skip_next", t("Next"), "player/next"), parts.repeat),
      parts.volumeBox));
}

function openPlayer() {
  if (!player.state.track) return;
  history.replaceState({ ...history.state, scroll: scrollY }, "");
  history.pushState({ ...history.state, player: true }, "");
  playerBox.classList.add("open");
  document.body.style.overflow = "hidden";
}
function closePlayer() {
  playerBox.classList.remove("open");
  document.body.style.overflow = "";
}

function drawPlayer() {
  const { track, playing = false, loading = false, durationMs = 0, shuffle, repeat, radio, volume } = player.state;
  document.title = track ? `${track.title} — ${names(track.artists)}` : "CloudMus";
  if (!track) closePlayer();
  const shown = track ? track.id : "";
  if (player.shown !== shown) {
    player.shown = shown;
    parts.barTitle.textContent = track ? track.title : t("Nothing is playing");
    parts.barArtist.textContent = track ? names(track.artists) : "";
    parts.title.textContent = parts.barTitle.textContent;
    parts.artist.replaceChildren(...(track ? artistLinks(track.artists) : []));
    parts.barCover.replaceChildren(track ? trackCover(track) : cover("", "", {}));
    parts.art.replaceChildren(track ? trackCover(track, { large: true }) : cover("", ""));
    parts.glow.replaceChildren();
    parts.glow.style.setProperty("--aura", aura(track?.album?.title || track?.title));
    if (track) picture(track.cover, false, parts.glow);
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
    drawPlayer();
  } else if (name === "queue") {
    queue.update(data);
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
  if (failures > 1) offline();
  if (failures > 1) findElsewhere();
  retry = setTimeout(() => listen(false), RETRY_MS[Math.min(failures, RETRY_MS.length) - 1]);
}

function online() {
  const was = failures;
  failures = 0;
  $("offline").hidden = true;
  if (was) queue.reload();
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
document.addEventListener("visibilitychange", () => { if (!document.hidden) listen(false); });
addEventListener("online", () => listen(false));
// Another link opened in this tab.
addEventListener("hashchange", () => { if (location.hash.slice(1) !== key) location.reload(); });

function expired() {
  over = true;
  stream?.abort();
  clearTimeout(retry);
  try { localStorage.removeItem(KEY_STORE); } catch { /* none there */ }
  notice(t("This link doesn't work any more"), t("Scan the code in CloudMus again: Settings, Web remote."));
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
  $("app").hidden = true;
  $("sheet").close();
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
    notice(t("Open the remote by its code"), t("Scan the code in CloudMus: Settings, Web remote."));
    return;
  }
  $("to-current").textContent = t("To the current track");
  $("to-current").addEventListener("click", () => queue.showCurrent());
  drawAnimalButton();
  $("animal-button").addEventListener("click", animalSheet);
  document.documentElement.style.setProperty("--player", `${playerHeight()}px`);
  wide.addEventListener("change", () => document.documentElement.style.setProperty("--player", `${playerHeight()}px`));
  buildPlayer();
  drawPlayer();
  $("app").hidden = false;
  history.scrollRestoration = "manual";
  // A reload keeps the page it was on, but not the open player.
  const state = history.state;
  if (state?.player) history.replaceState({ ...state, player: undefined }, "");
  show(state?.page || { name: "queue" }, 0);
  setInterval(() => { if (!document.hidden) drawPosition(); }, 500);
  listen(true);
}
start();
