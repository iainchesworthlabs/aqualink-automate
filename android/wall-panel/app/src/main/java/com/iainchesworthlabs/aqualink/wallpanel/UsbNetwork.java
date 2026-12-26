package com.iainchesworthlabs.aqualink.wallpanel;

import android.util.Log;

import java.io.File;
import java.io.IOException;
import java.net.NetworkInterface;
import java.net.SocketException;
import java.util.concurrent.Executors;
import java.util.concurrent.RejectedExecutionException;
import java.util.concurrent.ScheduledExecutorService;
import java.util.concurrent.TimeUnit;
import java.util.function.BooleanSupplier;
import java.util.function.Predicate;

/**
 * Finds a USB network adapter that did not connect when the device started.
 *
 * <p>Some photo frames try the adapter only a few times. Then the USB port goes to sleep, and the adapter
 * stays disconnected until a person removes the plug. A port that wakes up looks for the adapter again.
 * This needs root access.
 */
final class UsbNetwork {
    /** The time that an adapter needs to connect after the port wakes up. */
    static final long RETRY_S = 12;
    static final long CHECK_S = 30;
    static final long SLOW_RETRY_S = 60;
    static final int FAST_TRIES = 20;

    private static final String TAG = "AqualinkPanel";
    private static final long COMMAND_TIMEOUT_S = 30;
    private static final String ADAPTER = "eth0";
    /** The port must sleep before it can wake up. It then stays awake. */
    private static final String WAKE_PORTS = "[ -e /sys/class/net/" + ADAPTER + " ] && exit 0;"
            + " for port in /sys/bus/usb/devices/usb*/power/control; do echo auto > $port; done; sleep 3;"
            + " for port in /sys/bus/usb/devices/usb*/power/control; do echo on > $port; done";

    private final BooleanSupplier connected;
    private final Predicate<String> rootCommand;
    private ScheduledExecutorService worker;
    private int tries;

    UsbNetwork() {
        this(UsbNetwork::hasAdapter, UsbNetwork::runAsRoot);
    }

    UsbNetwork(BooleanSupplier connected, Predicate<String> rootCommand) {
        this.connected = connected;
        this.rootCommand = rootCommand;
    }

    /** Starts or stops the checks. A call that changes nothing has no effect. */
    void setEnabled(boolean enabled) {
        if (enabled && worker == null) {
            tries = 0;
            worker = Executors.newSingleThreadScheduledExecutor();
            schedule(worker, 0);
        } else if (!enabled && worker != null) {
            worker.shutdownNow();
            worker = null;
        }
    }

    private void schedule(ScheduledExecutorService on, long delay) {
        try {
            on.schedule(() -> schedule(on, check()), delay, TimeUnit.SECONDS);
        } catch (RejectedExecutionException e) {
            Log.i(TAG, "The checks of the USB network adapter stopped");
        }
    }

    /** Wakes the USB ports if there is no adapter. Returns the seconds until the next check. */
    long check() {
        if (connected.getAsBoolean()) {
            if (tries > 0) {
                Log.i(TAG, "The USB network adapter is back; tries=" + tries);
                tries = 0;
            }
            return CHECK_S;
        }
        tries++;
        if (!rootCommand.test(WAKE_PORTS)) {
            Log.w(TAG, "Cannot wake the USB ports");
        }
        return tries < FAST_TRIES ? RETRY_S : SLOW_RETRY_S;
    }

    /** Waits for an answer, because some devices ask the person for permission. */
    static boolean hasRootAccess() {
        return runAsRoot("[ $(id -u) = 0 ]");
    }

    private static boolean hasAdapter() {
        try {
            return NetworkInterface.getByName(ADAPTER) != null;
        } catch (SocketException e) {
            return false;
        }
    }

    private static boolean runAsRoot(String command) {
        Process process = null;
        try {
            process = new ProcessBuilder("su", "-c", command)
                    .redirectErrorStream(true)
                    .redirectOutput(new File("/dev/null"))
                    .start();
            return process.waitFor(COMMAND_TIMEOUT_S, TimeUnit.SECONDS) && process.exitValue() == 0;
        } catch (IOException e) {
            return false;
        } catch (InterruptedException e) {
            Thread.currentThread().interrupt();
            return false;
        } finally {
            if (process != null) {
                process.destroy();
            }
        }
    }
}
