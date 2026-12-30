import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import test from "node:test";
import { runInNewContext } from "node:vm";

const app = readFileSync(new URL("../../resources/web/app.js", import.meta.url), "utf8");
const handlers = app.slice(app.indexOf("let speakerEdits ="), app.indexOf("function drawSpeakerButton()"));
const join = app.slice(app.indexOf("const joinSpeakers ="), app.indexOf("async function startSpeaker()"));
const flush = () => new Promise(setImmediate);

function setup() {
    const requests = [];
    const displayed = [];
    const heard = [];
    const asked = [];
    let persisted;
    let timer;
    const speaking = {
        wanted: true,
        saved: { place: "stereo", offsetMs: 0 },
        draw() { displayed.push({ ...this.saved }); },
    };
    const { onSpeaker, setSpeaker, joinSpeakers } = runInNewContext(join + handlers + "\n({ onSpeaker, setSpeaker, joinSpeakers });", {
        speaking,
        SPEAKER_STORE: "speaker-settings-test",
        decoder: { supported: async () => ["opus", "flac"] },
        t: (text) => text,
        toast: (text) => asked.push(text),
        sheet: { open: false },
        speakerSheet: () => asked.push("sheet"),
        drawSpeakerButton() {},
        speaker: { update(event) { heard.push(event); } },
        localStorage: { setItem(key, value) { persisted = JSON.parse(value); } },
        act: (path, change) => new Promise((resolve) => requests.push({ path, change, answer: resolve })),
        setTimeout(callback, ms) {
            assert.equal(ms, 150);
            timer = callback;
            return callback;
        },
        clearTimeout(callback) { if (callback === timer) timer = null; },
    });
    return {
        speaking, requests, displayed, heard, asked, onSpeaker, setSpeaker, joinSpeakers,
        event: (place, offsetMs, volume) => onSpeaker({ on: true, place, offsetMs, volume }),
        stored: () => persisted,
        settle() {
            assert.ok(timer);
            const callback = timer;
            timer = null;
            callback();
        },
    };
}

test("holds the control at A when B arrives late after a quick A–B–A edit", async () => {
    const page = setup();
    page.event("stereo", 0);
    page.setSpeaker({ place: "rear" });
    page.setSpeaker({ place: "stereo" });
    await flush();
    assert.equal(page.requests.length, 1);
    assert.equal(page.requests[0].change.place, "rear");
    page.requests[0].answer(true);
    await flush();
    assert.equal(page.requests[1].change.place, "stereo");
    page.requests[1].answer(true);
    await flush();

    page.event("rear", 0);
    assert.equal(page.displayed.at(-1).place, "stereo");
    assert.equal(page.stored().place, "stereo");
    assert.equal(page.heard.at(-1).place, "rear");
    page.event("stereo", 0);
    page.settle();
    assert.equal(page.displayed.at(-1).place, "stereo");
});

test("takes over the newest owner's settings when the pending edit is answered", async () => {
    const page = setup();
    page.event("stereo", 0);
    page.setSpeaker({ offsetMs: -100 });
    await flush();
    page.event("front", -120);
    assert.deepEqual(page.displayed.at(-1), { place: "stereo", offsetMs: -100, volume: 100 });
    page.requests[0].answer(false);
    await flush();
    page.settle();
    assert.deepEqual(page.displayed.at(-1), { place: "front", offsetMs: -120, volume: 100 });
    assert.deepEqual(page.stored(), { place: "front", offsetMs: -120, volume: 100 });
    page.event("rear", -140);
    assert.deepEqual(page.stored(), { place: "rear", offsetMs: -140, volume: 100 });
});


test("remembers the owner's latest volume and sends it on rejoin", async () => {
    const page = setup();
    page.event("stereo", 0);
    assert.equal(page.stored().volume, 100);
    for (const level of [65, 0, 38])
        page.event("rear", -17, level);
    assert.deepEqual(page.stored(), { place: "rear", offsetMs: -17, volume: 38 });
    const joined = page.joinSpeakers();
    await flush();
    assert.deepEqual({ ...page.requests[0].change }, { on: true, place: "rear", offsetMs: -17, volume: 38, formats: ["opus", "flac"] });
    page.requests[0].answer(true);
    await joined;
});

test("asks once to turn the device up, and tells when it's enough", () => {
    const page = setup();
    const event = (tooQuiet) => page.onSpeaker({ on: true, place: "stereo", offsetMs: 0, volume: 100, tooQuiet });
    event(false);
    assert.deepEqual(page.asked, []);
    event(true);
    event(true);
    assert.deepEqual(page.asked, ["sheet"]);
    event(false);
    assert.deepEqual(page.asked, ["sheet", "Loud enough now"]);
});

test("doesn't remember what a calibration tries out, only what it ends with", () => {
    const page = setup();
    const event = (offsetMs, calibrating) => page.onSpeaker({ on: true, place: "stereo", offsetMs, volume: 100, calibrating });
    event(-40, false);
    event(-740, true);
    assert.equal(page.stored().offsetMs, -40);
    assert.equal(page.heard.at(-1).offsetMs, -740);
    event(-735, false);
    assert.equal(page.stored().offsetMs, -735);
});

test("app getSound builds format and report params and reads X-Sound-Frames", async () => {
    const start = app.indexOf("getSound: async");
    const end = app.indexOf("onState:", start);
    const snippet = `({ ${app.slice(start, end)} })`;
    const urls = [];
    const { getSound } = runInNewContext(snippet, {
        URLSearchParams,
        ask: async (url) => {
            urls.push(url);
            const isPcm = url.includes("format=pcm");
            return {
                headers: { get: (name) => (name === "X-Sound-Frames" && !isPcm ? "48000" : null) },
                arrayBuffer: async () => new ArrayBuffer(isPcm ? 400 : 1234),
            };
        },
    });
    const opus = await getSound({
        stream: "abc", format: "opus", from: 96000,
        report: { took: 42, got: 48000, size: 16000, buffer: 5100, misses: 0 },
    });
    assert.equal(urls[0], "/api/sound/abc?format=opus&from=96000&took=42&got=48000&size=16000&buffer=5100&misses=0");
    assert.equal(opus.bytes.byteLength, 1234);
    assert.equal(opus.frames, 48000);

    const raw = await getSound({
        stream: "abc", format: "pcm", from: 100, frames: 100,
        report: { buffer: 0, misses: 1 },
    });
    assert.equal(urls[1], "/api/sound/abc?format=pcm&from=100&frames=100&buffer=0&misses=1");
    assert.equal(raw.bytes.byteLength, 400);
    assert.equal(raw.frames, 100);
});
