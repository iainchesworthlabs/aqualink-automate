package com.iainchesworthlabs.aqualink.wallpanel;

import android.os.Handler;
import android.os.Looper;

import java.net.Inet4Address;
import java.net.InetAddress;
import java.net.InterfaceAddress;
import java.net.NetworkInterface;
import java.net.SocketException;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.atomic.AtomicInteger;

/** Looks for servers in the local network. The server does not announce itself, so this tries each address. */
final class ServerSearch {
    interface Listener {
        void onFound(String address);

        void onFinished();
    }

    private static final int THREADS = 32;
    private static final int CONNECT_TIMEOUT_MS = 700;
    private static final int LARGEST_NETWORK_BITS = 24;

    private final Handler main = new Handler(Looper.getMainLooper());
    private final ExecutorService pool = Executors.newFixedThreadPool(THREADS);
    private final Listener listener;
    private volatile boolean cancelled;

    ServerSearch(Listener listener) {
        this.listener = listener;
    }

    void start() {
        pool.execute(() -> {
            List<String> addresses = new ArrayList<>();
            for (int port : ServerAddress.USUAL_PORTS) {
                for (String host : localHosts()) {
                    addresses.add("http://" + host + ":" + port + "/");
                }
            }
            if (addresses.isEmpty()) {
                finish();
                return;
            }
            AtomicInteger open = new AtomicInteger(addresses.size());
            for (String address : addresses) {
                if (cancelled) {
                    return;
                }
                try {
                    pool.execute(() -> {
                        if (!cancelled && ServerProbe.probe(address, CONNECT_TIMEOUT_MS) == ServerProbe.Result.OK) {
                            main.post(() -> {
                                if (!cancelled) {
                                    listener.onFound(address);
                                }
                            });
                        }
                        if (open.decrementAndGet() == 0) {
                            finish();
                        }
                    });
                } catch (java.util.concurrent.RejectedExecutionException e) {
                    return;
                }
            }
        });
    }

    void cancel() {
        cancelled = true;
        pool.shutdownNow();
    }

    private void finish() {
        main.post(() -> {
            if (!cancelled) {
                listener.onFinished();
            }
        });
        pool.shutdown();
    }

    /** Returns the other addresses in the private networks of this device. */
    private static List<String> localHosts() {
        List<String> hosts = new ArrayList<>();
        try {
            for (NetworkInterface network : Collections.list(NetworkInterface.getNetworkInterfaces())) {
                if (!network.isUp() || network.isLoopback() || network.isPointToPoint()) {
                    continue;
                }
                for (InterfaceAddress address : network.getInterfaceAddresses()) {
                    InetAddress own = address.getAddress();
                    if (own instanceof Inet4Address && own.isSiteLocalAddress()) {
                        hosts.addAll(hostsAround(own.getAddress(), address.getNetworkPrefixLength()));
                    }
                }
            }
        } catch (SocketException e) {
            return hosts;
        }
        return hosts;
    }

    /** Returns the addresses in the network of `own`. For a large network, this is only the /24 around `own`. */
    static List<String> hostsAround(byte[] own, int prefix) {
        int bits = Math.max(LARGEST_NETWORK_BITS, prefix);
        int address = (own[0] & 0xFF) << 24 | (own[1] & 0xFF) << 16 | (own[2] & 0xFF) << 8 | own[3] & 0xFF;
        int size = 1 << (32 - bits);
        int first = address & -size;
        List<String> hosts = new ArrayList<>();
        for (int offset = 1; offset < size - 1; offset++) {
            int host = first + offset;
            if (host != address) {
                hosts.add((host >>> 24) + "." + (host >>> 16 & 0xFF) + "." + (host >>> 8 & 0xFF) + "." + (host & 0xFF));
            }
        }
        return hosts;
    }
}
