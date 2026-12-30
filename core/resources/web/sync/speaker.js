import {Awake, SpeakerMedia} from "./awake.js";
import {AudioClock, CommonClock} from "./clock.js";
import {SoundDecoder} from "./decode.js";
import {SoundMeter} from "./meter.js";
import {Pace} from "./pace.js";
import {pcmRate, PcmReader} from "./pcm.js";
import {Telemetry} from "./telemetry.js";

const framesPerMs = pcmRate / 1000;
const fade = 0.014;
const period = 20;
// Seconds of the browser's own output buffer. With the smallest one a phone
// with its screen off misses it now and then, heard as clicks.
const outputBuffer = 0.06;
const lead = 0.1;
// Queued ahead of an output that takes large batches and of a slow phone's
// late timers. Pausing and seeking cancel it, so they stay immediate.
const horizon = 0.75;
const block = 0.080;
const hiddenHorizon = 3.2;
const hiddenBlock = 0.160;
// An old phone takes most of a second to fill the hidden horizon, standing
// still meanwhile. After this long the rest waits for the next timer, unless
// less is queued than a hidden page's rare timers need.
const renderBudgetMs = 60;
const hiddenAtLeast = 1.6;
const defaultFormat = {name: "pcm", chunk: 0, lead: 0};
const pcmMaxFrames = pcmRate / 2;
const fetchAheadSec = {opus: 6, flac: 4, pcm: 3};
const calibratingAheadSec = 2;
// Kept after it's scheduled, for starting anew without asking for it again.
const historyFrames = 4 * pcmRate;
const hiddenAheadSec = 5;
const minTimeoutMs = 2000;
const maxTimeoutMs = 8000;
const retryMarginMs = 500;
// An error above this is put right by starting anew: slewing would take
// longer than the short gap is worth.
const jumpMs = 30;
const jumpAfterMs = 1000;
// While the microphone measures the speakers a gap matters to nobody, and a
// sound that is being slewed can't be made out by it.
const calibratingJumpMs = 8;
// A correction by the microphone that is small enough for that is put right by
// slewing: nobody changed anything, so nothing should be heard of it.
const glideMs = 25;
// The output can slip at once, as an old phone's does when its screen goes off.
// So many readings in a row this far from the delay in use tell of that, once
// they keep on: such a phone's timestamps also stray for half a second with
// nothing to hear, and following them would put the sound out of step. A
// large slip is then put right at once. A small one, which such a phone has
// every minute or two, is slewed away: a gap would be heard more than it.
const slipMs = 15;
const slipReadings = 12;
const slipLastsMs = 1000;
// Not silence to a browser, but less than the smallest step of 16-bit sound.
const inaudible = 1e-5;
// Two notes of a marimba, to hear that the speaker works; the music steps back.
const testNotes = [[440, 0], [587.33, 0.2]];
const testModes = [[1, 0.17, 0.48], [2, 0.1, 0.29], [3.95, 0.07, 0.14]];
const testSeconds = 1.6;
const testMusic = 0.25;
// Bluetooth's reported latency wanders by some 50 ms on an old phone. More
// than that is another output, worth starting anew at once.
const outputChangeMs = 60;
const latencyWindowMs = 2000;
// No output is this late. Chrome on Android can claim minutes after a page is
// opened anew, counting down to the truth in real time.
const maxLatencyMs = 2000;
// For when nothing better was ever known: about an Android phone's own.
const usualLatencyMs = 150;
// Worth remembering for the next time.
const latencyNewsMs = 5;
const staleClockMs = 15000;
// After every start the sound has to be fetched first. Being late with that
// tells nothing of the network.
const settlingMs = 5000;
const hiddenClockMs = 75000;
const thawMs = 8000;
// Timers this late are worth a line in the log; a hidden page gets one a second.
const lateTickMs = 400;
const hiddenLateTickMs = 2500;
const clamp = (value, min, max) => Math.max(min, Math.min(max, value));

function gain(context, value) {
    const node = context.createGain();
    node.gain.value = value;
    return node;
}

function makeRecipe(context, input, recipe, level, meter) {
    const splitter = context.createChannelSplitter(2);
    const merger = context.createChannelMerger(2);
    const output = gain(context, level);
    const nodes = [splitter, merger, output];
    // Keep independent branches so a new matrix or filter can warm up under
    // the old one. Cascade the two Butterworth sections for each cutoff.
    // Their group delay depends on frequency, so it stays part of the filter
    // response rather than shifting the stereo timeline by a fixed amount.
    [recipe.left, recipe.right].forEach((weights, channel) => {
        weights.forEach((weight, source) => {
            const mix = gain(context, weight);
            nodes.push(mix);
            splitter.connect(mix, source);
            mix.connect(merger, 0, channel);
        });
    });
    let tail = merger;
    if (recipe.delayMs > 0) {
        const seconds = recipe.delayMs / 1000;
        const delay = context.createDelay(Math.max(1, seconds));
        delay.delayTime.value = seconds;
        merger.connect(delay);
        nodes.push(delay);
        tail = delay;
    }
    for (const [type, hz] of [["highpass", recipe.highpassHz], ["lowpass", recipe.lowpassHz]]) {
        if (!(hz > 0)) continue;
        for (const q of [0.5411961, 1.306563]) {
            const filter = context.createBiquadFilter();
            filter.type = type;
            filter.frequency.value = Math.min(hz, context.sampleRate * 0.499);
            // Web Audio expresses Q in dB for highpass and lowpass.
            filter.Q.value = 20 * Math.log10(q);
            nodes.push(filter);
            tail.connect(filter);
            tail = filter;
        }
    }
    input.connect(splitter);
    tail.connect(output).connect(context.destination);
    output.connect(meter);
    return {
        output,
        disconnect() {
            input.disconnect(splitter);
            for (const node of nodes) node.disconnect();
        },
    };
}

function outputLatency(context) {
    return 1000 * (context.outputLatency ?? context.baseLatency ?? 0);
}

function recipeKey(recipe) {
    return JSON.stringify([recipe.left, recipe.right, recipe.highpassHz, recipe.lowpassHz, recipe.delayMs]);
}

function fetchAhead(event, hidden) {
    const format = event.format ?? defaultFormat;
    const visible = event.calibrating ? calibratingAheadSec : (fetchAheadSec[format.name] ?? fetchAheadSec.pcm);
    return (hidden ? Math.max(hiddenAheadSec, visible) : visible) * pcmRate;
}

// getTime(signal) returns parsed JSON;
// getSound({stream, format, from, frames, report}, signal) returns {bytes, frames};
// sendTelemetry(report) and sendPace(report), if any, return a promise.
// The caller owns membership and delivers SSE payloads through update().
// A new start() belongs inside the user's tap handler.
export class Speaker {
    constructor({
        getTime, getSound, sendTelemetry, sendPace, now = () => performance.now(),
        AudioContext = globalThis.AudioContext || globalThis.webkitAudioContext,
        decoder = new SoundDecoder(),
        onState = () => {}, onMediaAction,
        // The output's delay as last measured, and where to keep a new one.
        knownLatencyMs = null, onLatency = () => {},
        document = globalThis.document, navigator = globalThis.navigator,
    }) {
        Object.assign(this, {getTime, getSound, now, AudioContext, decoder, onState, document, onLatency});
        this.knownLatency = knownLatencyMs > 0 && knownLatencyMs <= maxLatencyMs ? knownLatencyMs : null;
        this.pace = new Pace(sendPace);
        this.awake = new Awake({document, wakeLock: navigator?.wakeLock});
        this.media = new SpeakerMedia(document, navigator, onMediaAction);
        this.telemetry = new Telemetry({
            send: sendTelemetry, describe: () => this.describe(), now, document, navigator,
        });
        this.visibilityChanged = () => {
            this.telemetry.event(this.document.hidden ? "hidden" : "visible");
            this.tick();
            if (!this.document.hidden) this.media.update(this.state.status, this.mediaTitle);
        };
        this.freeze = () => {
            this.frozen = true;
            this.telemetry.event("freeze");
            void this.telemetry.flush();
        };
        this.thaw = () => {
            if (!this.context) return;
            this.frozen = false;
            this.telemetry.event("thaw");
            this.reanchor();
            this.tick();
        };
        this.retired = [];
        this.lastDelivery = null;
        this.requestDeadline = Infinity;
        this.tracks = [];
        this.track = null;
        this.state = {status: "stopped", late: 0, underruns: 0, uncertaintyMs: null, errorMs: null};
    }

    async start() {
        if (this.context) return this.context.resume();
        let context;
        try {
            context = new this.AudioContext({latencyHint: outputBuffer});
            this.context = context;
            const resumed = context.resume();
            this.media.start(context);
            this.awake.start(this.media.stream);
            this.reader = new PcmReader(context.sampleRate);
            this.audioClock = new AudioClock(context, this.now);
            this.meter = new SoundMeter(context);
            this.makeInput();
            this.keepOutputOpen();
            this.resetLatency();
            this.lagsFrom = this.lags = null;
            this.resetClock();
            this.resuming = false;
            this.nextResume = this.now() + 500;
            this.contextState = context.state;
            this.contextChanged = false;
            context.onstatechange = () => { this.contextChanged = true; };
            this.state = {status: "starting", late: 0, underruns: 0, uncertaintyMs: null, errorMs: null};
            this.lastDelivery = null;
            this.breaks = 0;
            this.startsAt = this.now();
            this.requestDeadline = Infinity;
            this.setTracks();
            this.lastReport = -Infinity;
            this.lastTick = this.now();
            this.frozen = false;
            this.document?.addEventListener("visibilitychange", this.visibilityChanged);
            this.document?.addEventListener("freeze", this.freeze);
            this.document?.addEventListener("resume", this.thaw);
            this.telemetry.start(context);
            this.timer = setInterval(() => this.tick(), period);
            this.report("starting");
            await resumed;
        } catch (error) {
            if (this.context === context) this.stop();
            throw error;
        }
    }

    update(event) {
        const old = this.event;
        // One asked for before this page joined isn't for it.
        if (old && event.on && event.test && event.test.number !== old.test?.number) this.playTest(event.test.gain);
        this.event = event.on ? event : null;
        if (!event.on) {
            this.stop();
            return;
        }
        if (!this.context) return;
        const glides = event.glides && !event.calibrating && !old?.calibrating &&
            Math.abs(event.offsetMs - old?.offsetMs) <= glideMs;
        const sameClock = old?.revision === event.revision && Boolean(old?.anchor) === Boolean(event.anchor) &&
            (old?.offsetMs === event.offsetMs || glides);
        const promoted = sameClock && old?.next?.stream === event.stream &&
            this.tracks.find(track => track.stream === event.stream);
        if (!sameClock || old?.stream !== event.stream && !promoted) {
            this.telemetry.event("timeline", event.revision, event.anchor ? "playing" : "silent", event.offsetMs);
            this.startsAt = this.now();
            this.reset();
            this.setTracks();
            if (this.document?.hidden) this.tick();
            return;
        }
        if (old.offsetMs !== event.offsetMs) this.telemetry.event("glide", old.offsetMs, event.offsetMs);
        if (promoted) {
            this.telemetry.event("next-track");
            this.track = promoted;
        }
        this.updateTracks();
        if (this.document?.hidden) this.tick();
    }

    setTracks() {
        this.tracks = [];
        this.track = null;
        if (!this.event?.stream) return;
        this.track = {stream: this.event.stream, base: 0, end: Infinity};
        this.tracks.push(this.track);
        this.updateTracks();
    }

    updateTracks() {
        const {track, event, tracks} = this;
        if (!track) return;
        if (event.totalFrames !== undefined) track.end = track.base + event.totalFrames;
        const index = tracks.indexOf(track) + 1;
        const next = tracks[index];
        if (next && next.stream !== event.next?.stream) this.withdrawTracks(index);
        if (!event.next || !Number.isFinite(track.end)) return;
        if (!tracks[index]) {
            tracks.push({stream: event.next.stream, base: track.end, end: Infinity});
            if (this.playing?.finished) {
                this.playing.finished = false;
                const last = [...this.playing.sources.values()].at(-1);
                // The flight of PCM can continue if the next track became
                // known after the last buffer was queued.
                if (last?.tail && last.when + last.buffer.duration > this.context.currentTime) {
                    const now = this.context.currentTime;
                    last.tail.gain.cancelScheduledValues(Math.max(now, last.when));
                    last.tail.gain.setValueAtTime(1, Math.max(now, last.when));
                }
            }
        }
        if (event.next.totalFrames !== undefined)
            tracks[index].end = tracks[index].base + event.next.totalFrames;
    }

    withdrawTracks(index) {
        const withdrawn = this.tracks.splice(index);
        this.reader.truncate(withdrawn[0].base);
        if (withdrawn.includes(this.fetchingTrack)) {
            this.fetching?.abort();
            this.fetching = null;
            this.requestDeadline = Infinity;
        }
        this.nextFetch = 0;
        if (!this.playing) return;
        const {sources, branches} = this.playing;
        const now = this.context.currentTime;
        const until = now + fade;
        let first = null;
        for (const track of withdrawn) {
            const branch = branches.get(track);
            if (!branch) continue;
            branch.gain.setValueAtTime(1, now);
            branch.gain.linearRampToValueAtTime(0, until);
            for (const [source, item] of sources) {
                if (item.track !== track) continue;
                first ??= item;
                item.stop = item.when > now ? now : until;
                source.stop(item.stop);
            }
        }
        if (!first) return;
        const end = first.when > now ? first.when : until;
        this.playing.next = Math.round(end * this.context.sampleRate);
        this.playing.cursor = first.cursor;
        this.playing.finished = true;
    }

    trackAt(frame) {
        return this.tracks.find(track => frame < track.end && frame >= track.base);
    }

    setMediaTitle(title) {
        this.mediaTitle = title;
        this.media.update(this.state.status, title);
    }

    playTest(level = 1) {
        const {context} = this;
        if (!context) return;
        const start = context.currentTime + 0.05;
        const end = start + testSeconds;
        const output = gain(context, level);
        output.connect(context.destination);
        for (const [hz, after] of testNotes) {
            for (const [ratio, loudness, decay] of testModes) {
                const note = context.createOscillator();
                const shape = gain(context, 0);
                note.frequency.value = hz * ratio;
                shape.gain.setValueAtTime(0, start + after);
                shape.gain.linearRampToValueAtTime(loudness, start + after + 0.003);
                shape.gain.setTargetAtTime(0, start + after + 0.003, decay);
                note.connect(shape).connect(output);
                note.start(start + after);
                note.stop(end);
                if (hz === testNotes.at(-1)[0] && ratio === 1) note.onended = () => output.disconnect();
            }
        }
        const music = this.input.gain;
        music.cancelScheduledValues(0);
        music.setTargetAtTime(testMusic, start - 0.05, 0.03);
        music.setTargetAtTime(1, end - 0.4, 0.15);
        this.telemetry.event("test");
    }

    // Chrome closes the output after half a minute of pure silence, a pause of
    // the music that is, and a Bluetooth speaker comes back with another delay.
    keepOutputOpen() {
        const {context} = this;
        if (!context.createConstantSource) return;
        const hum = context.createConstantSource();
        hum.offset.value = inaudible;
        hum.connect(context.destination);
        hum.start();
    }

    makeInput() {
        this.input = gain(this.context, 1);
        this.input.connect(this.meter.input);
    }

    // All that the music goes through is made anew.
    rebuildOutput() {
        const value = param => Number(param.value?.toFixed(3));
        this.telemetry.event("muted", value(this.playing.bus.gain), value(this.input.gain), value(this.recipe.output.gain));
        this.stopPlaying();
        for (const {branch} of this.retired) branch.disconnect();
        this.retired = [];
        this.recipe.disconnect();
        this.recipe = null;
        this.input.disconnect();
        this.makeInput();
        this.meter.start();
    }

    stop() {
        const context = this.context;
        this.event = null;
        if (!context) return;
        this.telemetry.stop();
        clearInterval(this.timer);
        this.document?.removeEventListener("visibilitychange", this.visibilityChanged);
        this.document?.removeEventListener("freeze", this.freeze);
        this.document?.removeEventListener("resume", this.thaw);
        this.awake.stop();
        this.media.stop();
        this.probing?.abort();
        context.onstatechange = null;
        this.reset();
        this.lastDelivery = null;
        this.context = null;
        this.recipe = null;
        this.retired = [];
        // Let the fade finish before closing a running context.
        if (context.state === "running") {
            setTimeout(() => context.close().catch(() => {}), fade * 2000);
        } else {
            context.close().catch(() => {});
        }
        this.report("stopped");
    }

    report(status, errorMs = null) {
        const now = this.now();
        const old = this.state;
        const uncertaintyMs = status === "stopped" ? null : (this.clock?.state()?.uncertainty ?? null);
        this.state = {...old, status, uncertaintyMs, errorMs};
        if (status !== old.status) {
            this.telemetry.event("status", status);
            this.media.update(status, this.mediaTitle);
        }
        if (status !== old.status || now >= this.lastReport + 250) {
            this.lastReport = now;
            this.onState(this.state);
        }
    }

    measureLags(now) {
        const {context} = this;
        const stamp = context.getOutputTimestamp?.();
        // Counted from where the device's clock first ran.
        this.lagsFrom ??= now - context.currentTime * 1000;
        return this.lags = [
            now - context.currentTime * 1000 - this.lagsFrom,
            stamp?.contextTime > 0 ? stamp.performanceTime - stamp.contextTime * 1000 - this.lagsFrom : NaN,
            outputLatency(context),
        ];
    }

    // How things are now, for the player's log.
    describe() {
        const {context, audioClock, state} = this;
        const clock = this.clock?.state();
        const number = value => Number.isFinite(value) ? Number(value.toFixed(2)) : undefined;
        return {
            status: state.status,
            format: this.event?.format?.name,
            late: state.late,
            underruns: state.underruns,
            // The output's delay: the one in use, and what the browser says.
            latency: number(this.latency),
            reported: number(outputLatency(context)),
            stamped: number(this.latencyStamped),
            // The owner's or the microphone's, on top of that.
            correction: number(this.event?.offsetMs),
            // How far the sound handed over, and that heard, lag behind the
            // page's clock since joining: a stumble stays in them for good.
            rendered: number(this.lags?.[0]),
            heard: number(this.lags?.[1]),
            // How the audio device's clock runs against the page's, in millionths.
            audioPpm: number((audioClock.rate * 1000 - 1) * 1e6),
            clock: clock ? {
                offset: number(clock.offset), ppm: number(clock.driftPpm), rtt: number(clock.roundTrip),
                uncertainty: number(clock.uncertainty), age: number(clock.age),
            } : undefined,
            // The music's loudness as given to the browser, and on its way out.
            level: this.meter.levels ? Object.values(this.meter.levels).map(level => Number(level.toFixed(4))) : undefined,
            context: context.state,
            awake: this.awake.holding(),
            media: this.media.playing(),
        };
    }

    resetLatency() {
        this.latency = null;
        this.latencyStamp = null;
        this.latencyReported = null;
        this.latencySamples = [];
        this.latencyChange = null;
        this.latencyStamped = null;
        this.latencyLost = false;
        this.slipped = false;
        this.slipSince = null;
    }

    reset() {
        this.fetching?.abort();
        this.fetching = null;
        this.requestDeadline = Infinity;
        this.reader?.reset(0);
        this.nextFetch = 0;
        this.stopPlaying();
    }

    dropSound(first) {
        this.fetching?.abort();
        this.fetching = null;
        this.requestDeadline = Infinity;
        this.reader.reset(first);
    }

    // With the sound in hand kept, the next tick starts it anew at once.
    realign(error) {
        this.telemetry.event("realign", error);
        this.farSince = null;
        this.slipped = false;
        this.stopPlaying();
    }

    stopPlaying() {
        if (!this.playing) return;
        const {context} = this;
        const {bus, sources} = this.playing;
        const now = context.currentTime;
        const until = context.state === "running" ? now + fade : now;
        const param = bus.gain;
        param.cancelScheduledValues(now);
        param.setValueAtTime(clamp((now - this.playing.started) / fade, 0, 1), now);
        if (until > now) param.linearRampToValueAtTime(0, until);
        else param.setValueAtTime(0, now);
        for (const [source, item] of sources) {
            if ((item.stop ?? item.when + item.buffer.duration) > until)
                source.stop(until);
        }
        if (sources.size === 0) bus.disconnect();
        this.playing = null;
    }

    resetClock() {
        this.probing?.abort();
        this.probing = null;
        this.samples = 0;
        this.nextProbe = this.now();
        this.clock = new CommonClock(() => this.getTime(this.probing.signal), this.now);
    }

    reanchor() {
        this.reset();
        this.audioClock.reset();
        this.resetClock();
        this.lastTick = this.now();
    }

    async probe() {
        const {context, clock} = this;
        const request = new AbortController();
        this.probing = request;
        const timeout = setTimeout(() => request.abort(), 2000);
        request.signal.addEventListener("abort", () => clearTimeout(timeout), {once: true});
        try {
            // The first HTTP connection is commonly slower than subsequent
            // exchanges and should not set the clock's initial phase.
            if (this.samples === 0) await this.getTime(request.signal);
            // A hidden page may only get one timer per second. Finish its
            // startup burst in network callbacks rather than six timer ticks.
            do {
                if (this.probing !== request || request.signal.aborted) return;
                await clock.sample({settle: this.samples < 6});
                if (this.context !== context || this.clock !== clock) return;
                ++this.samples;
            } while (this.document?.hidden && this.samples < 6);
        } catch {
            // Retain the last estimate through a brief network interruption.
        } finally {
            clearTimeout(timeout);
            if (this.context === context && this.clock === clock) {
                this.probing = null;
                this.nextProbe = this.now() + (this.samples < 6 ? 35 : 1500);
            }
        }
    }

    bufferMs() {
        const {context, reader, event} = this;
        if (!context || !reader || !event?.anchor) return 0;
        const rate = framesPerMs * event.anchor.rate;
        if (this.playing) {
            const scheduledMs = Math.max(0, (this.playing.next / context.sampleRate - context.currentTime) * 1000);
            const unread = reader.chunks.length
                ? Math.max(0, reader.end - Math.max(this.playing.cursor, reader.chunks[0].first))
                : 0;
            return scheduledMs + unread / rate;
        }
        if (!reader.chunks.length) return 0;
        const from = Math.max(this.frameAt(context.currentTime), reader.chunks[0].first);
        return Math.max(0, reader.end - from) / rate;
    }

    async fetchSound(first, end) {
        const {reader, event} = this;
        if (first >= end || this.fetching || this.now() < this.nextFetch) return;
        const track = this.trackAt(first);
        if (!track) return;
        const format = event.format ?? defaultFormat;
        const compressed = format.chunk > 0;
        const local = first - track.base;
        const from = compressed ? Math.floor(local / format.chunk) * format.chunk : local;
        const frames = compressed ? undefined : Math.min(pcmMaxFrames, end - first, track.end - first);
        const buffered = this.bufferMs();
        const report = {
            ...(this.lastDelivery ?? {}),
            buffer: Math.round(buffered),
            misses: this.breaks,
        };
        this.lastDelivery = null;
        const request = new AbortController();
        this.fetching = request;
        this.fetchingTrack = track;
        this.requestEnd = compressed ? track.base + from + format.chunk : first + frames;
        const sent = this.now();
        // Checked by tick().
        this.requestDeadline = sent + clamp(buffered - retryMarginMs, minTimeoutMs, maxTimeoutMs);
        let wait = 0;
        let received = false;
        let arrived = null;
        let byteLength = 0;
        try {
            const response = await this.getSound(
                {stream: track.stream, format: format.name, from, frames, report},
                request.signal,
            );
            arrived = this.now();
            if (this.fetching !== request) return;
            this.requestDeadline = Infinity;
            this.telemetry.fetched(arrived - sent, buffered);
            const {bytes, frames: gotFrames} = response;
            byteLength = bytes.byteLength;
            if (compressed) {
                if (!Number.isInteger(gotFrames) || gotFrames < 0 || gotFrames > format.chunk) {
                    throw new Error("Invalid sound header");
                }
                if (gotFrames === 0) {
                    if (byteLength > 0) throw new Error("Unexpected sound body");
                    wait = 40;
                    return;
                }
                if (byteLength === 0) throw new Error("Empty sound response");
                const decoded = await this.decoder.decode(bytes);
                this.telemetry.decoded(this.now() - arrived, gotFrames / framesPerMs);
                if (this.fetching !== request) return;
                if (decoded.sampleRate !== pcmRate || decoded.numberOfChannels !== 2 ||
                        decoded.length < format.lead + gotFrames) {
                    throw new Error("Invalid decoded sound");
                }
                const skip = local - from;
                const usable = Math.min(gotFrames - skip, track.end - first);
                if (usable > 0) {
                    reader.appendChannels(
                        decoded.getChannelData(0),
                        decoded.getChannelData(1),
                        format.lead + skip,
                        usable,
                    );
                    received = true;
                }
                this.lastDelivery = {took: Math.max(0, Math.round(arrived - sent)), got: gotFrames, size: byteLength};
                if (gotFrames < format.chunk) {
                    track.end = Math.min(track.end, track.base + from + gotFrames);
                    if (!this.trackAt(reader.end)) wait = 40;
                }
            } else {
                if (byteLength % 4 || byteLength > frames * 4) throw new Error("Invalid PCM response");
                if (byteLength === 0) {
                    wait = 40;
                    return;
                }
                reader.append(bytes);
                received = true;
                const got = byteLength / 4;
                this.lastDelivery = {took: Math.max(0, Math.round(arrived - sent)), got, size: byteLength};
                if (got < frames) wait = 40;
            }
        } catch (error) {
            if (this.fetching === request) {
                this.telemetry.event("fetch-failed", String(error?.message ?? error).slice(0, 80), this.now() - sent);
                const ended = arrived ?? this.now();
                this.lastDelivery = {took: Math.max(0, Math.round(ended - sent)), got: 0, size: byteLength};
            }
            wait = 180;
        } finally {
            if (this.fetching === request) {
                this.fetching = null;
                this.requestDeadline = Infinity;
                this.nextFetch = this.now() + wait;
                // Fill several seconds through successive replies without
                // paying a whole throttled timer interval for each request.
                if (received && this.document?.hidden) this.tick();
            }
        }
    }

    updateRecipe(now, recipe) {
        this.retired = this.retired.filter(({until, branch}) => {
            if (until > now) return true;
            branch.disconnect();
            return false;
        });
        const key = recipeKey(recipe);
        if (key === this.recipe?.key || now < this.recipe?.readyAt) return;
        const previous = this.recipe;
        this.recipe = {key, ...makeRecipe(this.context, this.input, recipe, previous ? 0 : 1, this.meter.output)};
        if (!previous) return;
        // Fill the new delay line and let its filters settle before blending.
        const start = now + fade + Math.max(0, recipe.delayMs) / 1000;
        const until = start + fade;
        this.recipe.output.gain.setValueAtTime(0, start);
        this.recipe.output.gain.linearRampToValueAtTime(1, until);
        previous.output.gain.setValueAtTime(1, start);
        previous.output.gain.linearRampToValueAtTime(0, until);
        this.recipe.readyAt = until;
        this.retired.push({until, branch: previous});
    }

    // By the player's clock, as far as the browser knows of its output.
    heardAt(audioTime) {
        return this.clock.toServer(this.audioClock.toLocal(audioTime) + this.latency);
    }

    frameAt(audioTime) {
        const {anchor, offsetMs, recipe} = this.event;
        const heard = this.heardAt(audioTime);
        return (this.track?.base ?? 0) + anchor.frame + (heard - anchor.time - offsetMs - Math.min(recipe.delayMs, 0)) * framesPerMs * anchor.rate;
    }

    // By a stamp, the delay follows from the clock's present estimate of what
    // was rendered then. That estimate is an average over seconds and lags
    // behind a jump, but this way its error cancels out in frameAt().
    stampLatency({performanceTime, contextTime}) {
        return (this.audioClock.at(performanceTime) - contextTime) * 1000;
    }

    updateLatency(now) {
        const {context, latencySamples: samples} = this;
        const reported = outputLatency(context);
        const stamp = context.getOutputTimestamp?.();
        this.latencyStamped = stamp?.contextTime > 0 && stamp.performanceTime > 0 ? this.stampLatency(stamp) : null;
        if (reported > maxLatencyMs) return this.loseLatency(reported);
        this.latencyLost = false;
        let measured = null;
        if (context.outputLatency > 0 && stamp?.contextTime > 0 && stamp.performanceTime > 0 &&
                Math.abs(now - stamp.performanceTime) < 150) {
            const {performanceTime, contextTime} = stamp;
            const difference = this.stampLatency(stamp);
            // Both browser measurements should agree within a render buffer.
            // This rejects stale or implausible presentation timestamps while
            // allowing them to refine Chromium's 8 ms outputLatency bins.
            const tolerance = Math.max(12, (context.baseLatency ?? 0) * 1000);
            if (difference >= 0 && Math.abs(difference - reported) <= tolerance) measured = {performanceTime, contextTime};
        }
        samples.push({at: now, reported, measured});
        const hidden = this.document?.hidden;
        while (samples[0].at < now - (hidden ? 3500 : latencyWindowMs)) samples.shift();
        if (this.latencyStamp) this.latency = this.stampLatency(this.latencyStamp);
        this.noticeSlip();
        this.rememberLatency();
        if (samples.length < (hidden ? 3 : 10)) return;

        const observed = samples.filter(sample => sample.measured !== null)
            .map(({measured}) => ({stamp: measured, value: this.stampLatency(measured)}));
        const fine = observed.length >= samples.length * 0.75;
        const coarse = samples.map(sample => sample.reported).sort((a, b) => a - b);
        const typicalReported = coarse[Math.floor(coarse.length / 4)];
        const {stamp: latencyStamp, value: latency} = fine
            ? observed.sort((a, b) => a.value - b.value)[Math.floor(observed.length / 2)]
            : {stamp: null, value: typicalReported};
        if (this.latency === null) {
            Object.assign(this, {latency, latencyStamp});
            this.latencyReported = typicalReported;
            return;
        }
        // Still on its way somewhere: a timer that stood still can make such a
        // reading look settled.
        if (!fine && coarse.at(-1) - coarse[0] > outputChangeMs) return;
        const change = Math.abs(latency - this.latency);
        if (change < (fine ? 1.5 : 12)) {
            this.latencyChange = null;
            // At first there may have been no stamps yet.
            if (fine && !this.latencyStamp) Object.assign(this, {latency, latencyStamp});
        } else if (!this.latencyChange || Math.abs(latency - this.latencyChange.value) >= (fine ? 6 : 12)) {
            this.latencyChange = {value: latency, since: now};
        } else if (now - this.latencyChange.since >= (fine ? 260 : 500)) {
            const deviceChange = Math.abs(typicalReported - this.latencyReported);
            this.telemetry.event("latency", this.latency, latency);
            Object.assign(this, {latency, latencyStamp});
            this.latencyReported = typicalReported;
            this.latencyChange = null;
            // Presentation timestamps and a couple of reported latency bins
            // can wander without a device change. Slew those estimates; only
            // restart for a large jump corroborated by the reported latency.
            if (change >= outputChangeMs && deviceChange >= outputChangeMs) this.reset();
        }
    }

    // The browser talks nonsense, so go by what was measured before.
    loseLatency(reported) {
        if (this.latencyLost) return;
        this.latencyLost = true;
        this.telemetry.event("latency-lost", this.latency, reported);
        // A coarse one, from before the nonsense, is worth less than a measured one.
        const latency = this.latencyStamp ? this.stampLatency(this.latencyStamp)
            : this.knownLatency ?? this.latency ?? usualLatencyMs;
        // An old stamp would drift with the clock's rate.
        Object.assign(this, {latency, latencyStamp: null, latencySamples: [], latencyChange: null});
    }

    rememberLatency() {
        if (!this.latencyStamp || Math.abs(this.latency - (this.knownLatency ?? -Infinity)) < latencyNewsMs) return;
        this.knownLatency = this.latency;
        this.onLatency(Math.round(this.latency));
    }

    // The window's median takes a second to follow a jump, so look at the
    // latest readings alone.
    noticeSlip() {
        const recent = this.latencySamples.slice(-slipReadings);
        if (!this.latencyStamp || recent.length < slipReadings || recent.some(({measured}) => measured === null)) return;
        const values = recent.map(({measured}) => this.stampLatency(measured)).sort((a, b) => a - b);
        const median = values[slipReadings / 2];
        if (Math.abs(median - this.latency) < slipMs) this.slipSince = null;
        if (values[0] < this.latency + slipMs && values.at(-1) > this.latency - slipMs) return;
        this.slipSince ??= recent[0].at;
        if (recent.at(-1).at - this.slipSince < slipLastsMs) return;
        // Not settled yet: the output may still be catching up.
        if (values.at(-1) - values[0] > slipMs) return;
        this.slipSince = null;
        this.telemetry.event("slip", this.latency, median);
        this.latencySamples = recent;
        this.latencyStamp = recent.find(({measured}) => this.stampLatency(measured) === median).measured;
        this.latency = median;
        this.latencyChange = null;
        this.slipped = true;
    }

    tick() {
        if (!this.context || this.frozen) return;
        const now = this.now();
        const sinceLast = now - this.lastTick;
        if (sinceLast > (this.document?.hidden ? hiddenLateTickMs : lateTickMs))
            this.telemetry.event("late-timer", sinceLast);
        this.advance(now);
        this.telemetry.ticked(sinceLast, this.now() - now, this.state.errorMs);
    }

    advance(now) {
        const {context} = this;
        const hidden = this.document?.hidden;
        if (now - this.lastTick > thawMs) this.reanchor();
        this.lastTick = now;
        if (this.contextChanged || context.state !== this.contextState) {
            this.contextChanged = false;
            this.contextState = context.state;
            this.telemetry.event("context", context.state);
            this.reset();
            this.audioClock.reset();
            this.resetLatency();
            if (context.state === "running" && this.samples >= 6) this.resetClock();
        }
        if (!this.probing && now >= this.nextProbe) void this.probe();
        if (context.state !== "running") {
            // Safari can report "interrupted" when the page is backgrounded.
            if (now >= this.nextResume && !this.resuming && context.state !== "closed") {
                this.nextResume = now + 750;
                this.resuming = true;
                void context.resume().catch(() => {}).finally(() => {
                    if (this.context === context) this.resuming = false;
                });
            }
            this.report("waiting");
            return;
        }
        if (!this.audioClock.sample()) {
            this.telemetry.event("audio-jump");
            this.reset();
            this.resetClock();
        }
        if (!this.audioClock.started) return this.report(this.event ? "waiting" : "starting");
        this.updateLatency(now);
        this.telemetry.clocks(...this.measureLags(now));
        if (!this.event) return this.report("starting");
        const {stream, anchor, recipe} = this.event;
        const totalFrames = this.tracks.at(-1)?.end ?? Infinity;
        if (recipe) this.updateRecipe(context.currentTime, recipe);
        if (!stream || !anchor) return this.report("silent");
        if (this.playing && this.meter.muted(now, this.playing.sources.values())) {
            this.rebuildOutput();
            return this.report("waiting");
        }
        if (this.samples < 6 || this.latency === null || now - this.clock.model.local > (hidden ? hiddenClockMs : staleClockMs)) {
            if (this.playing) this.telemetry.event("clock-lost");
            this.reset();
            return this.report("waiting");
        }

        const rate = context.sampleRate;
        const current = context.currentTime;
        const safe = Math.ceil((current + lead) * rate);
        const target = this.frameAt(safe / rate);
        const nominal = (this.frameAt(safe / rate + 1) - target) / rate;
        if (this.playing && this.playing.next < (current + fade + period / 1000) * rate &&
                !this.playing.finished) {
            ++this.state.underruns;
            this.noteBreak(now);
            this.telemetry.event("underrun", this.bufferMs());
            this.reset();
        }
        if (target >= totalFrames && !this.playing) return this.report("silent");
        const first = this.playing?.cursor ?? Math.max(0, target);
        const needed = Math.max(this.tracks[0]?.base ?? 0, PcmReader.firstNeeded(first));
        while (this.tracks[0] !== this.track && this.tracks[0]?.end <= needed - historyFrames) this.tracks.shift();
        const {reader} = this;
        if (this.fetching && now >= this.requestDeadline) {
            this.requestDeadline = Infinity;
            this.fetching.abort();
        }
        // Further back than what is kept.
        if (reader.chunks[0]?.first > needed) this.dropSound(needed);
        const requestMissed = !this.fetching || this.requestEnd <= needed;
        // During backoff there is no replacement request to start. Count
        // the catch-up once, when advancing the fetch cursor for that retry.
        if (requestMissed && now >= this.nextFetch &&
                (reader.end < needed || reader.chunks.length === 0 && reader.end !== needed)) {
            if (reader.end > 0 && reader.end < needed) {
                ++this.state.late;
                this.noteBreak(now);
                this.telemetry.event("late-sound");
            }
            this.dropSound(needed);
        }
        const aheadFrames = fetchAhead(this.event, hidden);
        const fetchEnd = hidden ? Math.max(0, target) + aheadFrames : first + aheadFrames;
        if (!hidden || reader.end < fetchEnd - pcmRate) {
            void this.fetchSound(reader.end, Math.min(totalFrames, Math.ceil(fetchEnd)));
        }

        let next = this.playing?.next ?? safe + Math.max(0, Math.ceil(-target / nominal));
        let cursor = this.playing?.cursor ?? Math.max(0, this.frameAt(next / rate));
        const error = (cursor - this.frameAt(next / rate)) / (framesPerMs * anchor.rate);
        const jump = this.event.calibrating ? calibratingJumpMs : jumpMs;
        if (this.playing && this.slipped && Math.abs(error) >= jump) {
            this.realign(error);
            return this.report("waiting");
        }
        this.slipped = false;
        if (!this.playing || Math.abs(error) < jump) {
            this.farSince = null;
        } else if (now - (this.farSince ??= now) > jumpAfterMs) {
            this.realign(error);
            return this.report("waiting");
        }
        const step = nominal * (1 - clamp(error / 3500, -0.004, 0.004));
        const until = Math.ceil((current + (hidden ? hiddenHorizon : horizon)) * rate);
        const framesPerBlock = Math.round((hidden ? hiddenBlock : block) * rate);
        const enough = Math.ceil((current + (hidden ? hiddenAtLeast : horizon)) * rate);
        const pauseAt = this.now() + renderBudgetMs;
        while (next < until && !this.playing?.finished && (next < enough || this.now() < pauseAt)) {
            const track = this.trackAt(cursor);
            if (!track) break;
            const available = Math.min(track.end, reader.available(totalFrames));
            const length = Math.min(framesPerBlock, Math.ceil((available - cursor) / step));
            const atBorder = available === track.end && cursor + length * step >= track.end;
            const last = atBorder && track.end === totalFrames;
            if (length <= 0 || (!atBorder && length < framesPerBlock)) break;
            if (!this.playing) this.begin(next / rate);
            const when = next / rate;
            const buffer = context.createBuffer(2, length, rate);
            const from = cursor;
            // Before it's scheduled: Firefox takes the sound at start(), and
            // what is written later is never heard.
            cursor = reader.render(buffer, from, step);
            this.schedule(buffer, when, last, track, from);
            if (this.event.tellsPace) this.pace.add(when, track.stream, from - track.base);
            next += length;
            Object.assign(this.playing, {next, cursor, finished: last});
            reader.discard(cursor - historyFrames);
        }
        if (this.playing?.finished && current >= this.playing.next / rate) {
            this.reset();
            return this.report("silent");
        }
        if (this.playing && this.event.tellsPace)
            this.pace.tell(now, current, time => this.heardAt(time));
        this.report(this.playing ? "playing" : "waiting", this.playing ? error : null);
    }

    // What the owner is told of: the sound that was playing broke off.
    noteBreak(now) {
        if (!this.event.calibrating && now - this.startsAt > settlingMs) ++this.breaks;
    }

    begin(when) {
        this.pace.begin();
        const bus = gain(this.context, 0);
        bus.connect(this.input);
        bus.gain.setValueAtTime(0, when);
        bus.gain.linearRampToValueAtTime(1, when + fade);
        this.playing = {bus, sources: new Map(), branches: new Map(), started: when};
    }

    schedule(buffer, when, last, track, cursor) {
        const {bus, sources, branches} = this.playing;
        let branch = branches.get(track);
        if (!branch) {
            branch = gain(this.context, 1);
            branch.connect(bus);
            branches.set(track, branch);
        }
        const source = this.context.createBufferSource();
        source.buffer = buffer;
        // Give only the final buffer its own fade. It may be short enough
        // to overlap the segment's fade-in, and both envelopes must apply.
        const tail = last ? gain(this.context, 1) : null;
        if (tail) {
            const end = when + buffer.duration;
            tail.gain.setValueAtTime(1, Math.max(when, end - fade));
            tail.gain.linearRampToValueAtTime(0, end);
            source.connect(tail).connect(branch);
        } else {
            source.connect(branch);
        }
        sources.set(source, {when, buffer, track, cursor, tail, peak: SoundMeter.peak(buffer)});
        source.onended = () => {
            source.disconnect();
            tail?.disconnect();
            sources.delete(source);
            if (![...sources.values()].some(item => item.track === track)) {
                branch.disconnect();
                branches.delete(track);
            }
            if (this.playing?.bus !== bus) {
                if (sources.size === 0) bus.disconnect();
            } else if (this.document?.hidden) {
                // Audio completion is a push event and also keeps PCM moving
                // if the browser throttles the window timers.
                this.tick();
            }
        };
        source.start(when);
    }
}
