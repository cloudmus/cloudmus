const loud = 0.01;
const silent = 1e-4;
const mutedMs = 1500;
const mutedReadings = 6;
const intervalMs = 100;
// The browser renders ahead of the time it tells, so look well inside a buffer.
const marginSec = 0.015;

function peakOf(samples, step = 1) {
    let peak = 0;
    for (let i = 0; i < samples.length; i += step) peak = Math.max(peak, Math.abs(samples[i]));
    return peak;
}

// Whether the music handed to the browser comes through. An old phone once
// played on in silence for minutes, with everything looking right, until the
// sound was started anew.
export class SoundMeter {
    constructor(context) {
        this.context = context;
        this.input = this.tap();
        this.output = this.tap();
        this.samples = new Float32Array(this.input.fftSize);
        this.next = -Infinity;
        this.start();
    }

    tap() {
        const node = this.context.createAnalyser();
        node.fftSize = 1024;
        // Both channels as they are, not their sum: opposite ones would cancel.
        node.channelCount = 1;
        node.channelCountMode = "explicit";
        node.channelInterpretation = "discrete";
        return node;
    }

    // Sound that wasn't due before now says nothing.
    start() {
        this.mutedSince = null;
        this.readings = 0;
    }

    static peak(buffer) {
        // Every few samples are enough to tell music from silence.
        return peakOf(buffer.getChannelData(0), 7);
    }

    level(node) {
        node.getFloatTimeDomainData(this.samples);
        return peakOf(this.samples);
    }

    // `sources` are what is queued, with their `when`, `buffer` and `peak`.
    // True once the music has been lost on its way for a while.
    muted(now, sources) {
        if (now < this.next) return false;
        this.next = now + intervalMs;
        const at = this.context.currentTime;
        const window = this.samples.length / this.context.sampleRate;
        let given = null;
        for (const {when, buffer, peak} of sources) {
            if (when + window + marginSec <= at && at + marginSec <= when + buffer.duration) given = peak;
        }
        if (given === null) return false;
        this.levels = {given, input: this.level(this.input), output: this.level(this.output)};
        if (given < loud) return false;
        if (this.levels.input > silent) {
            this.start();
            return false;
        }
        this.mutedSince ??= now;
        return ++this.readings >= mutedReadings && now - this.mutedSince >= mutedMs;
    }
}
