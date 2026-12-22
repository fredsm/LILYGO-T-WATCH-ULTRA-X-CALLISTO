package callisto.smartlink.test;

import android.bluetooth.BluetoothDevice;
import android.bluetooth.BluetoothSocket;
import java.io.EOFException;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.util.Arrays;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.Future;
import java.util.concurrent.ScheduledExecutorService;
import java.util.concurrent.TimeUnit;

/**
 * Android API 29+ native CoC smoke probe, not a companion or gateway.
 * Call once from a background test thread immediately after an authenticated
 * GATT Hello/SelectTransport response with DuplexRecords negotiated. Keep
 * the same GATT connection and both subscriptions alive until completion.
 * The caller owns permissions, pairing, GATT negotiation, and cancellation.
 */
public final class SmartLinkCocProbe {
    private SmartLinkCocProbe() {}

    private static int u16(byte[] b, int i) {
        return (b[i] & 0xff) | ((b[i + 1] & 0xff) << 8);
    }

    private static void put16(byte[] b, int i, int n) {
        b[i] = (byte)n;
        b[i + 1] = (byte)(n >>> 8);
    }

    private static void readFully(InputStream in, byte[] b) throws IOException {
        int offset = 0;
        while (offset < b.length) {
            int n = in.read(b, offset, b.length - offset);
            if (n <= 0) throw new EOFException("Incomplete Smart Link record");
            offset += n;
        }
    }

    private static byte[] readRecord(InputStream in, int expectedId, int limit)
            throws IOException {
        byte[] header = new byte[4];
        readFully(in, header);
        int size = u16(header, 2);
        if (u16(header, 0) != expectedId || size < 1 || size > limit)
            throw new IOException("Invalid Smart Link record header");
        byte[] payload = new byte[size];
        readFully(in, payload);
        return payload;
    }

    private static void writeRecord(OutputStream out, int id, byte[] payload)
            throws IOException {
        // Separate header writes deliberately exercise stream segmentation;
        // the Android stack is free to coalesce them into one SDU.
        byte[] header = new byte[4];
        put16(header, 0, id);
        put16(header, 2, payload.length);
        out.write(header, 0, 2);
        out.write(header, 2, 2);
        out.write(payload);
        out.flush();
    }

    /**
     * Verifies a max-size echo and an independent watch-originated message,
     * followed by a second echo. The connected callback should prompt the
     * operator to tap "Send test" once on the watch (post to Android UI).
     * IOException / timeout is a failed session; do not retry its records.
     * Expected duration <30 s; the deadline closes the socket even if a
     * platform connect/read/write is blocked.
     */
    public static void run(BluetoothDevice device, int psm, int limit,
                           Runnable connected) throws Exception {
        if (device == null || psm < 0x80 || psm > 0xff ||
                limit < 1 || limit > 256 || connected == null)
            throw new IllegalArgumentException("Invalid negotiated parameters");

        // Secure LE socket. Never use createInsecureL2capChannel.
        try (BluetoothSocket socket = device.createL2capChannel(psm)) {
            ScheduledExecutorService deadline = Executors.newSingleThreadScheduledExecutor();
            ExecutorService reader = Executors.newSingleThreadExecutor();
            try {
                deadline.schedule(() -> {
                    try { socket.close(); } catch (IOException ignored) {}
                }, 30, TimeUnit.SECONDS);
                socket.connect();
                InputStream in = socket.getInputStream();
                OutputStream out = socket.getOutputStream();
                byte[] fixture = new byte[limit];
                for (int i = 0; i < limit; ++i) fixture[i] = (byte)i;
                byte[] watchTest = {(byte)0xa5};
                Future<?> received = reader.submit(() -> {
                    byte[] first = readRecord(in, 1, limit);
                    byte[] second = readRecord(in, 2, limit);
                    if (!((Arrays.equals(first, fixture) && Arrays.equals(second, watchTest)) ||
                          (Arrays.equals(second, fixture) && Arrays.equals(first, watchTest))))
                        throw new IOException("Missing echo or watch-originated test");
                    return null;
                });
                connected.run();
                writeRecord(out, 17, fixture);
                received.get(30, TimeUnit.SECONDS);
                byte[] small = {0x51};
                writeRecord(out, 18, small);
                if (!Arrays.equals(readRecord(in, 3, limit), small))
                    throw new IOException("Second echo mismatch");
            } finally {
                // Close before interrupting the reader so a blocked native
                // read is released as well; no stale session retry.
                try { socket.close(); } finally {
                    reader.shutdownNow();
                    deadline.shutdownNow();
                }
            }
        }
    }
}
