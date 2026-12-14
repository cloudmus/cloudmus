package app.cloudmus.mobile;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.InetSocketAddress;
import java.net.Socket;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Locale;
import java.util.Set;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

// Research spike for option 3 of the volume task (GWM head unit): can a plain
// Android app reach the QNX-side audio service the way the autobright app
// reaches the brightness/CAN service? The audio HAL
// (vendor/lib64/hw/audio.primary.msmnile.so) is an FDBus client of
// svc://fdbus_qnx_audio; unlike brightness, its port isn't fixed — it's
// handed out by the FDBus name-server at 193.18.2.100:60000. So the first
// unknown is just the port. This probe resolves the service name through the
// name-server and dumps every byte that comes back, so the port (and any
// "tcp://…"/"svc://…" the name-server returns) can be read off the log on a
// live unit. It asks for sibling services too, to tell "audio isn't
// resolvable" from "resolution doesn't work for us at all".
//
// It is READ-ONLY on purpose: it never sends a setVolume/mute-style invoke to
// the audio service (those codes are unknown and could mute or disturb the
// whole car's audio). It only talks to the name-server and, if a tcp:// endpoint
// turns up, connects to it and passively listens. Lifting the method codes and
// the protobuf shape of setVolume is a later step (HAL disasm or a separate,
// deliberate probe), not this one.
//
// Only reachable from the Developer tools page (hidden unless turned on), and
// needs just INTERNET. Transport framing is taken from the autobright client
// (dev/autobright/hut/core/AutobrightCore: buildFrame), verified live on the
// same QNX host. See docs/plans/gwm-head-unit.md and, on vm-host,
// GWM/GW35OVBPU1G091203B11-volume-task.md.
final class AudioVolumeProbe {
    private static final String TAG = "AudioVolumeProbe";

    private static final String QNX_HOST = "193.18.2.100";
    private static final int NS_PORT = 60000; // fdbus-name-server.rc: name-server -u tcp://193.18.2.100:60000

    // The target, then two siblings seen in vendor.img strings as a control:
    // if these resolve and audio doesn't, that's itself a finding.
    private static final String[] SERVICES = {
        "fdbus_qnx_audio",
        "fdbus_psservice_qnx",
        "fdbus_sse_tuning",
    };

    // FDBus message "type" byte (as the autobright client uses it): 1 = a
    // request expecting a reply, 3 = a subscribe. Name-server message codes
    // vary across FDBus versions, so the guesses below are tried in turn and
    // every answer is dumped rather than parsed.
    private static final int TYPE_REQUEST = 1;
    private static final int TYPE_SUBSCRIBE = 3;

    // Candidate name-server codes for "tell me a service's address". Across
    // FDBus versions these have been REQ_QUERY_SERVICE and
    // NTF_SERVICE_ONLINE near 3/6; we try a small spread and read the logs.
    private static final int[] QUERY_CODES = {3, 4, 5};
    private static final int[] ONLINE_CODES = {6, 2, 0};

    private static final int CONNECT_TIMEOUT_MS = 4000;
    private static final int READ_SO_TIMEOUT_MS = 800;
    private static final int READ_WINDOW_MS = 2500;       // how long to keep reading one answer
    private static final int LISTEN_WINDOW_MS = 4000;     // passive listen on a resolved endpoint
    private static final int MAX_HEX_DUMP = 4096;         // cap the hex, never the string scan

    // Anything that looks like an FDBus address or a service URL in a reply.
    private static final Pattern URLS = Pattern.compile("(?:tcp|ipc|svc|file|intra)://[\\x21-\\x7e]+");

    private AudioVolumeProbe() {
    }

    // Runs on a worker thread (UiBridge spawns it). Writes the whole dump to
    // the log; returns a short status for the Developer page.
    static String run() {
        CmLog.i(TAG, "=== audio FDBus probe: resolve svc://… via name-server "
                + QNX_HOST + ":" + NS_PORT + " ===");
        Set<String> foundUrls = new LinkedHashSet<>();
        int reachedNs = 0;
        try {
            for (String service : SERVICES)
                reachedNs += resolveService(service, foundUrls) ? 1 : 0;
            // If the name-server (or anything) handed back a tcp:// address,
            // listen on it read-only — the service may push state on connect.
            for (String url : new ArrayList<>(foundUrls)) {
                int[] hostPort = tcpEndpoint(url);
                if (hostPort != null)
                    listenPassively(url, hostPort[0] == 0 ? QNX_HOST : null, hostPort[1]);
            }
        } catch (RuntimeException error) {
            CmLog.e(TAG, "probe crashed", error);
            return "Probe crashed: " + error;
        }
        CmLog.i(TAG, "=== audio FDBus probe done: name-server answered for "
                + reachedNs + "/" + SERVICES.length + " services; URLs seen: "
                + (foundUrls.isEmpty() ? "none" : foundUrls) + " ===");
        if (reachedNs == 0)
            return "Name-server at " + QNX_HOST + ":" + NS_PORT
                    + " gave no reply. See the log.";
        return "Done. Name-server answered; URLs: "
                + (foundUrls.isEmpty() ? "none found (see hex in the log)" : foundUrls);
    }

    // Fire the whole battery of guesses at the name-server for one service
    // name, each on its own fresh connection, and dump every answer. Returns
    // whether anything at all came back.
    private static boolean resolveService(String service, Set<String> foundUrls) {
        CmLog.i(TAG, "--- resolve \"" + service + "\" ---");
        boolean anyReply = false;
        byte[] subPayload = subscribePayload(service);
        byte[] queryPayload = serviceNamePayload(service);

        for (int code : ONLINE_CODES)
            anyReply |= attempt(service, "subscribe NTF_SERVICE_ONLINE?(code=" + code + ") topic=\"" + service + "\"",
                    TYPE_SUBSCRIBE, code, subPayload, foundUrls);
        for (int code : QUERY_CODES)
            anyReply |= attempt(service, "request REQ_QUERY_SERVICE?(code=" + code + ") name=\"" + service + "\"",
                    TYPE_REQUEST, code, queryPayload, foundUrls);
        // A query with no name sometimes returns the whole service table.
        anyReply |= attempt(service, "request REQ_QUERY_SERVICE?(code=3) no name (dump the table)",
                TYPE_REQUEST, 3, new byte[0], foundUrls);
        // And just connect and listen: some name-servers stream a table on connect.
        anyReply |= attempt(service, "connect and listen (send nothing)",
                -1, 0, null, foundUrls);
        return anyReply;
    }

    // One connection: optionally send a frame, then read for READ_WINDOW_MS,
    // hex-dump and string-scan whatever arrives. type < 0 means "send nothing".
    private static boolean attempt(String service, String label, int type, int code, byte[] payload,
                                   Set<String> foundUrls) {
        Socket socket = new Socket();
        try {
            socket.connect(new InetSocketAddress(QNX_HOST, NS_PORT), CONNECT_TIMEOUT_MS);
            socket.setSoTimeout(READ_SO_TIMEOUT_MS);
            StringBuilder out = new StringBuilder();
            out.append(service).append(" | ").append(label).append('\n');
            if (type >= 0) {
                int sn = (int) (System.currentTimeMillis() & 0x7fffffffL);
                byte[] frame = buildFrame(type, sn, code, payload == null ? new byte[0] : payload);
                socket.getOutputStream().write(frame);
                socket.getOutputStream().flush();
                out.append("  sent ").append(frame.length).append(" bytes (type=").append(type)
                        .append(" code=").append(code).append(" payload=")
                        .append(payload == null ? 0 : payload.length).append(")\n");
                out.append("  sent hex: ").append(hexLine(frame)).append('\n');
            }
            byte[] got = readFor(socket.getInputStream(), READ_WINDOW_MS);
            appendReply(out, got, foundUrls);
            CmLog.i(TAG, out.toString());
            return got.length > 0;
        } catch (IOException error) {
            CmLog.i(TAG, service + " | " + label + "\n  no reply / " + error);
            return false;
        } finally {
            closeQuietly(socket);
        }
    }

    // Connect to an address the name-server handed back and listen without
    // sending anything, in case the service announces its state (never writes).
    private static void listenPassively(String url, String host, int port) {
        CmLog.i(TAG, "--- listen on resolved endpoint " + url + " (read-only) ---");
        Socket socket = new Socket();
        try {
            socket.connect(new InetSocketAddress(host == null ? QNX_HOST : host, port), CONNECT_TIMEOUT_MS);
            socket.setSoTimeout(READ_SO_TIMEOUT_MS);
            byte[] got = readFor(socket.getInputStream(), LISTEN_WINDOW_MS);
            StringBuilder out = new StringBuilder(url + "\n");
            appendReply(out, got, new LinkedHashSet<>());
            CmLog.i(TAG, out.toString());
        } catch (IOException error) {
            CmLog.i(TAG, "listen " + url + ": " + error);
        } finally {
            closeQuietly(socket);
        }
    }

    private static void appendReply(StringBuilder out, byte[] got, Set<String> foundUrls) {
        if (got.length == 0) {
            out.append("  (no bytes)");
            return;
        }
        out.append("  recv ").append(got.length).append(" bytes\n");
        for (String url : scanUrls(got)) {
            foundUrls.add(url);
            out.append("  URL: ").append(url).append('\n');
        }
        out.append(printable(got)).append('\n');
        out.append(hexDump(got));
    }

    // ---- transport (framing identical to the autobright client) ----

    private static byte[] buildFrame(int type, int sn, int code, byte[] payload) {
        byte[] hdr = new byte[22];
        ByteBuffer h = ByteBuffer.wrap(hdr).order(ByteOrder.LITTLE_ENDIAN);
        h.put((byte) type);
        h.putInt(sn);
        h.putInt(code);
        h.putInt(0);
        h.putInt(0);
        h.putInt(payload.length);
        h.put((byte) 0);
        ByteBuffer frame = ByteBuffer.allocate(8 + 22 + payload.length).order(ByteOrder.LITTLE_ENDIAN);
        frame.putInt(8 + 22 + payload.length);
        frame.putInt(22);
        frame.put(hdr);
        frame.put(payload);
        return frame.array();
    }

    // FDBus subscribe body, protobuf FdbMsgSubscribe { repeated item = 1 },
    // item = { int32 msg_code = 1; string topic = 2 }. The inner msg_code is
    // left 0 (the header's code selects what's watched); the topic carries the
    // service name, which is how a particular service is filtered.
    private static byte[] subscribePayload(String service) {
        byte[] name = service.getBytes(StandardCharsets.UTF_8);
        ByteArrayOutputStream item = new ByteArrayOutputStream();
        item.write(0x08);           // field 1 (msg_code), varint
        item.write(0x00);
        item.write(0x12);           // field 2 (topic), length-delimited
        writeVarint(item, name.length);
        item.write(name, 0, name.length);
        ByteArrayOutputStream body = new ByteArrayOutputStream();
        body.write(0x0a);           // field 1 (subscribe_tbl), length-delimited
        writeVarint(body, item.size());
        byte[] itemBytes = item.toByteArray();
        body.write(itemBytes, 0, itemBytes.length);
        return body.toByteArray();
    }

    // protobuf { string service_name = 1 } — what a query is likely to carry.
    private static byte[] serviceNamePayload(String service) {
        byte[] name = service.getBytes(StandardCharsets.UTF_8);
        ByteArrayOutputStream body = new ByteArrayOutputStream();
        body.write(0x0a);           // field 1, length-delimited
        writeVarint(body, name.length);
        body.write(name, 0, name.length);
        return body.toByteArray();
    }

    private static void writeVarint(ByteArrayOutputStream out, int value) {
        int v = value;
        while ((v & ~0x7f) != 0) {
            out.write((v & 0x7f) | 0x80);
            v >>>= 7;
        }
        out.write(v);
    }

    private static byte[] readFor(InputStream in, int windowMs) throws IOException {
        ByteArrayOutputStream acc = new ByteArrayOutputStream();
        long deadline = System.currentTimeMillis() + windowMs;
        byte[] chunk = new byte[8192];
        while (System.currentTimeMillis() < deadline) {
            int n;
            try {
                n = in.read(chunk);
            } catch (java.net.SocketTimeoutException timeout) {
                if (acc.size() > 0)
                    break; // got an answer, the silence after it means it's whole
                continue;  // nothing yet, keep waiting until the window ends
            }
            if (n < 0)
                break;
            acc.write(chunk, 0, n);
        }
        return acc.toByteArray();
    }

    // ---- dumping ----

    private static List<String> scanUrls(byte[] data) {
        List<String> urls = new ArrayList<>();
        Matcher m = URLS.matcher(new String(data, StandardCharsets.ISO_8859_1));
        while (m.find())
            urls.add(m.group());
        return urls;
    }

    // host==0.0.0.0/empty means "same host as the name-server"; returns {flag, port}.
    private static int[] tcpEndpoint(String url) {
        if (!url.startsWith("tcp://"))
            return null;
        String rest = url.substring("tcp://".length());
        int colon = rest.lastIndexOf(':');
        if (colon < 0)
            return null;
        try {
            int port = Integer.parseInt(rest.substring(colon + 1).replaceAll("[^0-9].*$", ""));
            String host = rest.substring(0, colon);
            boolean sameHost = host.isEmpty() || host.equals("0.0.0.0") || host.equals(QNX_HOST);
            return new int[] {sameHost ? 0 : 1, port};
        } catch (NumberFormatException bad) {
            return null;
        }
    }

    private static String printable(byte[] data) {
        StringBuilder text = new StringBuilder("  ascii: ");
        for (byte b : data) {
            int c = b & 0xff;
            text.append(c >= 0x20 && c < 0x7f ? (char) c : '.');
        }
        return text.toString();
    }

    private static String hexLine(byte[] data) {
        StringBuilder hex = new StringBuilder();
        for (byte b : data)
            hex.append(String.format(Locale.US, "%02x ", b & 0xff));
        return hex.toString().trim();
    }

    private static String hexDump(byte[] data) {
        int limit = Math.min(data.length, MAX_HEX_DUMP);
        StringBuilder out = new StringBuilder();
        for (int off = 0; off < limit; off += 16) {
            out.append(String.format(Locale.US, "  %04x  ", off));
            StringBuilder ascii = new StringBuilder();
            for (int i = 0; i < 16; i++) {
                if (off + i < limit) {
                    int c = data[off + i] & 0xff;
                    out.append(String.format(Locale.US, "%02x ", c));
                    ascii.append(c >= 0x20 && c < 0x7f ? (char) c : '.');
                } else {
                    out.append("   ");
                }
            }
            out.append(' ').append(ascii);
            if (off + 16 < limit)
                out.append('\n');
        }
        if (data.length > limit)
            out.append("\n  … ").append(data.length - limit).append(" more bytes (string scan covered them all)");
        return out.toString();
    }

    private static void closeQuietly(Socket socket) {
        try {
            socket.close();
        } catch (IOException ignored) {
        }
    }
}
