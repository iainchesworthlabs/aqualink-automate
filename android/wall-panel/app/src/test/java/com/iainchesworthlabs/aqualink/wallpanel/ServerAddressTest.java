package com.iainchesworthlabs.aqualink.wallpanel;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

import org.junit.Test;

import java.util.Arrays;
import java.util.Collections;

public class ServerAddressTest {
    @Test
    public void addressWithoutSchemeAndPortTriesTheUsualPorts() {
        assertEquals(Arrays.asList("http://pool.local:8080/", "http://pool.local:8099/", "http://pool.local/"),
                ServerAddress.candidates(" pool.local "));
    }

    @Test
    public void completeAddressIsUsedAsItIs() {
        assertEquals(Collections.singletonList("http://10.0.0.2:8099/"), ServerAddress.candidates("10.0.0.2:8099"));
        assertEquals(Collections.singletonList("https://pool.example/"), ServerAddress.candidates("https://pool.example"));
        assertEquals(Collections.singletonList("https://ha.example/pool/"),
                ServerAddress.candidates("HTTPS://ha.example/pool"));
    }

    @Test
    public void otherTextIsNotAnAddress() {
        for (String text : new String[] {null, "", "  ", "my pool", "ftp://host", "http://", "http://user:pw@host", "file:///etc"}) {
            assertTrue(String.valueOf(text), ServerAddress.candidates(text).isEmpty());
        }
    }

    @Test
    public void displayOmitsWhatAPersonDoesNotNeed() {
        assertEquals("10.0.0.2:8080", ServerAddress.display("http://10.0.0.2:8080/"));
        assertEquals("https://pool.example", ServerAddress.display("https://pool.example/"));
    }

    @Test
    public void searchUsesTheLocalNetworkWithoutThisDevice() {
        java.util.List<String> hosts = ServerSearch.hostsAround(new byte[] {(byte) 192, (byte) 168, 1, (byte) 220}, 24);
        assertEquals(253, hosts.size());
        assertEquals("192.168.1.1", hosts.get(0));
        assertEquals("192.168.1.254", hosts.get(252));
        assertFalse(hosts.contains("192.168.1.220"));
        assertEquals(253, ServerSearch.hostsAround(new byte[] {10, 1, 2, 3}, 8).size());
        assertEquals(5, ServerSearch.hostsAround(new byte[] {10, 1, 2, 3}, 29).size());
    }

    @Test
    public void dimPeriodCanContinueAfterMidnight() {
        assertTrue(DimPeriod.contains(22 * 60, 6 * 60, 23 * 60));
        assertTrue(DimPeriod.contains(22 * 60, 6 * 60, 5 * 60 + 59));
        assertFalse(DimPeriod.contains(22 * 60, 6 * 60, 6 * 60));
        assertTrue(DimPeriod.contains(60, 120, 60));
        assertFalse(DimPeriod.contains(60, 120, 120));
        assertFalse(DimPeriod.contains(60, 60, 60));
    }
}
