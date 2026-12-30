const everyMs = 2000;
const pointSec = 0.24;

// Tells the player what sounded when: a page plays a little faster or slower to
// stay in step, and the player's microphone can only tell how late the speaker
// is by knowing that. Sent only while the player asks for it.
export class Pace {
    constructor(send) {
        this.send = send;
        this.run = 0;
        this.clear();
    }

    clear() {
        this.streams = new Map();
        this.last = -Infinity;
    }

    // The sound starts anew: what was queued before may never have sounded.
    begin() {
        ++this.run;
        this.clear();
    }

    // That frame of the stream is played at `when` of the audio's own time.
    add(when, stream, frame) {
        if (when < this.last + pointSec) return;
        this.last = when;
        const points = this.streams.get(stream) ?? [];
        points.push([Number(when.toFixed(6)), Number(frame.toFixed(2))]);
        this.streams.set(stream, points);
    }

    // `heardAt` tells by the player's clock when a time of the audio is heard.
    tell(now, audioTime, heardAt) {
        if (!this.send || now < (this.next ?? 0) || !this.streams.size) return;
        this.next = now + everyMs;
        const clock = [audioTime, heardAt(audioTime)];
        for (const [stream, points] of this.streams)
            this.send({stream, run: this.run, clock, points}).catch(() => {});
        this.streams.clear();
    }
}
