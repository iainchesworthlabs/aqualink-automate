package com.iainchesworthlabs.aqualink.wallpanel;

import android.content.Context;
import android.content.SharedPreferences;
import android.net.Uri;

/** The saved address of the web interface. */
final class PanelSettings {
    static final String DEMO = "demo";
    private static final String KEY_SERVER = "server";

    private final SharedPreferences preferences;

    PanelSettings(Context context) {
        preferences = context.getSharedPreferences("panel", Context.MODE_PRIVATE);
    }

    /** Returns the address, {@link #DEMO}, or null if there is no address yet. */
    String server() {
        return preferences.getString(KEY_SERVER, null);
    }

    void setServer(String server) {
        preferences.edit().putString(KEY_SERVER, server).apply();
    }

    /** Returns the address in the format that the panel uses, or null if it is not valid. */
    static String normalise(String input) {
        String text = input == null ? "" : input.trim();
        if (text.equals(DEMO)) {
            return DEMO;
        }
        Uri uri = Uri.parse(text);
        boolean web = "http".equalsIgnoreCase(uri.getScheme()) || "https".equalsIgnoreCase(uri.getScheme());
        if (!web || uri.getHost() == null || uri.getHost().isEmpty()) {
            return null;
        }
        return text.endsWith("/") ? text : text + "/";
    }
}
