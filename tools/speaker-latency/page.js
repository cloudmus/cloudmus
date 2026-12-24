import {AudioClock, CommonClock} from "/clock.js";

const byId = id => document.getElementById(id);
const start = byId("start");
const pause = byId("pause");
const reconnect = byId("reconnect");
const noiseSwitch = byId("noise");
const status = byId("status");
const Audio = window.AudioContext || window.webkitAudioContext;
const tokenKey = "cloudmus-speaker-latency-page";
const token = sessionStorage.getItem(tokenKey) || Math.random().toString(36).slice(2);
sessionStorage.setItem(tokenKey, token);

async function request(path, data) {
    const options = data ? {
        method: "POST", headers: {"Content-Type": "application/json"},
        body: JSON.stringify({token, ...data}),
    } : {};
    const response = await fetch(path, options);
    const result = await response.json();
    if (!response.ok) throw new Error(result.error || response.statusText);
    return result;
}

const clock = new CommonClock(() => request("/time"));
let journal = Promise.resolve();
let logError = "";
function log(event, details = {}) {
    const local = performance.now();
    const at = clock.toServer(local);
    const entry = {event, details: {...details, at: Number.isFinite(at) ? at : null}};
    journal = journal.then(async () => {
        for (let attempt = 0; attempt < 3; ++attempt) {
            try {
                await request("/event", entry);
                return;
            } catch (error) {
                if (attempt === 2) logError = "An event could not be saved. Check the server connection.";
                else await new Promise(resolve => setTimeout(resolve, 500));
            }
        }
    });
}

function makeChirp(context) {
    const duration = 0.060;
    const buffer = context.createBuffer(1, Math.round(context.sampleRate * duration), context.sampleRate);
    const channel = buffer.getChannelData(0);
    for (let i = 0; i < channel.length; ++i) {
        const t = i / context.sampleRate;
        const phase = 2 * Math.PI * (1200 * t + (7600 - 1200) * t * t / (2 * duration));
        channel[i] = 0.65 * Math.sin(phase) * Math.sin(Math.PI * t / duration) ** 2;
    }
    return buffer;
}

function makeNoise(context) {
    const buffer = context.createBuffer(1, context.sampleRate * 4, context.sampleRate);
    const channel = buffer.getChannelData(0);
    for (let i = 0; i < channel.length; ++i) channel[i] = 2 * Math.random() - 1;
    const source = context.createBufferSource();
    const gain = context.createGain();
    source.buffer = buffer;
    source.loop = true;
    source.connect(gain).connect(context.destination);
    gain.gain.value = noiseSwitch.checked ? 0.002 : 0;
    source.start();
    return gain;
}

let context;
let audioClock;
let chirp;
let noise;
let device;
let slots = [];
let lastSlot = -1;
let activeFrom = Infinity;
let mode = "stopped";
let busy = false;
const pending = new Set();
const delay = ms => new Promise(resolve => setTimeout(resolve, ms));

function telemetry() {
    return {
        ...clock.state(), audioState: context?.state ?? null,
        audioClock: audioClock ? "averaged render clock" : null,
        audioDriftPpm: audioClock ? (audioClock.rate * 1000 - 1) * 1e6 : null,
        baseLatency: context?.baseLatency ?? null, outputLatency: context?.outputLatency ?? null,
        noise: noiseSwitch.checked, visibility: document.visibilityState,
    };
}

function updateButtons() {
    start.textContent = mode === "stopped" ? "Start" : "Stop";
    start.disabled = busy || !device || !clock.state();
    pause.textContent = mode === "paused" ? "Resume" : "Pause";
    pause.disabled = busy || mode === "stopped";
    reconnect.disabled = busy || mode === "stopped";
}

function cancelPending() {
    for (const source of pending) source.stop();
    pending.clear();
}

function schedule() {
    if (mode !== "playing" || busy || context.state !== "running") return;
    audioClock.sample();
    const now = performance.now();
    const next = clock.toServer(now + 200);
    for (const [slot, target] of slots) {
        if (slot <= lastSlot || target < activeFrom) continue;
        if (target > next) break;
        lastSlot = slot;
        const when = audioClock.at(clock.toLocal(target));
        if (when < context.currentTime + 0.025) {
            log("late", {slot, target, latenessMs: clock.toServer(now) - target});
            continue;
        }
        const source = context.createBufferSource();
        source.buffer = chirp;
        source.connect(context.destination);
        source.onended = () => {
            source.disconnect();
            pending.delete(source);
        };
        pending.add(source);
        source.start(when);
    }
}

async function refreshSlots() {
    for (;;) {
        await delay(5000);
        try {
            const result = await request("/slots", {});
            const previous = new Map(slots.filter(([slot]) => slot > lastSlot));
            for (const [slot, target] of result.slots) previous.set(slot, target);
            const cutoff = clock.toServer(performance.now()) - 30000;
            slots = [...previous].filter(([, target]) => target >= cutoff).sort(([a], [b]) => a - b);
        } catch (error) {
            status.textContent = error.message;
        }
    }
}

async function sampleClock() {
    // Warm the HTTP connection before measuring the first round trip.
    await request("/time");
    let reported = -Infinity;
    for (let i = 0; ; ++i) {
        try {
            const state = await clock.sample({settle: i < 6});
            byId("clock").textContent =
                `Clock offset ±${state.uncertainty.toFixed(2)} ms · round trip ${state.roundTrip.toFixed(2)} ms · drift ${state.driftPpm.toFixed(1)} ppm`;
            if (i >= 5) updateButtons();
            if (performance.now() - reported >= 10000) {
                log("clock", telemetry());
                reported = performance.now();
            }
            if (logError) status.textContent = logError;
        } catch (error) {
            const state = clock.state();
            byId("clock").textContent = state
                ? `Clock connection interrupted · last sample ${(state.age / 1000).toFixed(1)} s ago`
                : error.message;
        }
        await delay(i < 7 ? 65 : 1700);
    }
}

async function change(action) {
    busy = true;
    updateButtons();
    try {
        if (action === "start" || action === "resume") {
            if (!Audio) throw new Error("This browser does not support Web Audio.");
            if (!context) {
                context = new Audio({latencyHint: "interactive"});
                audioClock = new AudioClock(context);
                chirp = makeChirp(context);
                noise = makeNoise(context);
                context.onstatechange = () => {
                    audioClock.reset();
                    log("audio-state", telemetry());
                };
            }
            // This call runs inside the tap handler, before the first await.
            await context.resume();
            audioClock.reset();
            activeFrom = clock.toServer(performance.now()) + 1500;
            mode = "playing";
            log(action, {...telemetry(), from: activeFrom});
            status.textContent = "Running";
        } else {
            const until = clock.toServer(performance.now());
            cancelPending();
            await context.suspend();
            activeFrom = Infinity;
            mode = action === "pause" ? "paused" : "stopped";
            log(action, {...telemetry(), until});
            status.textContent = action === "pause" ? "Paused" : "Stopped";
        }
    } catch (error) {
        status.textContent = error.message;
    } finally {
        busy = false;
        updateButtons();
    }
}

start.onclick = () => change(mode === "stopped" ? "start" : "stop");
pause.onclick = () => change(mode === "paused" ? "resume" : "pause");
reconnect.onclick = () => log("reconnect", telemetry());
noiseSwitch.onchange = () => {
    if (noise) noise.gain.setTargetAtTime(noiseSwitch.checked ? 0.002 : 0, context.currentTime, 0.02);
    if (device) log("noise", telemetry());
};
document.addEventListener("visibilitychange", () => {
    if (device) log("visibility", telemetry());
});

async function init() {
    const result = await request("/join", {});
    device = result.device;
    slots = result.slots;
    byId("device").textContent = `Device ${device} of ${result.devices}`;
    status.textContent = "Waiting for clock";
    await Promise.race([
        sampleClock(),
        (async () => {
            while (start.disabled) await delay(50);
            status.textContent = "Ready";
            setInterval(schedule, 7);
            await refreshSlots();
        })(),
    ]);
}

init().catch(error => { status.textContent = error.message; });
