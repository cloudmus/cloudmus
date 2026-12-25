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
    assert.deepEqual({ ...page.requests[0].change }, { on: true, place: "rear", offsetMs: -17, volume: 38 });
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
