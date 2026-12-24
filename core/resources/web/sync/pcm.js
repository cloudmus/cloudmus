export const pcmRate = 48000;
const wing = 16;
const phases = 256;

// Convert onto the context's sample grid before creating AudioBuffers. The
// reader spans HTTP chunks and the same fractional input cursor continues
// across output buffers. Web Audio then copies adjacent buffers at unity rate.
export class PcmReader {
    constructor(outputRate) {
        const cutoff = Math.min(1, outputRate / pcmRate) * 0.98;
        this.kernel = Array.from({length: phases + 1}, (_, phase) => {
            const weights = Float32Array.from({length: 2 * wing}, (_, index) => {
                const x = index - wing + 1 - phase / phases;
                const angle = Math.PI * cutoff * x;
                return (angle === 0 ? cutoff : Math.sin(angle) / (Math.PI * x)) *
                    (0.5 + 0.5 * Math.cos(Math.PI * x / wing));
            });
            const sum = weights.reduce((a, b) => a + b);
            return weights.map(weight => weight / sum);
        });
        this.reset(0);
    }

    reset(first) {
        this.chunks = [];
        this.end = first;
    }

    append(bytes) {
        const frames = bytes.byteLength / 4;
        if (frames === 0) return;
        const view = new DataView(bytes);
        const samples = new Int16Array(frames * 2);
        for (let i = 0; i < samples.length; ++i) samples[i] = view.getInt16(i * 2, true);
        this.chunks.push({first: this.end, end: this.end + frames, samples});
        this.end += frames;
    }

    discard(cursor) {
        while (this.chunks.length && this.chunks[0].end <= Math.floor(cursor) - wing) {
            this.chunks.shift();
        }
    }

    static firstNeeded(cursor) {
        return Math.max(0, Math.floor(cursor) - wing);
    }

    available(totalFrames) {
        return Math.min(totalFrames, this.end >= totalFrames ? this.end : this.end - wing);
    }

    render(buffer, cursor, step) {
        const left = buffer.getChannelData(0);
        const right = buffer.getChannelData(1);
        let chunkIndex = 0;
        for (let i = 0; i < buffer.length; ++i) {
            const integer = Math.floor(cursor);
            const weights = this.kernel[Math.round((cursor - integer) * phases)];
            const first = integer - wing + 1;
            while (this.chunks[chunkIndex]?.end <= first) ++chunkIndex;
            let l = 0;
            let r = 0;
            let j = chunkIndex;
            for (let tap = 0; tap < weights.length; ++tap) {
                const frame = first + tap;
                if (this.chunks[j]?.end <= frame) ++j;
                const chunk = this.chunks[j];
                if (!chunk || frame < chunk.first) continue;
                const index = (frame - chunk.first) * 2;
                l += weights[tap] * chunk.samples[index];
                r += weights[tap] * chunk.samples[index + 1];
            }
            left[i] = l / 32768;
            right[i] = r / 32768;
            cursor += step;
        }
        return cursor;
    }
}
