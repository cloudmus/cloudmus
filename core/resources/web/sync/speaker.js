import {Awake, SpeakerMedia} from "./awake.js";
import {AudioClock, CommonClock} from "./clock.js";
import {pcmRate, PcmReader} from "./pcm.js";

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
const ahead = 2 * pcmRate;
const hiddenHorizon = 3.2;
const hiddenBlock = 0.160;
const hiddenAhead = 5 * pcmRate;
// An error above this is put right by starting anew: slewing would take
// longer than the short gap is worth.
const jumpMs = 30;
const jumpAfterMs = 1000;
// Bluetooth's reported latency wanders by some 50 ms on an old phone. More
// than that is another output, worth starting anew at once.
const outputChangeMs = 60;
const latencyWindowMs = 2000;
const staleClockMs = 15000;
const hiddenClockMs = 75000;
const thawMs = 8000;
const clamp = (value, min, max) => Math.max(min, Math.min(max, value));

function gain(context, value) {
    const node = context.createGain();
    node.gain.value = value;
    return node;
}

function makeRecipe(context, input, recipe, level) {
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

// getTime(signal) returns parsed JSON; getSound(stream, from, frames, signal)
// returns an ArrayBuffer. The caller owns membership and delivers SSE payloads
// through update(). A new start() belongs inside the user's tap handler.
export class Speaker {
    constructor({
        getTime, getSound, now = () => performance.now(),
        AudioContext = globalThis.AudioContext || globalThis.webkitAudioContext,
        onState = () => {}, onMediaAction,
        document = globalThis.document, navigator = globalThis.navigator,
    }) {
        Object.assign(this, {getTime, getSound, now, AudioContext, onState, document});
        this.awake = new Awake({document, wakeLock: navigator?.wakeLock});
        this.media = new SpeakerMedia(document, navigator, onMediaAction);
        this.visibilityChanged = () => {
            this.tick();
            if (!this.document.hidden) this.media.update(this.state.status, this.mediaTitle);
        };
        this.freeze = () => { this.frozen = true; };
        this.thaw = () => {
            if (!this.context) return;
            this.frozen = false;
            this.reanchor();
            this.tick();
        };
        this.retired = [];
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
            this.input = gain(context, 1);
            this.latency = null;
            this.latencyReported = null;
            this.latencySamples = [];
            this.latencyChange = null;
            this.resetClock();
            this.resuming = false;
            this.nextResume = this.now() + 500;
            this.contextState = context.state;
            this.contextChanged = false;
            context.onstatechange = () => { this.contextChanged = true; };
            this.state = {status: "starting", late: 0, underruns: 0, uncertaintyMs: null, errorMs: null};
            this.lastReport = -Infinity;
            this.lastTick = this.now();
            this.frozen = false;
            this.document?.addEventListener("visibilitychange", this.visibilityChanged);
            this.document?.addEventListener("freeze", this.freeze);
            this.document?.addEventListener("resume", this.thaw);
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
        this.event = event.on ? event : null;
        if (!event.on) {
            this.stop();
            return;
        }
        if (!this.context) return;
        if (old?.stream !== event.stream || old?.revision !== event.revision ||
                Boolean(old?.anchor) !== Boolean(event.anchor) || old?.offsetMs !== event.offsetMs) {
            this.reset();
            if (this.document?.hidden) this.tick();
        }
    }

    setMediaTitle(title) {
        this.mediaTitle = title;
        this.media.update(this.state.status, title);
    }

    stop() {
        const context = this.context;
        this.event = null;
        if (!context) return;
        clearInterval(this.timer);
        this.document?.removeEventListener("visibilitychange", this.visibilityChanged);
        this.document?.removeEventListener("freeze", this.freeze);
        this.document?.removeEventListener("resume", this.thaw);
        this.awake.stop();
        this.media.stop();
        this.probing?.abort();
        context.onstatechange = null;
        this.reset();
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
        if (status !== old.status) this.media.update(status, this.mediaTitle);
        if (status !== old.status || now >= this.lastReport + 250) {
            this.lastReport = now;
            this.onState(this.state);
        }
    }

    reset() {
        this.fetching?.abort();
        this.fetching = null;
        this.reader?.reset(0);
        this.nextFetch = 0;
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
        for (const source of sources) source.stop(until);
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

    async fetchPcm(first, end) {
        const {reader, event} = this;
        if (first >= end || this.fetching || this.now() < this.nextFetch) return;
        const request = new AbortController();
        const frames = Math.min(pcmRate, end - first);
        this.fetching = request;
        this.requestEnd = first + frames;
        const timeout = setTimeout(() => request.abort(), 2000);
        request.signal.addEventListener("abort", () => clearTimeout(timeout), {once: true});
        let wait = 0;
        let received = false;
        try {
            const bytes = await this.getSound(event.stream, first, frames, request.signal);
            if (this.fetching !== request) return;
            if (bytes.byteLength % 4 || bytes.byteLength > frames * 4) throw new Error("Invalid PCM response");
            reader.append(bytes);
            received = bytes.byteLength > 0;
            if (bytes.byteLength < frames * 4) wait = 40;
        } catch {
            wait = 180;
        } finally {
            clearTimeout(timeout);
            if (this.fetching === request) {
                this.fetching = null;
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
        this.recipe = {key, ...makeRecipe(this.context, this.input, recipe, previous ? 0 : 1)};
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

    frameAt(audioTime) {
        const {anchor, offsetMs, recipe} = this.event;
        const heard = this.clock.toServer(this.audioClock.toLocal(audioTime) + this.latency);
        return anchor.frame + (heard - anchor.time - offsetMs - Math.min(recipe.delayMs, 0)) * framesPerMs * anchor.rate;
    }

    updateLatency(now) {
        const {context, latencySamples: samples} = this;
        const reported = outputLatency(context);
        const stamp = context.getOutputTimestamp?.();
        let measured = null;
        if (context.outputLatency > 0 && stamp?.contextTime > 0 && stamp.performanceTime > 0 &&
                Math.abs(now - stamp.performanceTime) < 150) {
            const difference = (this.audioClock.at(stamp.performanceTime) - stamp.contextTime) * 1000;
            // Both browser measurements should agree within a render buffer.
            // This rejects stale or implausible presentation timestamps while
            // allowing them to refine Chromium's 8 ms outputLatency bins.
            const tolerance = Math.max(12, (context.baseLatency ?? 0) * 1000);
            if (difference >= 0 && Math.abs(difference - reported) <= tolerance) measured = difference;
        }
        samples.push({at: now, reported, measured});
        const hidden = this.document?.hidden;
        while (samples[0].at < now - (hidden ? 3500 : latencyWindowMs)) samples.shift();
        if (samples.length < (hidden ? 3 : 10)) return;

        const observed = samples.map(sample => sample.measured).filter(value => value !== null);
        const fine = observed.length >= samples.length * 0.75;
        const coarse = samples.map(sample => sample.reported).sort((a, b) => a - b);
        const typicalReported = coarse[Math.floor(coarse.length / 4)];
        const latency = fine ? observed.sort((a, b) => a - b)[Math.floor(observed.length / 2)] : typicalReported;
        if (this.latency === null) {
            this.latency = latency;
            this.latencyReported = typicalReported;
            return;
        }
        const change = Math.abs(latency - this.latency);
        if (change < (fine ? 1.5 : 12)) {
            this.latencyChange = null;
        } else if (!this.latencyChange || Math.abs(latency - this.latencyChange.value) >= (fine ? 6 : 12)) {
            this.latencyChange = {value: latency, since: now};
        } else if (now - this.latencyChange.since >= (fine ? 260 : 500)) {
            const deviceChange = Math.abs(typicalReported - this.latencyReported);
            this.latency = latency;
            this.latencyReported = typicalReported;
            this.latencyChange = null;
            // Presentation timestamps and a couple of reported latency bins
            // can wander without a device change. Slew those estimates; only
            // restart for a large jump corroborated by the reported latency.
            if (change >= outputChangeMs && deviceChange >= outputChangeMs) this.reset();
        }
    }

    tick() {
        const {context} = this;
        if (!context || this.frozen) return;
        const now = this.now();
        const hidden = this.document?.hidden;
        if (now - this.lastTick > thawMs) this.reanchor();
        this.lastTick = now;
        if (this.contextChanged || context.state !== this.contextState) {
            this.contextChanged = false;
            this.contextState = context.state;
            this.reset();
            this.audioClock.reset();
            this.latency = null;
            this.latencyReported = null;
            this.latencySamples = [];
            this.latencyChange = null;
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
            this.reset();
            this.resetClock();
        }
        if (!this.audioClock.started) return this.report(this.event ? "waiting" : "starting");
        this.updateLatency(now);
        if (!this.event) return this.report("starting");
        const {stream, anchor, recipe, totalFrames = Infinity} = this.event;
        if (recipe) this.updateRecipe(context.currentTime, recipe);
        if (!stream || !anchor) return this.report("silent");
        if (this.samples < 6 || this.latency === null || now - this.clock.model.local > (hidden ? hiddenClockMs : staleClockMs)) {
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
            this.reset();
        }
        if (target >= totalFrames && !this.playing) return this.report("silent");
        const first = this.playing?.cursor ?? Math.max(0, target);
        const needed = PcmReader.firstNeeded(first);
        const {reader} = this;
        const requestMissed = !this.fetching || this.requestEnd <= needed;
        // During backoff there is no replacement request to start. Count
        // the catch-up once, when advancing the fetch cursor for that retry.
        if (requestMissed && now >= this.nextFetch &&
                (reader.end < needed || reader.chunks.length === 0 && reader.end !== needed)) {
            if (reader.end > 0 && reader.end < needed) ++this.state.late;
            this.fetching?.abort();
            this.fetching = null;
            reader.reset(needed);
        }
        const fetchEnd = hidden ? Math.max(0, target) + hiddenAhead : first + ahead;
        if (!hidden || reader.end < fetchEnd - pcmRate) {
            void this.fetchPcm(reader.end, Math.min(totalFrames, Math.ceil(fetchEnd)));
        }

        let next = this.playing?.next ?? safe + Math.max(0, Math.ceil(-target / nominal));
        let cursor = this.playing?.cursor ?? Math.max(0, this.frameAt(next / rate));
        const error = (cursor - this.frameAt(next / rate)) / (framesPerMs * anchor.rate);
        if (!this.playing || Math.abs(error) < jumpMs) {
            this.farSince = null;
        } else if (now - (this.farSince ??= now) > jumpAfterMs) {
            this.farSince = null;
            this.reset();
            return this.report("waiting");
        }
        const step = nominal * (1 - clamp(error / 3500, -0.004, 0.004));
        const until = Math.ceil((current + (hidden ? hiddenHorizon : horizon)) * rate);
        const framesPerBlock = Math.round((hidden ? hiddenBlock : block) * rate);
        while (next < until && !this.playing?.finished) {
            const available = reader.available(totalFrames);
            const length = Math.min(framesPerBlock, Math.ceil((available - cursor) / step));
            const last = available === totalFrames && cursor + length * step >= totalFrames;
            if (length <= 0 || (!last && length < framesPerBlock)) break;
            if (!this.playing) this.begin(next / rate);
            const when = next / rate;
            const buffer = context.createBuffer(2, length, rate);
            cursor = reader.render(buffer, cursor, step);
            this.schedule(buffer, when, last);
            next += length;
            Object.assign(this.playing, {next, cursor, finished: last});
            reader.discard(cursor);
        }
        if (this.playing?.finished && current >= this.playing.next / rate) {
            this.reset();
            return this.report("silent");
        }
        this.report(this.playing ? "playing" : "waiting", this.playing ? error : null);
    }

    begin(when) {
        const bus = gain(this.context, 0);
        bus.connect(this.input);
        bus.gain.setValueAtTime(0, when);
        bus.gain.linearRampToValueAtTime(1, when + fade);
        this.playing = {bus, sources: new Set(), started: when};
    }

    schedule(buffer, when, last) {
        const {bus, sources} = this.playing;
        const source = this.context.createBufferSource();
        source.buffer = buffer;
        // Give only the final buffer its own fade. It may be short enough
        // to overlap the segment's fade-in, and both envelopes must apply.
        const tail = last ? gain(this.context, 1) : null;
        if (tail) {
            const end = when + buffer.duration;
            tail.gain.setValueAtTime(1, Math.max(when, end - fade));
            tail.gain.linearRampToValueAtTime(0, end);
            source.connect(tail).connect(bus);
        } else {
            source.connect(bus);
        }
        sources.add(source);
        source.onended = () => {
            source.disconnect();
            tail?.disconnect();
            sources.delete(source);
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
