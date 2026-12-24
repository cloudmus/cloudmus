import assert from "node:assert/strict";
import test from "node:test";
import {Speaker} from "../../resources/web/sync/speaker.js";
import {PcmReader} from "../../resources/web/sync/pcm.js";

class Param {
    changes = [];
    cancelScheduledValues(...args) { this.changes.push(["cancel", ...args]); }
    setValueAtTime(...args) { this.changes.push(["set", ...args]); }
    linearRampToValueAtTime(...args) { this.changes.push(["ramp", ...args]); }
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

function pcm(from, frames) {
    const data = new DataView(new ArrayBuffer(frames * 4));
    for (let i = 0; i < frames; ++i) {
        const value = Math.round(27000 * Math.sin((i + from) * 0.071));
        data.setInt16(i * 4, value, true);
        data.setInt16(i * 4 + 2, -value, true);
    }
    return data.buffer;
}

const stereo = {left: [1, 0], right: [0, 1], delayMs: 0};
const event = {
    on: true, stream: "pcm", revision: 1, offsetMs: 0, recipe: stereo,
    anchor: {time: 1000, frame: 192000, rate: 1},
};

async function setup(t, {rate = 48000, latency = 0, outputRate = 1, timeRate = 1, document, stall = 0} = {}) {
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
                this.sources.push(source);
            };
            source.stop = when => { source.stopsAt = when; };
            return source;
        }
        get currentTime() { return Math.max(0, now - 1000 - stall) / 1000 * outputRate; }
        async resume() { this.state = "running"; }
        async close() { this.state = "closed"; }
    }
    const player = new Speaker({
        AudioContext, now: () => now, document,
        navigator: {wakeLock: {request: async () => ({release: async () => {}})}},
        onState: state => reports.push(state),
        getTime: async () => ({serverReceive: 1000 + (now - 1000) * timeRate, serverSend: 1000 + (now - 1000) * timeRate}),
        getSound: async (...args) => {
            requests.push(args);
            return getSound(...args);
        },
    });
    let getSound = async (_, from, frames) => pcm(from, frames);
    await player.start();
    clearInterval(player.timer);
    t.after(() => player.stop());
    async function run(ms, interval = 20) {
        for (let elapsed = 0; elapsed < ms; elapsed += interval) {
            now += interval;
            player.tick();
            await Promise.resolve();
            await Promise.resolve();
            await Promise.resolve();
            for (const source of context.sources) {
                if (!source.ended && (source.stopsAt ?? source.when + source.buffer.duration) < context.currentTime) {
                    source.ended = true;
                    source.onended();
                }
            }
        }
    }
    return {
        context, player, requests, reports, run, jump: ms => { now += ms; },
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

test("revision, pause and interruption cancel the old schedule and realign", async t => {
    const {context, player, requests, run} = await setup(t);
    player.update(event);
    await run(1000);
    const last = context.sources.at(-1);
    player.update({...event, revision: 2, anchor: {...event.anchor, frame: 900000}});
    assert.ok(last.stopsAt > context.currentTime && last.stopsAt < context.currentTime + 0.025);
    await run(160);
    assert.ok(requests.at(-1)[1] > 900000);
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
    assert.ok(Math.abs(requests[0][1] - PcmReader.firstNeeded(192000 + (first + 0.11) * 48000)) <= 970);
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
    sound((_, from) => new Promise(resolve => { release = () => resolve(pcm(from, 50)); }));
    player.update(event);
    await run(700);
    assert.equal(requests.length, 1);
    assert.equal(requests[0][3].aborted, false);
    assert.equal(context.sources.length, 0);
    release();
    sound(async (_, from, frames) => pcm(from, frames));
    await run(200);
    assert.ok(requests[1][1] > requests[0][1] + 5000);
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
    assert.equal(requests.at(-1)[3].aborted, true);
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
    assert.ok(requests.every(([, , frames]) => frames <= 48000));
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
