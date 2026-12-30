import assert from "node:assert/strict";
import {readFile} from "node:fs/promises";
import test from "node:test";

const file = new URL("../../core/resources/web/sync/clock.js", import.meta.url);
// Import the browser module without imposing a package type on the repository.
const source = await readFile(file, "utf8");
const {CommonClock} = await import(`data:text/javascript,${encodeURIComponent(source)}`);

test("short round trips reject asymmetric queueing and recover 50 ppm drift", async () => {
    let local = 2400;
    let index = 0;
    let beforeUpdate;
    const server = time => 180000 + time * 1.00005;
    const clock = new CommonClock(async () => {
        const pattern = index++ % 7;
        const outbound = [25, 0.6, 0.5, 1.9, 0.7, 17, 0.5][pattern];
        const inbound = [1.5, 18, 0.7, 0.9, 16, 0.5, 0.7][pattern];
        const receive = server(local + outbound);
        local += outbound + 0.15 + inbound;
        beforeUpdate = clock.toServer(local);
        return {serverReceive: receive, serverSend: receive + 0.15 * 1.00005};
    }, () => local);

    for (let i = 0; i < 1000; ++i) {
        const state = await clock.sample();
        if (i) assert.ok(Math.abs(clock.toServer(local) - beforeUpdate) < 1e-8);
        assert.ok(Math.abs(clock.toLocal(clock.toServer(local + 200)) - (local + 200)) < 1e-8);
        if (i > 70) {
            assert.ok(Math.abs(state.driftPpm - 50) < 4, JSON.stringify(state));
            assert.ok(Math.abs(clock.toServer(local) - server(local)) < 0.3);
            assert.ok(state.roundTrip < 1.3);
        }
        local += 1700;
    }
});

test("time spent processing on the server is excluded from the round trip", async () => {
    let local = 100;
    const clock = new CommonClock(async () => {
        local = 144;
        return {serverReceive: 1122, serverSend: 1162};
    }, () => local);
    const state = await clock.sample();
    assert.equal(state.offset, 1020);
    assert.equal(state.roundTrip, 4);
    assert.equal(state.uncertainty, 2);
});

test("audio phase averages render batches and follows a drifting clock", async () => {
    const {AudioClock} = await import(`data:text/javascript,${encodeURIComponent(source)}`);
    const batch = 512 / 48000;
    const drift = 1.00005;
    let local = 100;
    const context = {
        get currentTime() { return Math.floor(local * drift / 1000 / batch) * batch; },
    };
    const clock = new AudioClock(context, () => local);
    for (let i = 0; i < 9000; ++i) {
        local += [6, 7, 8, 10, 13, 19][i % 6];
        clock.sample();
    }
    const target = local * drift / 1000 - batch / 2;
    assert.ok(Math.abs(clock.at(local) - target) < 0.0003);
    assert.ok(Math.abs(clock.rate * 1000 - drift) < 0.00002);
    assert.ok(Math.abs(clock.toLocal(clock.at(local + 200)) - local - 200) < 1e-8);
    Object.defineProperty(context, "currentTime", {value: 0.11});
    local += 500;
    assert.equal(clock.sample(), false);
    assert.equal(clock.at(local), 0.11);
});

test("a Bluetooth output's large, uneven batches aren't taken for a break", async () => {
    const {AudioClock} = await import(`data:text/javascript,${encodeURIComponent(source)}`);
    const batch = 120;
    let local = 100;
    // Every fifth batch comes 80 ms late, right before the next one.
    const taken = () => {
        const index = Math.floor(local / batch);
        return index % 5 === 0 && local % batch < 80 ? index - 1 : index;
    };
    const clock = new AudioClock({get currentTime() { return taken() * batch / 1000; }}, () => local);
    for (let i = 0; i < 3000; ++i) {
        local += [18, 20, 24, 20, 65][i % 5];
        assert.equal(clock.sample(), true);
    }
    assert.ok(Math.abs(clock.at(local) - (local - batch / 2 - 16) / 1000) < 0.012);
});

test("the startup burst can replace an asymmetric first exchange before scheduling", async () => {
    let local = 100;
    let outbound = 7;
    const clock = new CommonClock(async () => {
        const arrival = local + outbound + 500;
        local += outbound + 0.5;
        return {serverReceive: arrival, serverSend: arrival};
    }, () => local);
    await clock.sample({settle: true});
    outbound = 0.5;
    await clock.sample({settle: true});
    assert.equal(clock.toServer(local), local + 500);
});
