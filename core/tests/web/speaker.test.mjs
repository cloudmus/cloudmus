import assert from "node:assert/strict";
import test from "node:test";
import {Speaker} from "../../resources/web/sync/speaker.js";
import {PcmReader} from "../../resources/web/sync/pcm.js";

class Param {
    changes = [];
    cancelScheduledValues(...args) { this.changes.push(["cancel", ...args]); }
    setValueAtTime(...args) { this.changes.push(["set", ...args]); }
    linearRampToValueAtTime(...args) { this.changes.push(["ramp", ...args]); }
    setTargetAtTime(...args) { this.changes.push(["target", ...args]); }
}

class Node {
    gain = new Param();
    frequency = new Param();
    Q = new Param();
    delayTime = new Param();
    connect(node) { return node; }
    disconnect() {}
}

function makeBuffer(length, rate) {
    const channels = [new Float32Array(length), new Float32Array(length)];
    return {length, duration: length / rate, getChannelData: i => channels[i]};
}

function sampleValue(frame) {
    return Math.round(27000 * Math.sin(frame * 0.071)) / 32768;
}

function pcm(from, frames) {
    const data = new DataView(new ArrayBuffer(frames * 4));
    for (let i = 0; i < frames; ++i) {
        const value = Math.round(27000 * Math.sin((i + from) * 0.071));
        data.setInt16(i * 4, value, true);
        data.setInt16(i * 4 + 2, -value, true);
    }
    return data.buffer;
}

const opusFormat = {name: "opus", chunk: 48000, lead: 3840};
const flacFormat = {name: "flac", chunk: 24000, lead: 0};

function encodeChunk(from, validFrames, lead, tail, byteLength = 64) {
    const bytes = new ArrayBuffer(Math.max(16, byteLength));
    const view = new DataView(bytes);
    view.setInt32(0, from, true);
    view.setInt32(4, validFrames, true);
    view.setInt32(8, lead, true);
    view.setInt32(12, tail, true);
    return bytes;
}

function makeFakeDecoder(totalFrames = Infinity, onDecode) {
    return {
        decode(bytes) {
            const view = new DataView(bytes);
            const from = view.getInt32(0, true);
            const valid = view.getInt32(4, true);
            const lead = view.getInt32(8, true);
            const tail = view.getInt32(12, true);
            const total = lead + valid + tail;
            const build = () => {
                const buffer = makeBuffer(total, 48000);
                buffer.sampleRate = 48000;
                buffer.numberOfChannels = 2;
                const left = buffer.getChannelData(0);
                const right = buffer.getChannelData(1);
                for (let i = 0; i < total; ++i) {
                    const frame = from - lead + i;
                    if (frame >= 0 && frame < totalFrames) {
                        const value = sampleValue(frame);
                        left[i] = value;
                        right[i] = -value;
                    }
                }
                return buffer;
            };
            return onDecode ? onDecode({from, valid, lead, tail, bytes, build}) : Promise.resolve(build());
        },
    };
}

function compressedHandler({totalFrames = Infinity, opusBytes = 16000, flacBytes = 50000} = {}) {
    return async ({format, from, frames}) => {
        if (format === "pcm") {
            const count = Math.max(0, Math.min(frames, totalFrames - from));
            return {bytes: pcm(from, count), frames: count};
        }
        const chunk = format === "opus" ? opusFormat.chunk : flacFormat.chunk;
        const lead = format === "opus" ? opusFormat.lead : 0;
        const tail = format === "opus" ? 960 : 0;
        assert.equal(from % chunk, 0);
        const valid = Math.max(0, Math.min(chunk, totalFrames - from));
        if (valid === 0) return {bytes: new ArrayBuffer(0), frames: 0};
        const size = format === "opus" ? opusBytes : flacBytes;
        return {bytes: encodeChunk(from, valid, lead, tail, size), frames: valid};
    };
}

function assertMatchesSignal(sources, rate, startFrame, totalFrames = Infinity) {
    const first = sources[0];
    const from = PcmReader.firstNeeded(startFrame);
    const total = sources.reduce((sum, source) => sum + source.buffer.length, 0);
    const neededFrames = Math.ceil(total * 48000 / rate) + 64;
    const reader = new PcmReader(rate);
    reader.reset(from);
    const available = Math.max(0, Math.min(neededFrames, totalFrames - from));
    reader.append(pcm(from, available));
    const continuous = makeBuffer(total, rate);
    reader.render(continuous, startFrame, 48000 / rate);

    let next = Math.round(first.when * rate);
    let index = 0;
    for (const source of sources) {
        assert.ok(Math.abs(source.when * rate - next) < 1e-8);
        next += source.buffer.length;
        for (const ch of [0, 1]) {
            const actual = source.buffer.getChannelData(ch);
            const expected = continuous.getChannelData(ch);
            for (let i = 0; i < actual.length; ++i) {
                assert.ok(Math.abs(expected[index + i] - actual[i]) < 0.00003,
                    `sample ${index + i} from ${startFrame}: ${actual[i]} vs ${expected[index + i]}`);
            }
        }
        index += source.buffer.length;
    }
}

const stereo = {left: [1, 0], right: [0, 1], delayMs: 0};
const event = {
    on: true, stream: "pcm", revision: 1, offsetMs: 0, recipe: stereo,
    anchor: {time: 1000, frame: 192000, rate: 1},
};

async function setup(t, {rate = 48000, latency = 0, outputRate = 1, timeRate = 1, document, stall = 0, decoder, sendTelemetry,
    slip = () => 0, ...options} = {}) {
    let now = 1000;
    let context;
    const requests = [];
    const reports = [];
    class AudioContext {
        constructor() { context = this; }
        sampleRate = rate;
        outputLatency = latency;
        state = "suspended";
        destination = new Node();
        sources = [];
        filters = [];
        delays = [];
        createGain() { return new Node(); }
        meters = [];
        // What the music's tap hears; the output's is the second.
        heard = 0.5;
        createAnalyser() {
            const meter = new Node();
            meter.getFloatTimeDomainData = samples => samples.fill(this.heard);
            this.meters.push(meter);
            return meter;
        }
        createChannelSplitter() { return new Node(); }
        createChannelMerger() { return new Node(); }
        createBiquadFilter() {
            const filter = new Node();
            this.filters.push(filter);
            return filter;
        }
        createDelay() {
            const delay = new Node();
            this.delays.push(delay);
            return delay;
        }
        createBuffer(channels, length, hz) {
            assert.equal(channels, 2);
            assert.equal(hz, rate);
            return makeBuffer(length, hz);
        }
        createBufferSource() {
            const source = new Node();
            source.start = when => {
                source.when = when;
                // As Firefox does: what is written into the buffer afterwards isn't heard.
                const {buffer} = source;
                const taken = [0, 1].map(channel => buffer.getChannelData(channel).slice());
                source.buffer = {...buffer, getChannelData: channel => taken[channel]};
                this.sources.push(source);
            };
            source.stop = when => { source.stopsAt = when; };
            return source;
        }
        notes = [];
        createOscillator() {
            const note = new Node();
            note.start = when => { note.when = when; this.notes.push(note); };
            note.stop = when => { note.stopsAt = when; };
            return note;
        }
        constants = [];
        createConstantSource() {
            const source = new Node();
            source.offset = {value: 1};
            source.start = () => this.constants.push(source);
            return source;
        }
        get currentTime() { return Math.max(0, now - 1000 - stall) / 1000 * outputRate + slip(now); }
        async resume() { this.state = "running"; }
        async close() { this.state = "closed"; }
    }
    const player = new Speaker({
        AudioContext, decoder, now: () => now, document, sendTelemetry, ...options,
        navigator: {userAgent: "Test", hardwareConcurrency: 4, wakeLock: {request: async () => ({release: async () => {}})}},
        onState: state => reports.push(state),
        getTime: async () => ({serverReceive: 1000 + (now - 1000) * timeRate, serverSend: 1000 + (now - 1000) * timeRate}),
        getSound: async (request, signal) => {
            requests.push({...request, signal});
            return getSound(request, signal);
        },
    });
    let getSound = async ({from, frames}) => ({bytes: pcm(from, frames), frames});
    await player.start();
    clearInterval(player.timer);
    t.after(() => player.stop());
    const tickCallbacks = new Set();
    async function run(ms, interval = 20) {
        for (let elapsed = 0; elapsed < ms; elapsed += interval) {
            now += interval;
            if (tickCallbacks.size) {
                for (const callback of [...tickCallbacks]) callback(now);
                await new Promise(resolve => setImmediate(resolve));
            }
            player.tick();
            await new Promise(resolve => setImmediate(resolve));
            for (const source of context.sources) {
                if (!source.ended && (source.stopsAt ?? source.when + source.buffer.duration) < context.currentTime) {
                    source.ended = true;
                    source.onended();
                }
            }
        }
    }
    function delay(ms, signal) {
        if (ms <= 0) return Promise.resolve();
        const until = now + ms;
        return new Promise((resolve, reject) => {
            if (signal?.aborted) return reject(new Error("Aborted"));
            const finish = () => {
                tickCallbacks.delete(check);
                signal?.removeEventListener("abort", abort);
                resolve();
            };
            const abort = () => {
                tickCallbacks.delete(check);
                reject(new Error("Aborted"));
            };
            const check = current => { if (current >= until) finish(); };
            tickCallbacks.add(check);
            signal?.addEventListener("abort", abort, {once: true});
        });
    }
    return {
        context, player, requests, reports, run, delay, now: () => now, jump: ms => { now += ms; },
        sound: handler => { getSound = handler; },
    };
}

for (const rate of [48000, 44100]) {
    test(`continuous context-rate grid at ${rate} Hz across fetch and render boundaries`, async t => {
        const {player, context, run} = await setup(t, {rate});
        player.update(event);
        await run(1000);
        const sources = context.sources;
        assert.ok(sources.length >= 5);
        const first = sources[0];
        const start = 192000 + first.when * 48000;
        const from = PcmReader.firstNeeded(start);
        const reader = new PcmReader(rate);
        reader.reset(from);
        reader.append(pcm(from, 96000));
        const total = sources.reduce((sum, source) => sum + source.buffer.length, 0);
        const continuous = makeBuffer(total, rate);
        reader.render(continuous, start, 48000 / rate);

        let next = Math.round(first.when * rate);
        let index = 0;
        for (const source of sources) {
            assert.ok(Math.abs(source.when * rate - next) < 1e-8);
            next += source.buffer.length;
            const actual = source.buffer.getChannelData(0);
            const expected = continuous.getChannelData(0);
            for (let i = 0; i < actual.length; ++i) {
                assert.ok(Math.abs(expected[index++] - actual[i]) < 0.00003);
            }
        }
        assert.equal(player.state.underruns, 0);
    });
}

test("resamples across arbitrary PCM response boundaries with no edge discontinuity", () => {
    const split = new PcmReader(44100);
    const whole = new PcmReader(44100);
    split.append(pcm(0, 137));
    split.append(pcm(137, 73));
    split.append(pcm(210, 300));
    whole.append(pcm(0, 510));
    const a = makeBuffer(350, 44100);
    const b = makeBuffer(350, 44100);
    split.render(a, 0.3, 48000 / 44100);
    whole.render(b, 0.3, 48000 / 44100);
    assert.deepEqual(a.getChannelData(0), b.getChannelData(0));
    assert.deepEqual(a.getChannelData(1), b.getChannelData(1));
});

test("same revision slews the PCM cursor without replacing scheduled sources", async t => {
    const {context, player, run} = await setup(t, {outputRate: 1.00008, timeRate: 1.00005});
    player.update(event);
    await run(2200);
    const bus = player.playing.bus;
    const last = context.sources.at(-1);
    player.update({...event, anchor: {...event.anchor, frame: event.anchor.frame + 96}});
    await run(200);
    assert.equal(player.playing.bus, bus);
    assert.equal(last.stopsAt, undefined);
    assert.ok(Math.abs(player.state.errorMs) > 0.5);
    const error = Math.abs(player.state.errorMs);
    await run(12000);
    assert.ok(Math.abs(player.state.errorMs) < error / 3);
});

test("while the microphone measures, an error is put right at once and not slewed", async t => {
    for (const calibrating of [false, true]) {
        const {player, run} = await setup(t);
        player.update({...event, calibrating});
        await run(2200);
        const bus = player.playing.bus;
        player.update({...event, calibrating, anchor: {...event.anchor, frame: event.anchor.frame + 960}});
        await run(1600);
        assert.equal(player.playing.bus === bus, !calibrating);
        assert.equal(Math.abs(player.state.errorMs) < 1, calibrating);
    }
});

test("revision, pause and interruption cancel the old schedule and realign", async t => {
    const {context, player, requests, run} = await setup(t);
    player.update(event);
    await run(1000);
    const last = context.sources.at(-1);
    player.update({...event, revision: 2, anchor: {...event.anchor, frame: 900000}});
    assert.ok(last.stopsAt > context.currentTime && last.stopsAt < context.currentTime + 0.025);
    await run(160);
    assert.ok(requests.at(-1).from > 900000);
    player.update({...event, revision: 3, anchor: undefined});
    await run(100);
    assert.equal(player.state.status, "silent");
    player.update({...event, revision: 4});
    await run(200);
    context.state = "interrupted";
    await run(20);
    assert.equal(player.state.status, "waiting");
    await run(1400);
    assert.equal(player.state.status, "playing");
});

test("negative offsets and reported latency advance the PCM cursor", async t => {
    const {context, player, requests, run} = await setup(t, {latency: 0.03});
    player.update({...event, offsetMs: -80});
    await run(1000);
    const first = context.sources[0].when;
    assert.ok(Math.abs(requests[0].from - PcmReader.firstNeeded(192000 + (first + 0.11) * 48000)) <= 970);
    const bus = player.playing.bus;
    for (const latency of [0.038, 0.03, 0.038, 0.03]) {
        context.outputLatency = latency;
        await run(100);
    }
    assert.equal(player.playing.bus, bus);
    context.outputLatency = 0.11;
    await run(3000);
    assert.notEqual(player.playing.bus, bus);
    assert.equal(player.latency, 110);
});

test("presentation timestamps ride through a two-bin latency jump without restarting", async t => {
    const {context, player, run} = await setup(t, {latency: 0.024});
    let actual = 0.032;
    context.getOutputTimestamp = () => ({
        contextTime: context.currentTime - actual,
        performanceTime: 1000 + (context.currentTime - 0.001) * 1000,
    });
    player.update(event);
    await run(1000);
    assert.ok(Math.abs(player.latency - 31) < 0.1);
    const bus = player.playing.bus;
    context.outputLatency = 0.040;
    await run(1000);
    assert.equal(player.playing.bus, bus);
    assert.ok(Math.abs(player.latency - 31) < 0.1);
    actual = 0.038;
    await run(3000);
    assert.equal(player.playing.bus, bus);
    assert.ok(Math.abs(player.latency - 37) < 0.1);
    actual = 0.052;
    await run(3000);
    assert.equal(player.playing.bus, bus);
    assert.ok(Math.abs(player.latency - 51) < 0.1);
    actual = 0.120;
    context.outputLatency = 0.120;
    await run(3000);
    assert.notEqual(player.playing.bus, bus);
    assert.ok(Math.abs(player.latency - 119) < 0.1);
});

test("a delayed request is retained and PCM starving behind is skipped", async t => {
    const {context, player, requests, run, sound} = await setup(t);
    let release;
    sound(({from}) => new Promise(resolve => { release = () => resolve({bytes: pcm(from, 50), frames: 50}); }));
    player.update(event);
    await run(700);
    assert.equal(requests.length, 1);
    assert.equal(requests[0].signal.aborted, false);
    assert.equal(context.sources.length, 0);
    release();
    sound(async ({from, frames}) => ({bytes: pcm(from, frames), frames}));
    await run(200);
    assert.ok(requests[1].from > requests[0].from + 5000);
    assert.equal(player.state.late, 1);
    assert.equal(player.state.status, "playing");
});

test("recipe changes crossfade filters and delay without rescheduling", async t => {
    const {context, player, run} = await setup(t);
    player.update(event);
    await run(1000);
    const before = player.playing.bus;
    const previous = player.recipe.output;
    player.update({...event, recipe: {left: [0.35, -0.245], right: [0.35, -0.245],
        delayMs: 15, highpassHz: 150, lowpassHz: 3000}});
    await run(20);
    assert.equal(player.playing.bus, before);
    assert.deepEqual(context.filters.map(filter => filter.type), ["highpass", "highpass", "lowpass", "lowpass"]);
    assert.equal(context.delays[0].delayTime.value, 0.015);
    assert.equal(previous.gain.changes.at(-1)[1], 0);
    assert.equal(player.recipe.output.gain.changes.at(-1)[1], 1);
});

test("a fast volume drag crossfades to the last recipe without stopping playback", async t => {
    const {player, context, run} = await setup(t);
    player.update(event);
    await run(1000);
    const bus = player.playing.bus;
    const first = context.sources.length;
    const output = player.recipe.output;
    for (const volume of [65, 52, 39, 26, 13, 0, 13, 26, 39, 52]) {
        const gain = (volume / 100) ** 3;
        player.update({...event, volume, recipe: {left: [gain, 0], right: [0, gain], delayMs: 0}});
        await run(10, 10);
        assert.equal(player.playing.bus, bus);
    }
    await run(100);
    const finalGain = 0.52 ** 3;
    assert.equal(player.recipe.key, JSON.stringify([[finalGain, 0], [0, finalGain], undefined, undefined, 0]));
    assert.equal(output.gain.changes.at(-1)[1], 0);
    assert.equal(player.recipe.output.gain.changes.at(-1)[1], 1);
    assert.ok(context.sources.length > first);
    assert.ok(context.sources.every(source => source.stopsAt === undefined));
    assert.equal(player.retired.length, 0);
});

test("stop aborts a pending PCM request, fades and closes the context", async t => {
    const {context, player, requests, run, sound} = await setup(t);
    player.update(event);
    await run(800);
    sound(() => new Promise(() => {}));
    const before = requests.length;
    await run(100);
    const source = context.sources.at(-1);
    assert.ok(requests.length > before);
    player.stop();
    assert.equal(requests.at(-1).signal.aborted, true);
    assert.ok(source.stopsAt <= context.currentTime + 0.015);
    assert.equal(player.state.status, "stopped");
    await new Promise(resolve => setTimeout(resolve, 45));
    assert.equal(context.state, "closed");
});


class Page extends EventTarget {
    hidden = false;

    show(visible) {
        this.hidden = !visible;
        this.dispatchEvent(new Event("visibilitychange"));
    }
}

test("hidden playback survives one-second timers and returns to the foreground horizon", async t => {
    const document = new Page();
    const {context, player, run, requests} = await setup(t, {document});
    player.update(event);
    await run(800);
    const bus = player.playing.bus;
    document.show(false);
    // Allow the initial burst to finish before simulating timer throttling.
    await run(100);
    await run(60000, 1000);
    assert.equal(player.state.status, "playing");
    assert.equal(player.state.underruns, 0);
    assert.equal(player.playing.bus, bus);
    assert.ok(player.playing.next / 48000 - context.currentTime >= 3);
    assert.ok(player.playing.next / 48000 - context.currentTime < 3.4);
    assert.ok(requests.every(({frames}) => frames <= 48000));
    assert.ok(player.reader.end - player.playing.cursor < 5 * 48000);
    let next = context.sources[0].when;
    for (const source of context.sources) {
        assert.ok(Math.abs(source.when - next) < 1e-8);
        next = source.when + source.buffer.duration;
    }

    document.show(true);
    await run(3500);
    assert.equal(player.playing.bus, bus);
    assert.ok(player.playing.next / 48000 - context.currentTime < 0.80);
    assert.equal(player.state.underruns, 0);
});

test("a frozen hidden speaker rejoins the current frame without a tap", async t => {
    const document = new Page();
    const {context, player, run, jump} = await setup(t, {document});
    player.update(event);
    await run(800);
    document.show(false);
    await run(100);
    const previous = player.playing;
    document.dispatchEvent(new Event("freeze"));
    jump(30000);
    document.dispatchEvent(new Event("resume"));
    await run(250);
    assert.equal(player.state.status, "playing");
    assert.notEqual(player.playing.bus, previous.bus);
    assert.equal(player.state.underruns, 0);
    assert.ok(player.playing.cursor > event.anchor.frame + 30 * 48000);
    assert.ok(Math.abs(player.state.errorMs) < 2);
});

test("a hidden revision cancels already queued audio immediately", async t => {
    const document = new Page();
    const {context, player, run} = await setup(t, {document});
    player.update(event);
    await run(800);
    document.show(false);
    await run(100);
    const previous = context.sources.at(-1);
    assert.ok(previous.when > context.currentTime + 2);
    player.update({...event, revision: 2, offsetMs: 25});
    assert.ok(previous.stopsAt < context.currentTime + 0.02);
});

test("an output that starts late doesn't shift the clock", async t => {
    const {context, player, run} = await setup(t, {stall: 500});
    player.update(event);
    await run(480);
    assert.equal(context.sources.length, 0);
    await run(900);
    assert.equal(player.state.status, "playing");
    assert.ok(Math.abs(player.audioClock.at(player.now()) - context.currentTime) < 0.003);
});

test("a large error is put right by starting anew", async t => {
    const {player, run} = await setup(t, {});
    player.update(event);
    await run(2200);
    player.update({...event, anchor: {...event.anchor, frame: event.anchor.frame + 4800}});
    await run(200);
    assert.ok(Math.abs(player.state.errorMs) > 90);
    await run(1500);
    assert.equal(player.state.status, "playing");
    assert.ok(Math.abs(player.state.errorMs) < 5);
});

test("PcmReader mixes Int16 PCM and Float32 decoded channels seamlessly", () => {
    const mixed = new PcmReader(44100);
    const whole = new PcmReader(44100);
    whole.append(pcm(0, 600));

    mixed.append(pcm(0, 180));
    const left = new Float32Array(300);
    const right = new Float32Array(300);
    for (let i = 0; i < 300; ++i) {
        const value = sampleValue(150 + i);
        left[i] = value;
        right[i] = -value;
    }
    mixed.appendChannels(left, right, 30, 220);
    mixed.append(pcm(400, 200));

    const a = makeBuffer(450, 44100);
    const b = makeBuffer(450, 44100);
    mixed.render(a, 0.3, 48000 / 44100);
    whole.render(b, 0.3, 48000 / 44100);
    for (const ch of [0, 1]) {
        const got = a.getChannelData(ch);
        const want = b.getChannelData(ch);
        for (let i = 0; i < got.length; ++i) {
            assert.ok(Math.abs(got[i] - want[i]) < 1e-6);
        }
    }
});

for (const format of [opusFormat, flacFormat]) {
    for (const rate of [48000, 44100]) {
        test(`${format.name} plays continuously across chunk borders at ${rate} Hz`, async t => {
            const {player, context, requests, run, sound} = await setup(t, {rate, decoder: makeFakeDecoder()});
            sound(compressedHandler());
            player.update({...event, format});
            await run(2500);
            assert.ok(context.sources.length >= 15);
            assert.ok(requests.length >= 3);
            assert.ok(requests.every(r => r.format === format.name && r.from % format.chunk === 0 && r.frames === undefined));
            const start = event.anchor.frame + context.sources[0].when * 48000;
            assertMatchesSignal(context.sources, rate, start);
            assert.equal(player.state.underruns, 0);
            assert.equal(player.state.late, 0);
        });
    }
}

for (const format of [opusFormat, flacFormat]) {
    test(`${format.name} starts accurately in the middle of a chunk and at frame 0`, async t => {
        // Middle of a chunk
        {
            const {player, context, requests, run, sound} = await setup(t, {decoder: makeFakeDecoder()});
            sound(compressedHandler());
            const startAnchor = {...event.anchor, frame: 192000 + 3000};
            player.update({...event, format, anchor: startAnchor});
            await run(1800);
            assert.equal(requests[0].from, 192000);
            assert.equal(requests[1].from, 192000 + format.chunk);
            const start = startAnchor.frame + context.sources[0].when * 48000;
            assert.ok(start > 192000 + 5000 && start < 192000 + format.chunk);
            assertMatchesSignal(context.sources, 48000, start);
            assert.equal(player.state.underruns, 0);
        }
        // Track start (frame 0; opus lead before 0 is zeros)
        {
            const {player, context, requests, run, sound} = await setup(t, {decoder: makeFakeDecoder()});
            sound(compressedHandler());
            const zeroAnchor = {time: 1400, frame: 0, rate: 1};
            player.update({...event, format, anchor: zeroAnchor});
            await run(1800);
            assert.equal(requests[0].from, 0);
            assert.equal(requests[1].from, format.chunk);
            const start = (context.sources[0].when - 0.4) * 48000;
            assertMatchesSignal(context.sources, 48000, start);
            assert.equal(player.state.underruns, 0);
        }
    });
}

for (const format of [opusFormat, flacFormat]) {
    test(`${format.name} finishes cleanly on a short last chunk`, async t => {
        const totalFrames = 250000;
        const {player, context, requests, run, sound} = await setup(t, {decoder: makeFakeDecoder(totalFrames)});
        sound(compressedHandler({totalFrames}));
        const nearEnd = {...event, format, totalFrames, anchor: {...event.anchor, frame: 200000}};
        player.update(nearEnd);
        await run(2000);
        assert.equal(player.state.status, "silent");
        assert.equal(player.state.underruns, 0);
        const start = nearEnd.anchor.frame + context.sources[0].when * 48000;
        assertMatchesSignal(context.sources, 48000, start, totalFrames);
        const last = requests.at(-1);
        assert.equal(last.from, 240000);
    });
}

test("short last chunk before totalFrames arrives does not re-fetch the final chunk", async t => {
    const totalFrames = 250000;
    const {player, requests, run, sound} = await setup(t, {decoder: makeFakeDecoder(totalFrames)});
    sound(compressedHandler({totalFrames}));
    // Omit totalFrames from the SSE event initially.
    player.update({...event, format: opusFormat, anchor: {...event.anchor, frame: 200000}});
    await run(800);
    const finalRequests = requests.filter(r => r.from === 240000);
    assert.equal(finalRequests.length, 1);
});

test("mid-stream format change opus -> flac -> opus keeps playing without a break", async t => {
    const {player, context, requests, run, sound} = await setup(t, {decoder: makeFakeDecoder()});
    sound(compressedHandler());
    player.update({...event, format: opusFormat});
    await run(1200);
    const bus = player.playing.bus;
    player.update({...event, format: flacFormat});
    // Wait until an odd number of FLAC chunks have been fetched so switching
    // back to Opus lands in the middle of an Opus chunk.
    let flacCount = 0;
    for (let step = 0; step < 200 && flacCount < 3; ++step) {
        await run(40);
        flacCount = requests.filter(r => r.format === "flac").length;
    }
    assert.ok(flacCount >= 3);
    assert.equal(player.playing.bus, bus);
    player.update({...event, format: opusFormat});
    await run(1500);
    assert.equal(player.playing.bus, bus);
    assert.ok(context.sources.every(source => source.stopsAt === undefined));
    assert.equal(player.state.underruns, 0);
    assert.equal(player.state.late, 0);
    const seen = requests.map(r => r.format);
    assert.ok(seen.indexOf("opus") >= 0);
    assert.ok(seen.indexOf("flac") > seen.indexOf("opus"));
    assert.ok(seen.lastIndexOf("opus") > seen.indexOf("flac"));
    const start = event.anchor.frame + context.sources[0].when * 48000;
    assertMatchesSignal(context.sources, 48000, start);
});

test("late decode finishing after a seek is dropped", async t => {
    let releaseStale;
    const decoder = makeFakeDecoder(Infinity, ({from, build}) => {
        if (from < 500000 && !releaseStale) {
            return new Promise(resolve => {
                releaseStale = () => {
                    const garbage = makeBuffer(opusFormat.lead + opusFormat.chunk + 960, 48000);
                    garbage.sampleRate = 48000;
                    garbage.numberOfChannels = 2;
                    garbage.getChannelData(0).fill(0.9);
                    garbage.getChannelData(1).fill(-0.9);
                    resolve(garbage);
                };
            });
        }
        return Promise.resolve(build());
    });
    const {player, context, run, sound} = await setup(t, {decoder});
    sound(compressedHandler());
    player.update({...event, format: opusFormat});
    await run(400);
    assert.ok(releaseStale);
    const seekEvent = {...event, format: opusFormat, revision: 2, anchor: {...event.anchor, frame: 960000}};
    player.update(seekEvent);
    releaseStale();
    await run(1200);
    assert.equal(player.state.status, "playing");
    assert.ok(context.sources.length >= 5);
    const start = seekEvent.anchor.frame + context.sources[0].when * 48000;
    assertMatchesSignal(context.sources, 48000, start);
});

test("decode failure backs off, reports got=0 and keeps playing", async t => {
    let failNext = false;
    let failed = false;
    const decoder = makeFakeDecoder(Infinity, ({build}) => {
        if (failNext) {
            failNext = false;
            failed = true;
            return Promise.reject(new Error("corrupt chunk"));
        }
        return Promise.resolve(build());
    });
    const {player, requests, run, sound, now} = await setup(t, {decoder});
    const times = [];
    const base = compressedHandler();
    sound(async req => {
        times.push(now());
        return base(req);
    });
    player.update({...event, format: opusFormat});
    await run(1000);
    const before = requests.length;
    failNext = true;
    await run(1600);
    assert.equal(failed, true);
    assert.equal(player.state.status, "playing");
    assert.equal(player.state.underruns, 0);
    const failIdx = requests.findIndex((r, i) => i > before && r.report.got === 0);
    assert.ok(failIdx > before);
    assert.equal(requests[failIdx].report.size, 16000);
    assert.ok(times[failIdx] - times[failIdx - 1] >= 180);
});

test("empty reply retries after backoff and omits took, got and size from the next report", async t => {
    const {player, requests, run, delay, sound} = await setup(t, {decoder: makeFakeDecoder()});
    const base = compressedHandler();
    let sentEmpty = false;
    sound(async (req, signal) => {
        if (requests.length === 2 && !sentEmpty) {
            sentEmpty = true;
            await delay(20, signal);
            return {bytes: new ArrayBuffer(0), frames: 0};
        }
        await delay(40, signal);
        return base(req);
    });
    player.update({...event, format: opusFormat});
    await run(800);
    assert.ok(requests.length >= 3);
    // Request 0 had no previous request.
    assert.equal(requests[0].report.took, undefined);
    assert.equal(requests[0].report.got, undefined);
    assert.equal(requests[0].report.size, undefined);
    // Request 1 reports Request 0.
    assert.equal(requests[1].report.took, 40);
    assert.equal(requests[1].report.got, opusFormat.chunk);
    assert.equal(requests[1].report.size, 16000);
    // Request 2 follows the empty reply: same chunk, no took/got/size.
    assert.equal(requests[2].from, requests[1].from);
    assert.equal(requests[2].report.took, undefined);
    assert.equal(requests[2].report.got, undefined);
    assert.equal(requests[2].report.size, undefined);
    assert.equal(typeof requests[2].report.buffer, "number");
    assert.equal(requests[2].report.misses, 0);
});

test("delivery report excludes decode time and tracks buffer and misses", async t => {
    let delayFn;
    const decoder = makeFakeDecoder(Infinity, async ({build}) => {
        await delayFn(100);
        return build();
    });
    const {player, requests, run, delay, sound} = await setup(t, {decoder});
    delayFn = ms => delay(ms);
    const base = compressedHandler();
    let failOnce = false;
    sound(async (req, signal) => {
        if (failOnce) {
            failOnce = false;
            await delay(80, signal);
            throw new Error("network error");
        }
        await delay(60, signal);
        return base(req);
    });
    player.update({...event, format: opusFormat});
    await run(900);
    assert.ok(requests.length >= 2);
    assert.equal(requests[0].report.buffer, 0);
    assert.equal(requests[0].report.misses, 0);
    // took measures download (60 ms), not decode (+100 ms).
    assert.equal(requests[1].report.took, 60);
    assert.equal(requests[1].report.got, opusFormat.chunk);
    assert.equal(requests[1].report.size, 16000);
    assert.ok(requests[1].report.buffer >= 500);

    // Inject a network failure and verify got=0, size=0, took=80.
    const beforeFail = requests.length;
    failOnce = true;
    await run(600);
    const afterFail = requests.slice(beforeFail).find(r => r.report.got === 0);
    assert.ok(afterFail);
    assert.equal(afterFail.report.took, 80);
    assert.equal(afterFail.report.size, 0);

    // Force an underrun and verify misses increments.
    sound(() => new Promise(() => {}));
    await run(9000);
    assert.ok(player.state.late + player.state.underruns > 0);
    sound(base);
    await run(500);
    assert.equal(requests.at(-1).report.misses, player.state.late + player.state.underruns);
});

test("sound that is late while it starts, or while the microphone measures, isn't told as broken off", async t => {
    for (const calibrating of [false, true]) {
        const {player, requests, run, sound} = await setup(t);
        const base = async ({from, frames}) => ({bytes: pcm(from, frames), frames});
        const stall = async () => {
            let release;
            sound(({from}) => new Promise(resolve => { release = () => resolve({bytes: pcm(from, 50), frames: 50}); }));
            player.update({...event, calibrating, revision: event.revision + 1 + requests.length});
            await run(700);
            release();
            sound(base);
            await run(900);
        };
        await stall();
        assert.ok(player.state.late > 0);
        assert.equal(requests.at(-1).report.misses, 0);
        await run(6000);
        sound(() => new Promise(() => {}));
        await run(9000);
        sound(base);
        await run(500);
        assert.ok(player.state.underruns > 0);
        assert.equal(requests.at(-1).report.misses > 0, !calibrating);
    }
});

test("request timeouts scale with buffered sound between 2 s and 8 s", async t => {
    // 1. Low buffer (< 2.5 s) -> clamped up to the 2 s minimum timeout.
    {
        const {player, requests, run, sound, now} = await setup(t, {decoder: makeFakeDecoder()});
        const base = compressedHandler();
        let startedAt;
        let abortedAt;
        sound((req, signal) => {
            if (!startedAt && req.report.buffer >= 2100 && req.report.buffer <= 2450) {
                startedAt = now();
                return new Promise((_, reject) => signal.addEventListener("abort", () => {
                    abortedAt = now();
                    reject(new Error("Aborted"));
                }, {once: true}));
            }
            return base(req);
        });
        player.update({...event, format: flacFormat});
        await run(600);
        assert.ok(startedAt);
        assert.equal(abortedAt, undefined);
        const remaining = 2000 - (now() - startedAt);
        await run(remaining - 20);
        assert.equal(abortedAt, undefined);
        await run(40);
        assert.ok(abortedAt !== undefined);
        assert.equal(abortedAt - startedAt, 2000);
        await run(220);
        const retry = requests.find(r => r.report.got === 0);
        assert.ok(retry);
        assert.equal(retry.report.took, 2000);
        assert.equal(retry.report.size, 0);
    }

    // 2. Full opus buffer (~6 s in hand) -> waits buffer - 500 ms, not 2 s.
    {
        const {player, run, sound, now} = await setup(t, {decoder: makeFakeDecoder()});
        const base = compressedHandler();
        sound(base);
        player.update({...event, format: opusFormat});
        await run(1000);
        assert.ok(player.bufferMs() > 5000);
        let startedAt;
        let abortedAt;
        let bufferAtStart;
        sound((req, signal) => {
            if (!startedAt) {
                startedAt = now();
                bufferAtStart = req.report.buffer;
                return new Promise((_, reject) => signal.addEventListener("abort", () => {
                    abortedAt = now();
                    reject(new Error("Aborted"));
                }, {once: true}));
            }
            return base(req);
        });
        await run(2500);
        assert.ok(startedAt);
        assert.equal(abortedAt, undefined);
        await run(5000);
        assert.ok(abortedAt !== undefined);
        const waited = abortedAt - startedAt;
        assert.ok(Math.abs(waited - (bufferAtStart - 500)) <= 40, `expected ~${bufferAtStart - 500} ms, got ${waited}`);
    }

    // 3. Large buffer (> 8.5 s) -> capped at 8 s.
    {
        const {player, run, sound, now} = await setup(t, {decoder: makeFakeDecoder()});
        const base = compressedHandler();
        sound(base);
        player.update({...event, format: opusFormat});
        await run(1000);
        const extra = new Float32Array(5 * 48000);
        player.reader.appendChannels(extra, extra, 0, extra.length);
        assert.ok(player.bufferMs() > 9500);
        let startedAt;
        let abortedAt;
        sound((req, signal) => {
            if (!startedAt) {
                startedAt = now();
                return new Promise((_, reject) => signal.addEventListener("abort", () => {
                    abortedAt = now();
                    reject(new Error("Aborted"));
                }, {once: true}));
            }
            return base(req);
        });
        void player.fetchSound(player.reader.end, player.reader.end + opusFormat.chunk);
        await run(7980);
        assert.equal(abortedAt, undefined);
        await run(40);
        assert.ok(abortedAt !== undefined);
        assert.equal(abortedAt - startedAt, 8000);
    }
});

test("PCM requests are capped at 0.5 s and fetch-ahead follows format, calibrating and hidden rules", async t => {
    // Visible PCM: 3 s ahead, max 24000 frames per request.
    {
        const {player, requests, run} = await setup(t);
        player.update(event);
        await run(1000);
        assert.ok(requests.every(r => r.frames <= 24000));
        assert.ok(player.bufferMs() >= 2800 && player.bufferMs() <= 3900);
    }
    // Calibrating: 2 s ahead.
    {
        const {player, run, sound} = await setup(t, {decoder: makeFakeDecoder()});
        sound(compressedHandler());
        player.update({...event, format: flacFormat, calibrating: true});
        await run(1000);
        assert.ok(player.bufferMs() >= 1900 && player.bufferMs() <= 3100);
    }
    // Visible FLAC: 4 s ahead.
    {
        const {player, run, sound} = await setup(t, {decoder: makeFakeDecoder()});
        sound(compressedHandler());
        player.update({...event, format: flacFormat});
        await run(1000);
        assert.ok(player.bufferMs() >= 3900 && player.bufferMs() <= 5100);
    }
    // Visible Opus: 6 s ahead.
    {
        const {player, run, sound} = await setup(t, {decoder: makeFakeDecoder()});
        sound(compressedHandler());
        player.update({...event, format: opusFormat});
        await run(1000);
        assert.ok(player.bufferMs() >= 5900 && player.bufferMs() <= 7600);
    }
    // Hidden Opus: keeps at least 6 s ahead (format > hidden 5 s).
    {
        const document = new Page();
        const {player, run, sound} = await setup(t, {document, decoder: makeFakeDecoder()});
        sound(compressedHandler());
        player.update({...event, format: opusFormat});
        await run(1000);
        document.show(false);
        await run(4000, 1000);
        assert.ok(player.bufferMs() >= 5000);
    }
});

test("simulated 0.6 Mbit/s network: FLAC breaks off, Opus plays 60 s and rides a 4 s stall with zero misses", async t => {
    const bandwidthBps = 600_000;
    const base = compressedHandler({opusBytes: 16000, flacBytes: 50000});

    function makeSlowHandler(delay, now, {stallAt = Infinity, stallMs = 0} = {}) {
        return async (req, signal) => {
            const reply = await base(req);
            const transferMs = Math.ceil(reply.bytes.byteLength * 8000 / bandwidthBps);
            const start = now();
            let end = start + transferMs;
            if (start < stallAt + stallMs && end > stallAt) {
                end = Math.max(end, stallAt) + stallMs;
            }
            await delay(end - start, signal);
            return reply;
        };
    }

    // FLAC at 0.6 Mbit/s (~800 kbit/s needed) breaks off.
    {
        const {player, run, delay, now, sound} = await setup(t, {decoder: makeFakeDecoder()});
        sound(makeSlowHandler(delay, now));
        player.update({...event, format: flacFormat});
        await run(60000);
        assert.ok(player.state.late + player.state.underruns > 0);
    }

    // Opus at 0.6 Mbit/s (~128 kbit/s needed) plays 60 s without a miss.
    {
        const {player, run, delay, now, sound} = await setup(t, {decoder: makeFakeDecoder()});
        sound(makeSlowHandler(delay, now));
        player.update({...event, format: opusFormat});
        await run(60000);
        assert.equal(player.state.status, "playing");
        assert.equal(player.state.late, 0);
        assert.equal(player.state.underruns, 0);
    }

    // Opus rides through a 4 s network stall without a miss.
    {
        const {player, run, delay, now, sound} = await setup(t, {decoder: makeFakeDecoder()});
        sound(makeSlowHandler(delay, now, {stallAt: 11000, stallMs: 4000}));
        player.update({...event, format: opusFormat});
        await run(10000);
        const bus = player.playing.bus;
        assert.equal(player.state.status, "playing");
        await run(15000);
        assert.equal(player.state.status, "playing");
        assert.equal(player.playing.bus, bus);
        assert.equal(player.state.late, 0);
        assert.equal(player.state.underruns, 0);
    }
});

const preparedBorder = 192000 + 64013;
const preparedHandle = "prepared";
const followingEvent = {
    ...event,
    totalFrames: preparedBorder,
    next: {stream: preparedHandle, totalFrames: 192000},
};
const borderTime = (preparedBorder - event.anchor.frame) / 48000;

function queueSound({stream, from, frames, format}) {
    const next = stream === preparedHandle;
    const base = next ? preparedBorder : 0;
    const end = next ? followingEvent.next.totalFrames : preparedBorder;
    if (format === "pcm") {
        const count = Math.max(0, Math.min(frames, end - from));
        return {bytes: pcm(base + from, count), frames: count};
    }
    const {chunk, lead} = format === "opus" ? opusFormat : flacFormat;
    assert.equal(from % chunk, 0);
    const count = Math.max(0, Math.min(chunk, end - from));
    return {
        bytes: count ? encodeChunk(base + from, count, lead, format === "opus" ? 960 : 0) : new ArrayBuffer(0),
        frames: count,
    };
}

const followingFormats = [
    {name: "pcm", chunk: 0, lead: 0},
    flacFormat,
    opusFormat,
];
for (const format of followingFormats) {
    for (const early of [true, false]) {
        test(`${format.name} keeps every sample when the prepared event comes ${early ? "early" : "late"}`, async t => {
            const {context, player, requests, run, sound} = await setup(t, {
                rate: 44100,
                decoder: makeFakeDecoder(),
            });
            sound(queueSound);
            const upcoming = {...followingEvent, format};
            player.update(upcoming);
            await run(early ? 500 : 1650);
            player.update({
                ...upcoming, stream: preparedHandle, totalFrames: upcoming.next.totalFrames, next: undefined,
                anchor: {...upcoming.anchor, frame: upcoming.anchor.frame - preparedBorder},
            });
            await run(1650);
            const {sources} = context;
            assert.ok(requests.some(request => request.stream === preparedHandle && request.from === 0));
            assert.ok(sources.some(source => source.when < borderTime));
            assert.ok(sources.some(source => source.when > borderTime));
            assert.ok(sources.every(source => source.stopsAt === undefined));
            assert.equal(player.state.underruns, 0);
            const start = upcoming.anchor.frame + sources[0].when * 48000;
            assertMatchesSignal(sources, 44100, start);
        });
    }
}

for (const scheduled of [false, true]) {
    test(`withdraws a prepared stream ${scheduled ? "after" : "before"} scheduling its first samples`, async t => {
        const {context, player, requests, run, sound} = await setup(t);
        sound(queueSound);
        player.update(followingEvent);
        await run(scheduled ? 1120 : 350);
        const ahead = context.sources.filter(source => source.when >= borderTime);
        assert.equal(ahead.length > 0, scheduled);
        player.update({...followingEvent, next: undefined});
        const requested = requests.length;
        await run(1200);
        assert.ok(ahead.every(source => source.stopsAt <= borderTime));
        assert.ok(context.sources.filter(source => source.when < borderTime)
            .every(source => source.stopsAt === undefined));
        assert.ok(context.sources.filter(source => source.when >= borderTime && !ahead.includes(source)).length === 0);
        assert.ok(requests.slice(requested).every(request => request.stream !== preparedHandle));
    });
}

test("the hidden queue absorbs a slow first reply from the prepared stream", async t => {
    const document = new Page();
    document.hidden = true;
    const {context, player, requests, run, sound, delay} = await setup(t, {document, decoder: makeFakeDecoder()});
    sound(async (request, signal) => {
        if (request.stream === preparedHandle && request.from === 0) await delay(670, signal);
        return queueSound(request);
    });
    // Put the boundary beyond the first block and the slow reply within the
    // hidden page's buffered lead.
    player.update({...followingEvent, format: opusFormat});
    await run(2350, 50);
    const {sources} = context;
    assert.ok(requests.some(request => request.stream === preparedHandle));
    assert.ok(sources.some(source => source.when > borderTime));
    assert.equal(player.state.underruns, 0);
    assert.ok(sources.every(source => source.stopsAt === undefined));
    assertMatchesSignal(sources, 48000, event.anchor.frame + sources[0].when * 48000,
        preparedBorder + followingEvent.next.totalFrames);
});

test("reports on itself at intervals, and soon after something happens", async t => {
    const sent = [];
    const {player, run, sound, now} = await setup(t, {
        decoder: makeFakeDecoder(),
        sendTelemetry: async report => { sent.push({at: now(), ...JSON.parse(JSON.stringify(report))}); },
    });
    sound(compressedHandler());
    player.update({...event, format: opusFormat});
    await run(8000);
    assert.deepEqual(sent[0].device, {agent: "Test", cores: 4, rate: 48000});
    assert.ok(sent[0].events.some(([ago, name, status]) => ago <= 0 && name === "status" && status === "playing"));
    sent.length = 0;
    await run(25000);
    assert.ok(sent.length >= 2 && sent.length <= 3);
    const report = sent.at(-1);
    assert.equal(report.device, undefined);
    assert.equal(report.status, "playing");
    assert.equal(report.format, "opus");
    assert.equal(report.underruns, 0);
    assert.equal(report.tick.avg, 20);
    assert.ok(report.decode.n >= 8 && report.fetch.n >= 8);
    assert.ok(Math.abs(report.error.max) < 2);

    await run(6000);
    sent.length = 0;
    player.update({...event, format: opusFormat, revision: 2});
    const changed = now();
    await run(1500);
    assert.equal(sent.length, 1);
    assert.ok(sent[0].at - changed <= 1100);
    assert.ok(sent[0].events.some(([, name, revision]) => name === "timeline" && revision === 2));
    // A burst of them waits.
    for (let revision = 3; revision < 9; ++revision) {
        player.update({...event, format: opusFormat, revision});
        await run(500);
    }
    assert.equal(sent.length, 1);
    await run(2000);
    assert.equal(sent.length, 2);
});

test("tells of a lost connection once it's back", async t => {
    const sent = [];
    let lost = false;
    const {player, run} = await setup(t, {
        sendTelemetry: async report => {
            if (lost) throw new Error("Lost");
            sent.push(JSON.parse(JSON.stringify(report)));
        },
    });
    player.update(event);
    await run(3000);
    lost = true;
    player.telemetry.event("connection-lost");
    await run(12000);
    sent.length = 0;
    lost = false;
    for (let i = 0; i < 60; ++i) player.telemetry.event("noise", i);
    await run(12000);
    const events = sent.flatMap(report => report.events ?? []);
    assert.equal(events.length, 40);
    assert.deepEqual(events.at(-1).slice(1), ["noise", 59]);
    assert.ok(sent.some(report => report.dropped >= 20));
    const before = sent.length;
    player.stop();
    assert.equal(sent.length, before + 1);
    assert.equal(sent.at(-1).status, "playing");
});

test("the log keeps the output's clocks from before a stumble", async t => {
    const sent = [];
    const {context, player, run, now} = await setup(t, {
        latency: 0.1,
        sendTelemetry: async report => { sent.push(JSON.parse(JSON.stringify(report))); },
        slip: at => at < 20000 ? 0 : -Math.min(0.04, (at - 20000) / 1000),
    });
    context.baseLatency = 0.06;
    context.getOutputTimestamp = () => ({contextTime: context.currentTime - 0.1, performanceTime: now()});
    player.update({...event, offsetMs: -30});
    await run(18000);
    assert.ok(sent.length && sent.every(report => !report.trace));
    await run(16000);
    const trace = sent.flatMap(report => report.trace ?? []);
    assert.ok(trace.length >= 45 && sent.every(report => (report.trace?.length ?? 0) <= 60));
    const [, before, heardBefore] = trace[0];
    const [, after, heardAfter] = trace.at(-1);
    assert.ok(Math.abs(after - before - 40) < 3);
    assert.ok(Math.abs(heardAfter - heardBefore - 40) < 3);
    assert.equal(sent.at(-1).correction, -30);
    assert.ok(Math.abs(sent.at(-1).rendered - 40) < 3);
});

test("the output never gets pure silence, which a browser would close it for", async t => {
    const {context} = await setup(t);
    assert.equal(context.constants.length, 1);
    const {value} = context.constants[0].offset;
    assert.ok(value > 0 && value < 1 / 32768);
});

test("a test sound is played once each time it's asked for", async t => {
    const {context, player} = await setup(t);
    assert.equal(context.notes.length, 0);
    const asked = number => ({...event, test: {number, gain: 0.3}});
    player.update(event);
    assert.equal(context.notes.length, 0);
    player.update(asked(4));
    const once = context.notes.length;
    assert.ok(once > 0);
    assert.ok(context.notes.every(note => note.stopsAt > note.when));
    player.update({...asked(4), volume: 7});
    assert.equal(context.notes.length, once);
    player.update(asked(5));
    assert.equal(context.notes.length, 2 * once);
});

// What a listener hears when the output slips by `slip` s at 12 s: ms of
// silence and ms more than 10 ms out of step after that.
async function hearSlip(t, slip, noise = 0) {
    const latency = 0.3;
    // The context's clock leaps ahead, or stands still for a while.
    const slipped = at => at < 13000 ? 0 : slip > 0 ? slip : Math.max(slip, -(at - 13000) / 1000);
    const {context, player, requests, run, now} = await setup(t, {latency, slip: slipped});
    context.baseLatency = 0.06;
    let seed = 1;
    const random = () => (seed = seed * 16807 % 2147483647) / 2147483647 - 0.5;
    const heard = () => (now() - 1000) / 1000 - latency + slipped(now());
    context.getOutputTimestamp = () => ({contextTime: heard() + noise * random(), performanceTime: now()});
    const blocks = [];
    const schedule = player.schedule;
    player.schedule = function (buffer, when, last, track, cursor) {
        schedule.call(this, buffer, when, last, track, cursor);
        blocks.push({source: context.sources.at(-1), when, duration: buffer.duration, cursor});
    };
    player.update(event);
    await run(12000);
    const asked = requests.length;
    const result = {silent: 0, off: 0, worstAtEnd: 0};
    for (let elapsed = 0; elapsed < 14000; elapsed += 20) {
        await run(20);
        const at = heard();
        const block = blocks.findLast(({source, when, duration}) =>
            at > when - 1e-6 && at < Math.min(when + duration, source.stopsAt ?? Infinity) + 1e-6);
        if (!block) {
            result.silent += 20;
            continue;
        }
        const wanted = event.anchor.frame + (now() - event.anchor.time) * 48;
        const error = Math.abs(block.cursor + (at - block.when) * 48000 - wanted) / 48;
        if (error > 10) result.off += 20;
        if (elapsed > 10000) result.worstAtEnd = Math.max(result.worstAtEnd, error);
    }
    return {...result, asked: requests.slice(asked)};
}

test("an output that slips is back in step at once, by the sound in hand", async t => {
    for (const slip of [0.04, -0.04]) {
        const {silent, off, worstAtEnd, asked} = await hearSlip(t, slip, 0.006);
        t.diagnostic(JSON.stringify({slip, silent, off, worstAtEnd}));
        assert.ok(silent <= 160, `silent for ${silent} ms`);
        assert.ok(off <= 1500, `out of step for ${off} ms`);
        assert.ok(worstAtEnd < 5);
        for (let i = 1; i < asked.length; ++i) assert.ok(asked[i].from > asked[i - 1].from);
    }
});

test("timestamps astray for a moment change nothing", async t => {
    // As a Galaxy S3 reports them, with the sound going on evenly.
    const {context, player, run, now} = await setup(t, {latency: 0.3});
    context.baseLatency = 0.06;
    let astray = 0;
    context.getOutputTimestamp = () => ({contextTime: context.currentTime - 0.3 - astray, performanceTime: now()});
    player.update(event);
    await run(12000);
    const {bus} = player.playing;
    for (const by of [0.035, -0.035]) {
        astray = by;
        await run(600);
        astray = 0;
        for (let elapsed = 0; elapsed < 4000; elapsed += 20) {
            await run(20);
            assert.ok(Math.abs(player.latency - 300) < 2, `the delay went to ${player.latency}`);
        }
    }
    assert.equal(player.playing.bus, bus);
});

test("a small slip is put right without a gap", async t => {
    for (const slip of [0.018, -0.018]) {
        const {silent, off, worstAtEnd} = await hearSlip(t, slip, 0.006);
        t.diagnostic(JSON.stringify({slip, silent, off, worstAtEnd}));
        assert.equal(silent, 0);
        assert.ok(off <= 5000, `out of step for ${off} ms`);
        assert.ok(worstAtEnd < 5);
    }
});

test("a claimed delay of minutes is not believed", async t => {
    // As Chrome 159 did: a plausible delay at first, then minutes counting
    // down, standing still now and then, and at last the truth.
    const kept = [];
    const {context, player, run, now} = await setup(t, {
        latency: 0.12, knownLatencyMs: 164, onLatency: ms => kept.push(ms),
    });
    const stamp = () => ({contextTime: context.currentTime - 0.164, performanceTime: now()});
    player.update(event);
    await run(1000);
    const until = now() + 6000;
    let stands = 0;
    Object.defineProperty(context, "outputLatency", {configurable: true, get: () => {
        const claimed = until - now();
        if (claimed <= 0) return 0.164;
        if (claimed > 3000 && claimed < 4000) return 3;
        if (claimed < 1500 && claimed > 700) { ++stands; return 1.5; }
        return claimed / 1000;
    }});
    context.getOutputTimestamp = () => now() < until ? {contextTime: 0, performanceTime: 0} : stamp();
    for (let elapsed = 0; elapsed < 6000; elapsed += 20) {
        await run(20);
        assert.equal(player.latency, 164);
    }
    assert.ok(stands > 30);
    await run(4000);
    assert.ok(Math.abs(player.latency - 164) < 2);
    assert.ok(player.playing);
    assert.deepEqual(kept, []);
});

test("without a delay to go by a speaker still plays, and a measured one is kept", async t => {
    const kept = [];
    const {context, player, run, now} = await setup(t, {latency: 200, onLatency: ms => kept.push(ms)});
    player.update(event);
    await run(1000);
    assert.equal(player.latency, 150);
    assert.ok(player.playing);
    context.outputLatency = 0.3;
    context.getOutputTimestamp = () => ({contextTime: context.currentTime - 0.3, performanceTime: now()});
    await run(5000);
    assert.ok(Math.abs(player.latency - 300) < 2);
    assert.deepEqual(kept, [300]);
});

test("music lost on its way out is started anew, and the log tells", async t => {
    const sent = [];
    const it = await setup(t, {sendTelemetry: async report => { sent.push(report); }});
    it.player.update(event);
    await it.run(3000);
    const {bus} = it.player.playing;
    const {input, recipe} = it.player;
    it.context.heard = 0;
    await it.run(1200);
    assert.equal(it.player.playing.bus, bus);
    await it.run(1000);
    assert.notEqual(it.player.playing.bus, bus);
    assert.notEqual(it.player.input, input);
    assert.notEqual(it.player.recipe, recipe);
    it.context.heard = 0.5;
    const again = it.player.playing.bus;
    await it.run(12000);
    assert.equal(it.player.playing.bus, again);
    assert.ok(sent.some(report => JSON.stringify(report).includes('"muted"')));
});

test("a small correction by the microphone is reached without a gap", async t => {
    const it = await setup(t);
    it.player.update(event);
    await it.run(3000);
    const {bus} = it.player.playing;
    it.player.update({...event, offsetMs: 9, glides: true});
    await it.run(12000);
    assert.equal(it.player.playing.bus, bus);
    assert.ok(Math.abs(it.player.state.errorMs) < 1);
    it.player.update({...event, offsetMs: 18});
    assert.notEqual(it.player.playing?.bus, bus);
});

test("tells how it played while asked to", async t => {
    const told = [];
    const it = await setup(t, {sendPace: async report => { told.push(report); }});
    it.player.update(event);
    await it.run(5000);
    assert.equal(told.length, 0);
    it.player.update({...event, tellsPace: true});
    await it.run(9000);
    assert.ok(told.length >= 3 && told.length <= 5);
    assert.equal(new Set(told.map(({run}) => run)).size, 1);
    const [when, heard] = told[0].clock;
    for (const {stream, points} of told) {
        assert.equal(stream, event.stream);
        for (const [at, frame] of points)
            assert.ok(Math.abs(frame - (event.anchor.frame + (heard + (at - when) * 1000 - event.anchor.time) * 48)) < 48 * 3);
    }
    it.player.update({...event, tellsPace: true, offsetMs: 100});
    await it.run(5000);
    assert.equal(told.at(-1).run, told[0].run + 1);
});

test("a silent passage is not a fault", async t => {
    const it = await setup(t);
    it.sound(async ({frames}) => ({bytes: new ArrayBuffer(frames * 4), frames}));
    it.context.heard = 0;
    it.player.update(event);
    await it.run(3000);
    const {bus} = it.player.playing;
    await it.run(5000);
    assert.equal(it.player.playing.bus, bus);
});
