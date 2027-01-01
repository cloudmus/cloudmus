import assert from "node:assert/strict";
import test from "node:test";
import {SoundDecoder} from "../../resources/web/sync/decode.js";

const probeFrames = 2880;
const probeRate = 48000;

function makeProbeBuffer({
    length = probeFrames,
    sampleRate = probeRate,
    channels = 2,
    shiftLeft = 0,
    shiftRight = 0,
    swap = false,
    noise = 0,
} = {}) {
    const data = Array.from({length: channels}, () => new Float32Array(length));
    const specs = [
        {channel: swap ? 1 : 0, start: 960 + shiftLeft, freq: 1500},
        {channel: swap ? 0 : 1, start: 1920 + shiftRight, freq: 2500},
    ];
    for (const {channel, start, freq} of specs) {
        if (channel >= channels) continue;
        for (let i = 0; i < 200; ++i) {
            const at = start + i;
            if (at < 0 || at >= length) continue;
            const window = 0.5 * (1 - Math.cos(2 * Math.PI * i / 199));
            data[channel][at] = 0.6 * window * Math.sin(2 * Math.PI * freq * i / probeRate);
        }
    }
    if (noise > 0) {
        let seed = 1;
        for (let c = 0; c < channels; ++c) {
            for (let i = 0; i < length; ++i) {
                seed = (seed * 1103515245 + 12345) & 0x7fffffff;
                data[c][i] += ((seed / 0x7fffffff) * 2 - 1) * noise;
            }
        }
    }
    return {
        length,
        sampleRate,
        numberOfChannels: channels,
        getChannelData: index => data[index],
    };
}

function magic(bytes) {
    return String.fromCharCode(...new Uint8Array(bytes, 0, 4));
}

test("support check accepts exact probe files, creates one context lazily and caches the result", async () => {
    const created = [];
    const seen = [];
    class FakeOfflineAudioContext {
        constructor(channels, length, rate) {
            created.push([channels, length, rate]);
        }
        decodeAudioData(bytes) {
            seen.push(magic(bytes));
            return Promise.resolve(makeProbeBuffer({noise: magic(bytes) === "OggS" ? 0.004 : 0}));
        }
    }
    const decoder = new SoundDecoder(FakeOfflineAudioContext);
    assert.equal(created.length, 0);
    const first = await decoder.supported();
    const second = await decoder.supported();
    assert.deepEqual(first, ["opus", "flac"]);
    assert.deepEqual(second, ["opus", "flac"]);
    assert.deepEqual(created, [[2, 1, 48000]]);
    assert.deepEqual(seen, ["OggS", "fLaC"]);
});

test("support check rejects a burst shifted by one frame or swapped channels", async () => {
    for (const opts of [{shiftLeft: 1}, {shiftLeft: -1}, {shiftRight: 1}, {shiftRight: -1}, {swap: true}]) {
        class ShiftedContext {
            decodeAudioData() { return Promise.resolve(makeProbeBuffer(opts)); }
        }
        const decoder = new SoundDecoder(ShiftedContext);
        assert.deepEqual(await decoder.supported(), [], JSON.stringify(opts));
    }
});

test("support check rejects wrong length, sample rate or channel count", async () => {
    for (const opts of [{length: 2879}, {length: 2881}, {length: 3192}, {sampleRate: 44100}, {channels: 1}]) {
        class WrongShapeContext {
            decodeAudioData() { return Promise.resolve(makeProbeBuffer(opts)); }
        }
        const decoder = new SoundDecoder(WrongShapeContext);
        assert.deepEqual(await decoder.supported(), [], JSON.stringify(opts));
    }
});

test("support check handles rejection, synchronous throw, partial support and missing OfflineAudioContext", async () => {
    assert.deepEqual(await new SoundDecoder(null).supported(), []);

    class RejectingContext {
        decodeAudioData() { return Promise.reject(new Error("unsupported")); }
    }
    assert.deepEqual(await new SoundDecoder(RejectingContext).supported(), []);

    class ThrowingContext {
        decodeAudioData() { throw new Error("boom"); }
    }
    assert.deepEqual(await new SoundDecoder(ThrowingContext).supported(), []);

    class FlacOnlyContext {
        decodeAudioData(bytes) {
            if (magic(bytes) === "fLaC") return Promise.resolve(makeProbeBuffer());
            return Promise.reject(new Error("no opus"));
        }
    }
    assert.deepEqual(await new SoundDecoder(FlacOnlyContext).supported(), ["flac"]);
});

test("support check times out after 3 s when decodeAudioData never answers", async t => {
    t.mock.timers.enable({apis: ["setTimeout"]});
    class HangingContext {
        decodeAudioData() { return new Promise(() => {}); }
    }
    const decoder = new SoundDecoder(HangingContext);
    let settled = false;
    const pending = decoder.supported().then(result => {
        settled = true;
        return result;
    });
    t.mock.timers.tick(2999);
    await Promise.resolve();
    assert.equal(settled, false);
    t.mock.timers.tick(1);
    assert.deepEqual(await pending, []);
});

test("callback-only decoder (older Safari) works and dual callback+promise calls decodeAudioData once", async () => {
    let calls = 0;
    class CallbackOnlyContext {
        decodeAudioData(bytes, ok, fail) {
            ++calls;
            queueMicrotask(() => {
                if (magic(bytes) === "OggS") ok(makeProbeBuffer());
                else fail(undefined);
            });
        }
    }
    const decoder = new SoundDecoder(CallbackOnlyContext);
    assert.deepEqual(await decoder.supported(), ["opus"]);
    assert.equal(calls, 2);

    let dualCalls = 0;
    class DualContext {
        decodeAudioData(bytes, ok, fail) {
            ++dualCalls;
            if (magic(bytes) === "fLaC") {
                const buffer = makeProbeBuffer();
                queueMicrotask(() => ok(buffer));
                return Promise.resolve(buffer);
            }
            queueMicrotask(() => fail(new Error("no opus")));
            return Promise.reject(new Error("no opus"));
        }
    }
    assert.deepEqual(await new SoundDecoder(DualContext).supported(), ["flac"]);
    assert.equal(dualCalls, 2);
});
