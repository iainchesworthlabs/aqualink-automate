package com.iainchesworthlabs.aqualink.wallpanel;

import static org.junit.Assert.assertEquals;

import org.junit.After;
import org.junit.Before;
import org.junit.Test;

import java.io.BufferedReader;
import java.io.IOException;
import java.io.InputStreamReader;
import java.net.InetAddress;
import java.net.ServerSocket;
import java.net.Socket;
import java.nio.charset.StandardCharsets;
import java.util.HashMap;
import java.util.Map;

public class ServerProbeTest {
    private final Map<String, String> pages = new HashMap<>();
    private ServerSocket server;

    @Before
    public void start() throws IOException {
        server = new ServerSocket(0, 5, InetAddress.getLoopbackAddress());
        new Thread(this::answer).start();
    }

    @After
    public void stop() throws IOException {
        server.close();
    }

    @Test
    public void recognisesTheServer() {
        serve("/api/health", 200, "{\"status\":\"ok\",\"uptime_seconds\":12}");
        serve("/", 200, "<title>Aqualink Automate</title>");
        assertEquals(ServerProbe.Result.OK, probe());
    }

    @Test
    public void otherWebServerIsNotTheServer() {
        serve("/", 200, "Welcome to my router");
        assertEquals(ServerProbe.Result.NOT_AQUALINK, probe());
    }

    @Test
    public void proxyInFrontOfAStoppedServer() {
        serve("/", 502, "Bad gateway");
        assertEquals(ServerProbe.Result.SERVER_ERROR, probe());
    }

    @Test
    public void closedPort() throws IOException {
        int port;
        try (ServerSocket socket = new ServerSocket(0, 1, InetAddress.getLoopbackAddress())) {
            port = socket.getLocalPort();
        }
        assertEquals(ServerProbe.Result.REFUSED, ServerProbe.probe("http://127.0.0.1:" + port + "/", 2000));
    }

    @Test
    public void deviceThatDoesNotAnswer() throws IOException {
        try (ServerSocket socket = new ServerSocket(0, 1, InetAddress.getLoopbackAddress())) {
            String address = "http://127.0.0.1:" + socket.getLocalPort() + "/";
            assertEquals(ServerProbe.Result.NO_ANSWER, ServerProbe.probe(address, 300));
        }
    }

    @Test
    public void unknownName() {
        assertEquals(ServerProbe.Result.UNKNOWN_HOST, ServerProbe.probe("http://pool.invalid:8080/", 2000));
    }

    private ServerProbe.Result probe() {
        return ServerProbe.probe("http://127.0.0.1:" + server.getLocalPort() + "/", 2000);
    }

    private void serve(String path, int status, String body) {
        pages.put(path, "HTTP/1.1 " + status + " Status\r\nConnection: close\r\n\r\n" + body);
    }

    /** Sends the page for the path. For a path without a page, it sends the start page, or 404. */
    private void answer() {
        while (true) {
            try (Socket client = server.accept()) {
                BufferedReader reader = new BufferedReader(new InputStreamReader(client.getInputStream()));
                String path = reader.readLine().split(" ")[1];
                while (!reader.readLine().isEmpty()) {
                    // Ignore the headers.
                }
                String page = pages.getOrDefault(path, pages.getOrDefault("/", "HTTP/1.1 404 None\r\n\r\n"));
                client.getOutputStream().write(page.getBytes(StandardCharsets.UTF_8));
            } catch (IOException e) {
                return;
            }
        }
    }
}
