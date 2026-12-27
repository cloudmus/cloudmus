export const pcmRate = 48000;
const wing = 16;
const phases = 256;
const int16Scale = 1 / 32768;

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
        const left = new Int16Array(frames);
        const right = new Int16Array(frames);
        for (let i = 0; i < frames; ++i) {
            left[i] = view.getInt16(i * 4, true);
            right[i] = view.getInt16(i * 4 + 2, true);
        }
        this.chunks.push({first: this.end, end: this.end + frames, left, right, scale: int16Scale});
        this.end += frames;
    }

    appendChannels(left, right, offset = 0, count = left.length - offset) {
        if (count <= 0) return;
        this.chunks.push({
            first: this.end,
            end: this.end + count,
            left: left.slice(offset, offset + count),
            right: right.slice(offset, offset + count),
            scale: 1,
        });
        this.end += count;
    }

    truncate(end) {
        if (end >= this.end) return;
        while (this.chunks.at(-1)?.first >= end) this.chunks.pop();
        const last = this.chunks.at(-1);
        if (last?.end > end) last.end = end;
        this.end = end;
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
            const whole = this.chunks[chunkIndex];
            if (whole && first >= whole.first && first + weights.length <= whole.end) {
                // Nearly always: all in one chunk. An old phone spends most
                // of its time here, so nothing is looked up twice.
                const {left: fromLeft, right: fromRight, scale} = whole;
                const taps = weights.length;
                for (let tap = 0, index = first - whole.first; tap < taps; ++tap, ++index) {
                    const weight = weights[tap];
                    l += weight * fromLeft[index];
                    r += weight * fromRight[index];
                }
                left[i] = l * scale;
                right[i] = r * scale;
                cursor += step;
                continue;
            }
            let j = chunkIndex;
            for (let tap = 0; tap < weights.length; ++tap) {
                const frame = first + tap;
                if (this.chunks[j]?.end <= frame) ++j;
                const chunk = this.chunks[j];
                if (!chunk || frame < chunk.first) continue;
                const index = frame - chunk.first;
                const weight = weights[tap] * chunk.scale;
                l += weight * chunk.left[index];
                r += weight * chunk.right[index];
            }
            left[i] = l;
            right[i] = r;
            cursor += step;
        }
        return cursor;
    }
}
