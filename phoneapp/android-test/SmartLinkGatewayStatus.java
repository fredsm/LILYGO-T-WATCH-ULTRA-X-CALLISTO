package callisto.smartlink.test;

import android.net.ConnectivityManager;
import android.net.Network;
import android.net.NetworkCapabilities;
import java.io.IOException;

/**
 * Stage 5A-C Android interoperability helper (API 29+). Use only after the
 * secure BLE session probe and negotiated GatewayServices feature, with a
 * frame limit of at least 12. Caller serializes records and assigns transport
 * IDs; these methods do not open sockets, fetch URLs, grant permissions,
 * start an Android service, or collect network/location identifiers.
 *
 * Manifest: android.permission.ACCESS_NETWORK_STATE. The validated flag is
 * Android's last connectivity assessment, not proof of destination access.
 */
public final class SmartLinkGatewayStatus {
    private SmartLinkGatewayStatus() {}

    public static final int GATEWAY_SERVICES = 1 << 5;
    private static final int VERSION = 1, REQUEST = 0x10, REPLY = 0x11, UPDATE = 0x12;
    private static final int CONTROL = 1, SNAPSHOT = 1, HEADER = 8;
    private static final int OK = 0, DENIED = 1, UNAVAILABLE = 2, ERROR = 4;
    private static final int PRESENT = 1, INTERNET = 2, VALIDATED = 4,
            CELLULAR = 8, WIFI = 16, METERED = 32;

    private static int u16(byte[] b, int i) {
        return (b[i] & 0xff) | ((b[i + 1] & 0xff) << 8);
    }

    private static byte[] record(int kind, int id, byte[] body) {
        byte[] out = new byte[HEADER + body.length];
        out[0] = VERSION; out[1] = (byte)kind; out[2] = CONTROL; out[3] = SNAPSHOT;
        out[4] = (byte)id; out[5] = (byte)(id >>> 8);
        out[6] = (byte)body.length; out[7] = (byte)(body.length >>> 8);
        System.arraycopy(body, 0, out, HEADER, body.length);
        return out;
    }

    private static byte[] snapshot(ConnectivityManager manager) {
        if (manager == null) return new byte[]{UNAVAILABLE};
        try {
            Network active = manager.getActiveNetwork();
            NetworkCapabilities caps = active == null ? null : manager.getNetworkCapabilities(active);
            int flags = 0;
            if (caps != null) {
                flags |= PRESENT;
                if (caps.hasCapability(NetworkCapabilities.NET_CAPABILITY_INTERNET)) {
                    flags |= INTERNET;
                    if (caps.hasCapability(NetworkCapabilities.NET_CAPABILITY_VALIDATED))
                        flags |= VALIDATED;
                }
                if (caps.hasTransport(NetworkCapabilities.TRANSPORT_CELLULAR)) flags |= CELLULAR;
                if (caps.hasTransport(NetworkCapabilities.TRANSPORT_WIFI)) flags |= WIFI;
                if (!caps.hasCapability(NetworkCapabilities.NET_CAPABILITY_NOT_METERED)) flags |= METERED;
            }
            // No relay, location, or compute service is implemented or granted
            // by this fixture. The two service capability bytes are zero.
            return new byte[]{OK, 0, 0, (byte)flags};
        } catch (SecurityException denied) {
            return new byte[]{DENIED};
        } catch (RuntimeException error) {
            return new byte[]{ERROR};
        }
    }

    /** Respond to an exact watch-originated status query, preserving its ID. */
    public static byte[] answerRequest(byte[] request, ConnectivityManager manager) throws IOException {
        if (request == null || request.length != HEADER ||
                request[0] != VERSION || request[1] != REQUEST ||
                request[2] != CONTROL || request[3] != SNAPSHOT ||
                u16(request, 4) < 2 || u16(request, 6) != 0)
            throw new IOException("Invalid Smart Link gateway request");
        return record(REPLY, u16(request, 4), snapshot(manager));
    }

    /**
     * Optional bounded notification on a default-network change, only after
     * a successful correlated capability reply in the same BLE generation.
     * Caller owns NetworkCallback registration/unregistration and coalescing.
     * Returns null if status is unavailable instead of sending an invalid event.
     */
    public static byte[] networkUpdate(ConnectivityManager manager) {
        byte[] body = snapshot(manager);
        return body.length == 4 ? record(UPDATE, 0, body) : null;
    }
}
