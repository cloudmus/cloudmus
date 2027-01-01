// What a speaker's page tells the player for its log, to find out afterwards
// why the sound went out of step: how long decoding takes, how late the timers
// are, and what happened to the page (docs/web-remote.md). A browser doesn't
// tell how busy the processor is, but late timers and slow decoding do.
const intervalMs = 10000;
const eventDelayMs = 1000;
// Events come in bursts, and a report must not be a load of its own.
const minIntervalMs = 5000;
const maxEvents = 40;
// Around what makes an output stumble its clocks are kept closely, from a
// little before: whether they came back or stayed shifted tells where the
// sound went out of step.
const traceStepMs = 200;
const traceBeforeMs = 3000;
const traceAfterMs = 8000;
const maxTrace = 60;
const traced = new Set(["hidden", "visible", "thaw", "slip", "underrun", "audio-jump", "late-timer", "latency-lost"]);

function round(value, digits = 1) {
    return Number.isFinite(value) ? Number(value.toFixed(digits)) : undefined;
}

class Summary {
    count = 0;
    total = 0;
    min = Infinity;
    max = -Infinity;

    add(value) {
        ++this.count;
        this.total += value;
        this.min = Math.min(this.min, value);
        this.max = Math.max(this.max, value);
    }

    toJSON() {
        return this.count ? {
            n: this.count, min: round(this.min), avg: round(this.total / this.count), max: round(this.max),
        } : undefined;
    }
}

export class Telemetry {
    // send(report) returns a promise. describe() tells how things are at that moment.
    constructor({send, describe, now, document, navigator}) {
        Object.assign(this, {send, describe, now, document, navigator});
        this.connectionChanged = event => this.event(event.type);
    }

    start(context) {
        if (!this.send) return;
        this.running = true;
        this.sequence = 0;
        this.events = [];
        this.dropped = 0;
        this.sending = false;
        this.recent = [];
        this.trace = [];
        this.traceUntil = -Infinity;
        this.device = {
            agent: this.navigator?.userAgent,
            cores: this.navigator?.hardwareConcurrency,
            memoryGb: this.navigator?.deviceMemory,
            rate: context.sampleRate,
        };
        this.clear();
        this.earliest = this.due = this.now() + eventDelayMs;
        for (const type of ["online", "offline"])
            this.document?.defaultView?.addEventListener(type, this.connectionChanged);
    }

    stop() {
        if (!this.running) return;
        void this.flush();
        this.running = false;
        for (const type of ["online", "offline"])
            this.document?.defaultView?.removeEventListener(type, this.connectionChanged);
    }

    clear() {
        this.since = this.now();
        this.decoding = new Summary();
        this.decodedMs = 0;
        this.fetching = new Summary();
        this.ticks = new Summary();
        this.busyMs = 0;
        this.error = new Summary();
        this.buffer = new Summary();
    }

    event(name, ...values) {
        if (!this.running) return;
        if (traced.has(name)) {
            if (this.now() >= this.traceUntil) this.trace.push(...this.recent);
            this.recent = [];
            this.traceUntil = this.now() + traceAfterMs;
        }
        this.events.push({at: this.now(), name, values: values.map(value =>
            typeof value === "number" ? round(value) ?? null : value)});
        this.trimEvents();
        this.due = Math.min(this.due, Math.max(this.earliest, this.now() + eventDelayMs));
    }

    // The latest ones tell the most.
    trimEvents() {
        const extra = this.events.length - maxEvents;
        if (extra <= 0) return;
        this.events.splice(0, extra);
        this.dropped += extra;
    }

    decoded(tookMs, soundMs) {
        if (!this.running) return;
        this.decoding.add(tookMs);
        this.decodedMs += soundMs;
    }

    fetched(tookMs, bufferedMs) {
        if (!this.running) return;
        this.fetching.add(tookMs);
        this.buffer.add(bufferedMs);
    }

    ticked(sinceLastMs, tookMs, errorMs) {
        if (!this.running) return;
        this.ticks.add(sinceLastMs);
        this.busyMs += tookMs;
        if (errorMs !== null) this.error.add(errorMs);
        if (this.now() >= this.due) void this.flush();
    }

    // How far the output's clocks lag behind the page's.
    clocks(...lags) {
        if (!this.running) return;
        const now = this.now();
        if (now - this.lastTrace < traceStepMs) return;
        this.lastTrace = now;
        const into = now < this.traceUntil ? this.trace : this.recent;
        into.push({at: now, lags});
        while (this.recent[0]?.at < now - traceBeforeMs) this.recent.shift();
        if (this.trace.length > maxTrace) this.trace.splice(0, this.trace.length - maxTrace);
    }

    async flush() {
        if (!this.running || this.sending) return;
        const now = this.now();
        const {events, dropped, device} = this;
        const span = Math.max(1, now - this.since);
        const report = {
            seq: this.sequence++,
            ms: Math.round(span),
            hidden: Boolean(this.document?.hidden),
            ...this.describe(),
            error: this.error,
            buffer: this.buffer,
            fetch: this.fetching,
            decode: this.decoding,
            // Shares of real time: near 100 % the device can't keep up.
            decodeLoad: this.decodedMs ? round(100 * this.decoding.total / this.decodedMs) : undefined,
            tick: this.ticks,
            busy: round(100 * this.busyMs / span),
            events: events.length ? events.map(({at, name, values}) => [Math.round(at - now), name, ...values]) : undefined,
            dropped: dropped || undefined,
            trace: this.trace.length ? this.trace.map(({at, lags}) =>
                [Math.round(at - now), ...lags.map(lag => round(lag) ?? null)]) : undefined,
            device,
        };
        this.events = [];
        this.dropped = 0;
        this.trace = [];
        this.device = undefined;
        this.clear();
        this.due = now + intervalMs;
        this.earliest = now + minIntervalMs;
        this.sending = true;
        try {
            await this.send(report);
        } catch {
            // What happened while the connection was lost matters the most.
            this.events = [...events, ...this.events];
            this.dropped += dropped;
            this.trimEvents();
            this.device ??= device;
        } finally {
            this.sending = false;
        }
    }
}
