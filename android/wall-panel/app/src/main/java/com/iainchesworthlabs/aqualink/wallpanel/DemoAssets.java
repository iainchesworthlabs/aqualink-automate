package com.iainchesworthlabs.aqualink.wallpanel;

import android.content.res.AssetManager;
import android.webkit.WebResourceResponse;

import java.io.ByteArrayInputStream;
import java.io.IOException;
import java.util.Collections;
import java.util.Map;

/** Serves the web interface from the app package, for demo mode. */
final class DemoAssets {
    /** The .invalid domain never resolves, so demo mode cannot reach a real server. */
    static final String HOST = "demo.invalid";
    static final String URL = "http://" + HOST + "/index.html";

    private static final Map<String, String> MIME_TYPES = Map.of(
            "html", "text/html", "js", "application/javascript", "css", "text/css", "svg", "image/svg+xml",
            "png", "image/png", "woff2", "font/woff2", "json", "application/json");

    private DemoAssets() {
    }

    static WebResourceResponse open(AssetManager assets, String path) {
        String extension = path.substring(path.lastIndexOf('.') + 1);
        String type = MIME_TYPES.getOrDefault(extension, "text/plain");
        try {
            return new WebResourceResponse(type, "utf-8", assets.open("demo" + path));
        } catch (IOException e) {
            return new WebResourceResponse("text/plain", "utf-8", 404, "Not Found", Collections.emptyMap(),
                    new ByteArrayInputStream(new byte[0]));
        }
    }
}
