import {pcmRate} from "./pcm.js";

const probeFrames = 2880;
const probeTimeoutMs = 3000;
const minSnrRatio = 10 ** (15 / 10);
const burstLength = 200;
const burstAmplitude = 0.6;
const bursts = [
    {start: 960, frequency: 1500},
    {start: 1920, frequency: 2500},
];

// Built-in 2880-frame stereo 48 kHz test files matching `bursts` above.
const probes = {
    opus: "T2dnUwACAAAAAAAAAAAAAAAAAAAAABzVxfcBE09wdXNIZWFkAQI4AYC7AAAAAABPZ2dTAAAAAAAAAAAAAAAAAAABAAAASZW+VAEuT3B1c1RhZ3MGAAAAZmZtcGVnAQAAABQAAABlbmNvZGVyPUxhdmMgbGlib3B1c09nZ1MABHgMAAAAAAAAAAAAAAIAAADALYfDBgP/4v/lA/z//vx/ohf56DVUjA0id0ujLOOMcbsABIMqzwtxS31bXpIfyIsswX1IxBLqVi6c67TFv3s7qEeSq0aAtHzQryJaBJpegrtVdO66tnwBfHGpPuKizKb30BzP3PL/7w4xwuFmqV2nY2OpXDoAzoJ7AAAxjEE5re6WDQMYAAEYlLlMOnpEMJmD4AzgT60Sdp5ssUb6aAAqlKpwDXxmKuvcslgAMX6z8s1QdwnkeQ2q1rJuAMYPxCeQ+1qTM+lb+kFSuoACdTl8IgS7WlbbGUXDGk65FGNpFV4rnNDzAbqRT4jmeLkXyx4vR25YAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAIIKIACge+AXBR+GUR5hd8jkzZQxCRth2kmZiq1UkmrrT9Ch7khAdPMy9ipvUUOD4utp2so6jiVmrdiWBHt158kKBYEAp4JOp2yKAjSWV6ZNkyFEUkuKinBudx0TfqWd/xZ2LBD56ACmxfiiwvM+2L3I8A0MV7BjgHYjVn8ovj2zb4AtJjTBvYjPOMk0ASaX0HoLNhgAQA6JpepQMmXun+Ul65rW5JvptgdkcODQQBRQRQgwBgILDAQDQhA/8f+hVHAQ5IC4nC6JHSjSzdKQO/La8oa5uWjRX8GXf0SRaA54bUNKdixK/3ECMo6BeW4Zm6CeQ1iuRrxBnrJrKta6QwZQBWEgssw7qnXKxF8KILhcBVB+xsn/CrK8Kl4oVKCyGtBodjJZzCcciiQYgu/h2Np2spqNStZ75h9RuQpzb0GrA5A54JNNXdxmIoE5Yq7fe07ZZhdibS7eJPleEE1TsJBxXfu9FPHsXm0i62MBNAqn2dk/XBoo/Kop8EqmJyxyXM1PyO2W0A0ZI+v1aQtw6yxQ9vq/79zZpT01z4c2y6F1apye0rGbPX0pFg32A6mFjantGp66JMp7xOsBikhiyOedk/0zvbPpoR3WKlz2Ha/K6TJ5rTMd54Yku51Oe18DX4i8w722KKV6OiDn50EzT/6F9YENNAKBQCAJHL+k6NHDs7uDUEERexCFj1s7v1DBH7USH5Lj8Hwk40xikCMlnqw4l4QGAYAQARRu1bWXZToGAYAIAPNm0bFLNY25r3MAB4AB6Bl9TEO702dvt2bPR6IB4COEOvstluqSyR7f/T0ejAAVQA864Ue6Xuk8bpHLfHAAG0YKEwAVRGj511SWTEcm3VJZC/gmgAVQBUXff1Aw0I8wLjACCBQ8OAjDi9t5G/P/+",
    flac: "ZkxhQ4AAACISABIAAAO8AAO8C7gC8AAAC0Dz70p//4hI753sU/VIRQab//h6GAALP4pOAAAAAAAAAAAAAAAAAAAAAOYytasbvyT1aA5fNL79gWEAH//////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////yAQAoICEFWsMoBgQwCGQIUOR2CBUJ8AkQIcJiGNCJwKEhgHAIHD7FRYhcAoQCSAQkAkkD2warpIgSQKBIGEJDJkSUSQSxCJGUwwkJCEhAgRAmTIlQQBAQAgAEv/////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////pwAAAAAAAAAAAAAAAAAAAAByzl5drg10OBPpd2aQyt+3wA//////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////+EAIEABAFgCQoAQkAAhIENgwEICHCAGBAwzGkBCRCBQMlDEgEAQCQoBwtGlEAgYQAkgFKMERIwgQhAIEgQqgxBZgUAIBIQAggFiQRCKQoSAYGARAwQJBQCCgEBIUgZAKASgSCBAVFEDIQIEAMIGQSCAqAgEAACQU/////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////8QE4=",
};

function fromBase64(text) {
    const binary = atob(text);
    const bytes = new Uint8Array(binary.length);
    for (let i = 0; i < binary.length; ++i) bytes[i] = binary.charCodeAt(i);
    return bytes.buffer;
}

function makeReference() {
    return bursts.map(({start, frequency}) => {
        const samples = new Float32Array(probeFrames);
        let power = 0;
        for (let i = 0; i < burstLength; ++i) {
            const window = 0.5 * (1 - Math.cos(2 * Math.PI * i / (burstLength - 1)));
            const value = burstAmplitude * window * Math.sin(2 * Math.PI * frequency * i / pcmRate);
            samples[start + i] = value;
            power += value * value;
        }
        return {samples, power};
    });
}

function matchesProbe(buffer, reference) {
    if (!buffer || buffer.length !== probeFrames || buffer.sampleRate !== pcmRate ||
            buffer.numberOfChannels !== 2) {
        return false;
    }
    for (let channel = 0; channel < 2; ++channel) {
        const actual = buffer.getChannelData(channel);
        if (actual.length !== probeFrames) return false;
        const {samples, power} = reference[channel];
        let zeroError = 0;
        let bestOther = Infinity;
        for (let shift = -2; shift <= 2; ++shift) {
            let error = 0;
            for (let i = 0; i < probeFrames; ++i) {
                const index = i - shift;
                const expected = index >= 0 && index < probeFrames ? samples[index] : 0;
                const diff = actual[i] - expected;
                error += diff * diff;
            }
            if (!Number.isFinite(error)) return false;
            if (shift === 0) zeroError = error;
            else if (error < bestOther) bestOther = error;
        }
        if (!(zeroError < bestOther) || zeroError * minSnrRatio > power) return false;
    }
    return true;
}

export class SoundDecoder {
    constructor(OfflineAudioContext = globalThis.OfflineAudioContext || globalThis.webkitOfflineAudioContext) {
        this.OfflineAudioContext = OfflineAudioContext;
        this.context = null;
        this.checked = null;
    }

    offlineContext() {
        if (!this.context) {
            if (!this.OfflineAudioContext) throw new Error("No OfflineAudioContext");
            this.context = new this.OfflineAudioContext(2, 1, pcmRate);
        }
        return this.context;
    }

    decode(bytes) {
        return new Promise((resolve, reject) => {
            let settled = false;
            const done = (fn, value) => {
                if (settled) return;
                settled = true;
                fn(value);
            };
            let context;
            try {
                context = this.offlineContext();
            } catch (error) {
                done(reject, error);
                return;
            }
            try {
                // Older Safari only supports the callback form; modern browsers
                // also return a promise. Settle once across both.
                const result = context.decodeAudioData(
                    bytes,
                    buffer => done(resolve, buffer),
                    error => done(reject, error ?? new Error("Decode failed")),
                );
                if (result && typeof result.then === "function") {
                    result.then(
                        buffer => done(resolve, buffer),
                        error => done(reject, error ?? new Error("Decode failed")),
                    );
                }
            } catch (error) {
                done(reject, error);
            }
        });
    }

    supported() {
        if (!this.checked) this.checked = this.probeAll();
        return this.checked;
    }

    async probeAll() {
        if (!this.OfflineAudioContext) return [];
        const reference = makeReference();
        const results = await Promise.all(
            Object.entries(probes).map(async ([name, base64]) =>
                await this.probeOne(base64, reference) ? name : null),
        );
        return results.filter(Boolean);
    }

    async probeOne(base64, reference) {
        let timer;
        try {
            const decoding = this.decode(fromBase64(base64));
            // Suppress an unhandled rejection if the timeout wins the race first.
            decoding.catch(() => {});
            const decoded = await Promise.race([
                decoding,
                new Promise((_, reject) => {
                    timer = setTimeout(() => reject(new Error("Probe timed out")), probeTimeoutMs);
                }),
            ]);
            return matchesProbe(decoded, reference);
        } catch {
            return false;
        } finally {
            clearTimeout(timer);
        }
    }
}
