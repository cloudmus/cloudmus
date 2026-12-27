// Keep the screen on during a speaker session, including on the HTTP remote.
export class Awake {
    constructor({document = globalThis.document, wakeLock = globalThis.navigator?.wakeLock} = {}) {
        this.document = document;
        this.wakeLock = wakeLock;
        this.refresh = () => this.keepAwake();
    }

    start(silence) {
        if (this.session || !this.document) return;
        this.session = {silence};
        this.document.addEventListener("visibilitychange", this.refresh);
        this.document.defaultView?.addEventListener("pageshow", this.refresh);
        this.keepAwake();
    }

    stop() {
        const session = this.session;
        if (!session) return;
        this.session = null;
        this.document.removeEventListener("visibilitychange", this.refresh);
        this.document.defaultView?.removeEventListener("pageshow", this.refresh);
        if (session.lock) void session.lock.release().catch(() => {});
        if (!session.video) return;
        clearInterval(session.paintTimer);
        session.video.pause();
        session.video.srcObject = null;
        session.video.remove();
        for (const track of session.videoTracks) track.stop();
    }

    // What keeps the screen on now, for the log.
    holding() {
        const session = this.session;
        if (session?.lock && !session.lock.released) return "lock";
        return session?.video && !session.video.paused ? "video" : "nothing";
    }

    keepAwake() {
        const session = this.session;
        if (!session) return;
        if (this.document.hidden) {
            const lock = session.lock;
            session.lock = null;
            if (lock) void lock.release().catch(() => {});
            return;
        }
        if (this.wakeLock && !session.video) {
            if (session.lock && !session.lock.released || session.requesting) return;
            session.requesting = true;
            void this.wakeLock.request("screen").then(lock => {
                if (this.session !== session || this.document.hidden) {
                    return lock.release().catch(() => {});
                }
                session.lock = lock;
            }).catch(() => {
                // A permission or policy may reject the Screen Wake Lock API.
                if (this.session === session && !this.document.hidden) this.playVideo(session);
            }).finally(() => {
                session.requesting = false;
            });
            return;
        }
        this.playVideo(session);
    }

    playVideo(session) {
        if (!session.video) {
            const canvas = this.document.createElement("canvas");
            canvas.width = 16;
            canvas.height = 16;
            const graphics = canvas.getContext("2d");
            if (!graphics || !canvas.captureStream) return;
            let shade = false;
            session.paint = () => {
                shade = !shade;
                graphics.fillStyle = shade ? "#000" : "#010101";
                graphics.fillRect(0, 0, canvas.width, canvas.height);
            };
            let stream;
            try {
                stream = canvas.captureStream(1);
            } catch {
                return;
            }
            session.videoTracks = stream.getVideoTracks();
            const video = session.video = this.document.createElement("video");
            // Chromium grants the lock to a live MediaStream on a visible
            // page regardless of size or mute. WebKit needs a VideoAudio
            // element for a local stream, so give it a track of digital zero.
            const audio = video.webkitSetPresentationMode && session.silence?.getAudioTracks()[0];
            if (audio) stream.addTrack(audio);
            video.muted = !audio;
            video.playsInline = true;
            video.disablePictureInPicture = true;
            video.disableRemotePlayback = true;
            video.setAttribute("aria-hidden", "true");
            Object.assign(video.style, {
                position: "fixed", width: "2px", height: "2px", top: "0",
                left: "0", opacity: "0", pointerEvents: "none",
            });
            video.srcObject = stream;
            this.document.body.append(video);
            session.paintTimer = setInterval(() => {
                if (!this.document.hidden) session.paint();
            }, 900);
        }
        session.paint();
        // Safari can pause an inline element while its page is hidden.
        if (session.video.paused) void session.video.play().catch(() => {});
    }
}

// Android silences an app in the background unless it runs a media service,
// and Chrome runs one only for a page playing a media file longer than 5 s: a
// stream or Web Audio alone doesn't count.
function silentFile() {
    const rate = 8000;
    const length = 10 * rate;
    const bytes = new Uint8Array(44 + length).fill(128);
    const view = new DataView(bytes.buffer);
    const text = (at, value) => [...value].forEach((c, i) => { bytes[at + i] = c.charCodeAt(0); });
    text(0, "RIFF");
    view.setUint32(4, 36 + length, true);
    text(8, "WAVEfmt ");
    view.setUint32(16, 16, true);
    view.setUint16(20, 1, true);
    view.setUint16(22, 1, true);
    view.setUint32(24, rate, true);
    view.setUint32(28, rate, true);
    view.setUint16(32, 1, true);
    view.setUint16(34, 8, true);
    text(36, "data");
    view.setUint32(40, length, true);
    return new Blob([bytes], {type: "audio/wav"});
}

// The element plays silence. Scheduling and audio output remain on the
// original AudioContext path, so media controls cannot change its latency.
export class SpeakerMedia {
    constructor(document, navigator, onAction) {
        this.session = navigator?.mediaSession;
        this.document = document;
        this.onAction = onAction;
        this.actions = [];
    }

    start(context) {
        if (!this.document || !context.createMediaStreamDestination || !context.createConstantSource) return;
        const destination = context.createMediaStreamDestination();
        this.zero = context.createConstantSource();
        this.zero.offset.value = 0;
        this.zero.connect(destination);
        this.zero.start();
        this.stream = destination.stream;
        if (!this.session) return;
        this.element = this.document.createElement("audio");
        this.element.hidden = true;
        this.element.disableRemotePlayback = true;
        this.element.loop = true;
        this.element.src = this.file = URL.createObjectURL(silentFile());
        this.document.body.append(this.element);
        // Establish permission to play while this call is still in the tap.
        void this.element.play().catch(() => {});
        for (const action of ["play", "pause", "stop"]) {
            if (!this.onAction) break;
            try {
                this.session.setActionHandler(action, () => this.onAction(action));
                this.actions.push(action);
            } catch {
                // Browsers can expose a subset of the action handlers.
            }
        }
    }

    playing() {
        return this.element ? !this.element.paused : undefined;
    }

    update(status, title) {
        if (!this.element) return;
        // It plays on through the player's pauses: once stopped with the page
        // hidden, it couldn't bring the sound back.
        if (status === "stopped") this.element.pause();
        else if (this.element.paused) void this.element.play().catch(() => {});
        const state = {stopped: "none", silent: "paused"}[status] ?? "playing";
        this.session.playbackState = state;
        const metadata = state === "none" ? "" : title || "CloudMus";
        const MediaMetadata = this.document.defaultView?.MediaMetadata;
        if (MediaMetadata && this.title !== metadata) {
            this.title = metadata;
            this.session.metadata = metadata ? new MediaMetadata({title: metadata}) : null;
        }
    }

    stop() {
        if (!this.stream) return;
        if (this.element) {
            this.update("stopped");
            this.element.removeAttribute("src");
            this.element.load();
            this.element.remove();
            URL.revokeObjectURL(this.file);
            this.element = null;
        }
        this.zero.stop();
        this.zero.disconnect();
        for (const track of this.stream.getTracks()) track.stop();
        this.stream = null;
        for (const action of this.actions) this.session.setActionHandler(action, null);
        this.actions = [];
    }
}
