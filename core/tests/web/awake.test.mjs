import assert from "node:assert/strict";
import test from "node:test";
import {Awake, SpeakerMedia} from "../../resources/web/sync/awake.js";

class Page extends EventTarget {
    hidden = false;
    elements = [];
    body = {append: element => this.elements.push(element)};
    defaultView = new EventTarget();
    track = {stop: () => { this.trackStopped = true; }};

    createElement(tag) {
        if (tag === "canvas") {
            return {
                getContext: () => ({fillRect() {}}),
                captureStream: () => ({
                    getVideoTracks: () => [this.track],
                    addTrack: track => { this.audioTrack = track; },
                }),
            };
        }
        return {
            tag, style: {}, paused: true, plays: 0,
            setAttribute() {},
            removeAttribute(name) { delete this[name]; },
            load() {},
            async play() { this.paused = false; ++this.plays; },
            pause() { this.paused = true; },
            remove() { this.removed = true; },
        };
    }

    show(visible) {
        this.hidden = !visible;
        this.dispatchEvent(new Event("visibilitychange"));
    }
}

test("native lock is reacquired on return and released on stop", async () => {
    const document = new Page();
    const locks = [];
    const awake = new Awake({document, wakeLock: {request: async type => {
        assert.equal(type, "screen");
        const lock = {released: false, async release() { this.released = true; }};
        locks.push(lock);
        return lock;
    }}});
    awake.start();
    await new Promise(resolve => setImmediate(resolve));
    assert.equal(locks.length, 1);
    document.show(false);
    assert.equal(locks[0].released, true);
    document.show(true);
    await new Promise(resolve => setImmediate(resolve));
    assert.equal(locks.length, 2);
    assert.deepEqual(document.elements, []);
    awake.stop();
    assert.equal(locks[1].released, true);
});

test("a late native lock result is released after stopping", async () => {
    const document = new Page();
    let finish;
    const awake = new Awake({document, wakeLock: {
        request: () => new Promise(resolve => { finish = resolve; }),
    }});
    awake.start();
    awake.stop();
    const lock = {released: false, async release() { this.released = true; }};
    finish(lock);
    await new Promise(resolve => setImmediate(resolve));
    assert.equal(lock.released, true);
});

test("HTTP canvas video restarts when shown and removes its own track on stop", t => {
    const document = new Page();
    const awake = new Awake({document, wakeLock: null});
    t.after(() => awake.stop());
    awake.start();
    const [video] = document.elements;
    assert.equal(video.playsInline, true);
    assert.equal(video.muted, true);
    assert.equal(video.style.pointerEvents, "none");
    assert.equal(video.plays, 1);
    document.show(false);
    video.pause();
    document.show(true);
    assert.equal(video.plays, 2);
    awake.stop();
    assert.equal(video.srcObject, null);
    assert.equal(video.removed, true);
    assert.equal(document.trackStopped, true);
    document.show(true);
    assert.equal(video.plays, 2);
});

test("WebKit fallback uses the supplied silent track without owning it", t => {
    const document = new Page();
    const create = document.createElement.bind(document);
    document.createElement = tag => {
        const element = create(tag);
        if (tag === "video") element.webkitSetPresentationMode = () => {};
        return element;
    };
    let stopped = false;
    const silentTrack = {stop: () => { stopped = true; }};
    const awake = new Awake({document, wakeLock: null});
    t.after(() => awake.stop());
    awake.start({getAudioTracks: () => [silentTrack]});
    assert.equal(document.elements[0].muted, false);
    assert.equal(document.audioTrack, silentTrack);
    awake.stop();
    assert.equal(stopped, false);
});

test("media controls report the actual session and the element loops a silent file", async () => {
    const document = new Page();
    document.defaultView.MediaMetadata = class {
        constructor(fields) { Object.assign(this, fields); }
    };
    const actions = new Map();
    const session = {setActionHandler: (action, handler) => actions.set(action, handler)};
    const commands = [];
    const media = new SpeakerMedia(document, {mediaSession: session}, action => commands.push(action));
    const stream = {getTracks: () => [document.track]};
    const destination = {stream};
    const zero = {offset: {value: 1}, start() {}, stop() {}, disconnect() {},
        connect(node) { assert.equal(node, destination); }};
    media.start({
        createMediaStreamDestination: () => destination,
        createConstantSource: () => zero,
    });
    assert.equal(zero.offset.value, 0);
    const file = await (await fetch(media.element.src)).arrayBuffer();
    const header = new DataView(file);
    assert.equal(media.element.loop, true);
    // Seconds: Chrome takes over 5 for media worth keeping in the background.
    assert.ok(header.getUint32(40, true) / header.getUint32(28, true) > 5);
    assert.ok(new Uint8Array(file, 44).every(sample => sample === 128));
    media.update("playing", "Track title");
    assert.equal(session.playbackState, "playing");
    assert.equal(session.metadata.title, "Track title");
    actions.get("pause")();
    actions.get("stop")();
    assert.deepEqual(commands, ["pause", "stop"]);
    media.update("silent", "Track title");
    assert.equal(session.playbackState, "paused");
    assert.equal(media.element.paused, false);
    const {element} = media;
    media.stop();
    assert.equal(element.paused, true);
    assert.equal(session.metadata, null);
    assert.equal(session.playbackState, "none");
    assert.equal(actions.get("pause"), null);
    assert.equal(document.trackStopped, true);
});
