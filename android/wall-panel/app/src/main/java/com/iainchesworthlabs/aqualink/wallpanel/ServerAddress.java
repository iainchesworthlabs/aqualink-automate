package com.iainchesworthlabs.aqualink.wallpanel;

import java.net.URI;
import java.net.URISyntaxException;
import java.util.ArrayList;
import java.util.List;

/** Changes the text that a person enters into addresses of the web interface. */
final class ServerAddress {
    /** The default HTTP port of the app, and the port of the Home Assistant add-on. */
    static final int[] USUAL_PORTS = {8080, 8099};

    private ServerAddress() {
    }

    /**
     * Returns the addresses to try, in order. An address without a scheme uses HTTP, and an address
     * without a scheme and a port uses the usual ports. The list is empty if the text is not an address.
     */
    static List<String> candidates(String input) {
        List<String> result = new ArrayList<>();
        String text = input == null ? "" : input.trim();
        boolean hasScheme = text.contains("://");
        URI uri;
        try {
            uri = new URI(hasScheme ? text : "http://" + text);
        } catch (URISyntaxException e) {
            return result;
        }
        boolean web = "http".equalsIgnoreCase(uri.getScheme()) || "https".equalsIgnoreCase(uri.getScheme());
        if (!web || uri.getHost() == null || uri.getUserInfo() != null) {
            return result;
        }
        String path = uri.getRawPath() == null || uri.getRawPath().isEmpty() ? "/" : uri.getRawPath();
        path = path.endsWith("/") ? path : path + "/";
        String scheme = uri.getScheme().toLowerCase(java.util.Locale.ROOT) + "://";
        if (uri.getPort() == -1 && !hasScheme) {
            for (int port : USUAL_PORTS) {
                result.add(scheme + uri.getHost() + ":" + port + path);
            }
        }
        result.add(scheme + uri.getHost() + (uri.getPort() == -1 ? "" : ":" + uri.getPort()) + path);
        return result;
    }

    /** Returns the short form for the screen, without the scheme and the last slash. */
    static String display(String address) {
        String text = address.replaceFirst("^http://", "");
        return text.endsWith("/") ? text.substring(0, text.length() - 1) : text;
    }
}
