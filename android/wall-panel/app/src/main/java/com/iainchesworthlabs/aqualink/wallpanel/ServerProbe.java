package com.iainchesworthlabs.aqualink.wallpanel;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.net.ConnectException;
import java.net.HttpURLConnection;
import java.net.NoRouteToHostException;
import java.net.SocketTimeoutException;
import java.net.URL;
import java.net.UnknownHostException;
import java.nio.charset.StandardCharsets;

import javax.net.ssl.SSLException;

/** Examines if an address is an Aqualink Automate server. The calls block, so do not use the main thread. */
final class ServerProbe {
    enum Result {
        OK(0),
        UNKNOWN_HOST(R.string.reason_unknown_host),
        REFUSED(R.string.reason_refused),
        NO_ANSWER(R.string.reason_no_answer),
        CERTIFICATE(R.string.reason_certificate),
        SERVER_ERROR(R.string.reason_server_error),
        NOT_AQUALINK(R.string.reason_not_aqualink);

        /** The text for the screen. */
        final int message;

        Result(int message) {
            this.message = message;
        }
    }

    private static final int READ_LIMIT = 64 * 1024;

    private ServerProbe() {
    }

    static Result probe(String address, int timeoutMs) {
        try {
            // This route is always open, also when the server requires a login.
            Response health = get(address + "api/health", timeoutMs);
            if (health.status >= 500) {
                return Result.SERVER_ERROR;
            }
            if (health.status != 200 || !health.body.contains("uptime_seconds")) {
                return Result.NOT_AQUALINK;
            }
            Response page = get(address, timeoutMs);
            return page.status == 200 && page.body.contains("Aqualink") ? Result.OK : Result.NOT_AQUALINK;
        } catch (UnknownHostException e) {
            return Result.UNKNOWN_HOST;
        } catch (SSLException e) {
            return Result.CERTIFICATE;
        } catch (SocketTimeoutException | NoRouteToHostException e) {
            return Result.NO_ANSWER;
        } catch (ConnectException e) {
            // Android also uses this exception, with a cause, when no device has the address.
            String reason = String.valueOf(e.getMessage()) + e.getCause();
            return reason.contains("ECONNREFUSED") || reason.contains("refused") ? Result.REFUSED : Result.NO_ANSWER;
        } catch (IOException e) {
            return Result.NOT_AQUALINK;
        }
    }

    private static Response get(String address, int timeoutMs) throws IOException {
        HttpURLConnection connection = (HttpURLConnection) new URL(address).openConnection();
        connection.setConnectTimeout(timeoutMs);
        connection.setReadTimeout(Math.max(timeoutMs, 3000));
        connection.setUseCaches(false);
        connection.setInstanceFollowRedirects(true);
        try {
            int status = connection.getResponseCode();
            InputStream stream = status >= 400 ? connection.getErrorStream() : connection.getInputStream();
            return new Response(status, stream == null ? "" : read(stream));
        } finally {
            connection.disconnect();
        }
    }

    private static String read(InputStream stream) throws IOException {
        ByteArrayOutputStream bytes = new ByteArrayOutputStream();
        byte[] buffer = new byte[4096];
        int count;
        while (bytes.size() < READ_LIMIT && (count = stream.read(buffer)) > 0) {
            bytes.write(buffer, 0, count);
        }
        return new String(bytes.toByteArray(), StandardCharsets.UTF_8);
    }

    private static final class Response {
        final int status;
        final String body;

        Response(int status, String body) {
            this.status = status;
            this.body = body;
        }
    }
}
