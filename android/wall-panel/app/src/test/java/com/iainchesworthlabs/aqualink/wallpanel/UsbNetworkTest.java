package com.iainchesworthlabs.aqualink.wallpanel;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertTrue;

import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.RobolectricTestRunner;

import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;

@RunWith(RobolectricTestRunner.class)
public class UsbNetworkTest {
    private final List<String> commands = new ArrayList<>();
    private boolean connected;
    private final UsbNetwork usb = new UsbNetwork(() -> connected, commands::add);

    @Test
    public void connectedAdapterIsNotTouched() {
        connected = true;
        assertEquals(UsbNetwork.CHECK_S, usb.check());
        assertTrue(commands.isEmpty());
    }

    @Test
    public void missingAdapterWakesThePortsUntilItConnects() {
        assertEquals(UsbNetwork.RETRY_S, usb.check());
        assertEquals(UsbNetwork.RETRY_S, usb.check());
        assertEquals(2, commands.size());
        connected = true;
        assertEquals(UsbNetwork.CHECK_S, usb.check());
        assertEquals(2, commands.size());
    }

    @Test
    public void triesBecomeSlowAndAreFastAgainAfterAConnection() {
        for (int i = 1; i < UsbNetwork.FAST_TRIES; i++) {
            assertEquals(UsbNetwork.RETRY_S, usb.check());
        }
        assertEquals(UsbNetwork.SLOW_RETRY_S, usb.check());
        connected = true;
        usb.check();
        connected = false;
        assertEquals(UsbNetwork.RETRY_S, usb.check());
    }

    @Test
    public void firstCheckStartsImmediately() throws InterruptedException {
        CountDownLatch woken = new CountDownLatch(1);
        UsbNetwork started = new UsbNetwork(() -> false, command -> {
            woken.countDown();
            return true;
        });
        started.setEnabled(true);
        assertTrue(woken.await(5, TimeUnit.SECONDS));
        started.setEnabled(false);
    }
}
