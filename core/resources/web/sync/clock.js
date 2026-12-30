// All times are monotonic milliseconds. exchange() returns timestamps taken
// immediately after receiving the request and immediately before replying.
export class CommonClock {
    constructor(exchange, now = () => performance.now()) {
        this.exchange = exchange;
        this.now = now;
        this.samples = [];
        this.model = null;
    }

    async sample({settle = false} = {}) {
        const sent = this.now();
        const {serverReceive, serverSend} = await this.exchange();
        const received = this.now();
        const roundTrip = received - sent - (serverSend - serverReceive);
        if (!Number.isFinite(roundTrip) || serverSend < serverReceive || roundTrip < -0.2) {
            throw new Error("Invalid clock response");
        }
        const local = (sent + received) / 2;
        const offset = (serverReceive + serverSend) / 2 - local;
        this.samples.push({local, offset, rtt: Math.max(0, roundTrip)});
        this.samples = this.samples.filter(sample => sample.local >= local - 120000);

        // Keep two fast exchanges from each ten-second interval. Giving older
        // intervals a vote keeps a brief burst from dominating the drift fit.
        const buckets = new Map();
        for (const sample of this.samples) {
            const key = Math.floor(sample.local / 10000);
            const bucket = buckets.get(key) || [];
            bucket.push(sample);
            bucket.sort((a, b) => a.rtt - b.rtt);
            buckets.set(key, bucket.slice(0, 2));
        }
        const best = this.samples.reduce((a, b) => a.rtt <= b.rtt ? a : b);
        const points = [...buckets.values()].flat().filter(point => point.rtt <= best.rtt + 4);
        const span = Math.max(...points.map(point => point.local)) -
            Math.min(...points.map(point => point.local));
        let drift = this.model?.drift ?? 0;
        let targetOffset = best.offset + drift * (local - best.local);
        let residual = 0;
        if (points.length >= 4 && span >= 15000) {
            const weight = point => 1 / (1 + (point.rtt - best.rtt) ** 2);
            const total = points.reduce((sum, point) => sum + weight(point), 0);
            const center = points.reduce((sum, point) => sum + weight(point) * point.local, 0) / total;
            const mean = points.reduce((sum, point) => sum + weight(point) * point.offset, 0) / total;
            const covariance = points.reduce((sum, point) =>
                sum + weight(point) * (point.local - center) * (point.offset - mean), 0);
            const variance = points.reduce((sum, point) => sum + weight(point) * (point.local - center) ** 2, 0);
            drift = Math.max(-0.001, Math.min(0.001, covariance / variance));
            targetOffset = mean + drift * (local - center);
            residual = Math.sqrt(points.reduce((sum, point) =>
                sum + weight(point) * (point.offset - mean - drift * (point.local - center)) ** 2, 0) / total);
        }

        // Switch slopes at the last received timestamp without stepping the
        // published clock. Slew towards the fit as subsequent samples arrive.
        const server = this.model && !settle ? this.toServer(received) : received + targetOffset;
        const correction = targetOffset + drift * (received - local) - (server - received);
        const slew = Math.max(-0.0005, Math.min(0.0005, correction / 10000));
        this.model = {
            local: received, server, drift, rate: 1 + drift + slew,
            rtt: best.rtt, uncertainty: best.rtt / 2 + residual + Math.abs(correction),
        };
        return this.state(received);
    }

    toServer(local) {
        const model = this.model;
        return model ? model.server + (local - model.local) * model.rate : NaN;
    }

    toLocal(server) {
        const model = this.model;
        return model ? model.local + (server - model.server) / model.rate : NaN;
    }

    state(local = this.now()) {
        const model = this.model;
        return model ? {
            offset: this.toServer(local) - local,
            driftPpm: model.drift * 1e6,
            roundTrip: model.rtt,
            uncertainty: model.uncertainty + Math.max(0, local - model.local) * 0.0001,
            age: local - model.local,
        } : null;
    }
}

// Longer than any output's batch of samples: an old phone's Bluetooth takes
// 120 ms at once, and two batches together when it's busy.
const stallMs = 300;

// currentTime describes the render clock but advances in batches. A rolling
// average estimates its phase without using the output device's potentially
// latency-compensated timestamps. Fit the slope across a longer history of
// averaged observations so render batch jitter does not look like drift.
export class AudioClock {
    constructor(context, now = () => performance.now()) {
        this.context = context;
        this.now = now;
        this.reset();
    }

    reset() {
        this.render = [];
        this.history = [];
        this.phase = null;
        this.rate = 0.001;
        // A context says "running" up to half a second before its output
        // starts and currentTime moves. Averaging that standstill in would put
        // the phase off by as much, so it's exact only once started.
        this.started = false;
        this.moved = null;
    }

    sample() {
        const before = this.now();
        const audio = this.context.currentTime;
        const now = (before + this.now()) / 2;
        const previous = this.render.at(-1);
        if (!this.started) {
            if (!previous || audio === previous.audio) {
                this.render = [{time: now, audio}];
                this.phase = this.render[0];
                return true;
            }
            this.render = [];
            this.started = true;
        }
        if (!this.moved || audio !== previous?.audio) this.moved = now;
        const continuous = !this.render.length ||
            Math.abs((audio - previous.audio) * 1000 - (now - previous.time)) < stallMs && now - this.moved < stallMs;
        if (!continuous) {
            this.reset();
            this.render = [{time: now, audio}];
            this.phase = this.render[0];
            return false;
        }
        this.render.push({time: now, audio});
        while (this.render[0].time < now - 7000) this.render.shift();

        const center = this.render.reduce((sum, point) => {
            sum.time += point.time / this.render.length;
            sum.audio += point.audio / this.render.length;
            return sum;
        }, {time: 0, audio: 0});
        if (now - this.render[0].time > 3000 &&
                (!this.history.length || center.time - this.history.at(-1).time > 500)) {
            this.history.push(center);
            while (this.history[0].time < center.time - 40000) this.history.shift();
            const rate = this.fit();
            if (rate !== null) this.rate += (rate - this.rate) * 0.3;
        }
        this.phase = {time: now, audio: center.audio + (now - center.time) * this.rate};
        return continuous;
    }

    fit() {
        const points = this.history;
        if (points.length < 12 || points.at(-1).time - points[0].time < 15000) return null;
        const width = Math.floor(points.length / 4);
        let time = 0;
        let audio = 0;
        for (let i = 0; i < width; ++i) {
            const left = points[i];
            const right = points[points.length - width + i];
            time += right.time - left.time;
            audio += right.audio - left.audio;
        }
        return Math.max(0.0009996, Math.min(0.0010004, audio / time));
    }

    toLocal(audio) {
        return this.phase.time + (audio - this.phase.audio) / this.rate;
    }

    at(local) {
        return this.phase.audio + (local - this.phase.time) * this.rate;
    }
}
