package com.iainchesworthlabs.aqualink.wallpanel;

import android.content.Context;
import android.content.SharedPreferences;
import android.content.pm.ActivityInfo;

/** The saved settings of the panel. */
final class PanelSettings {
    /** The value of {@link #server()} in demo mode. */
    static final String DEMO = "demo";

    enum Rotation {
        AUTOMATIC(ActivityInfo.SCREEN_ORIENTATION_FULL_USER, R.string.rotation_automatic),
        LANDSCAPE(ActivityInfo.SCREEN_ORIENTATION_LANDSCAPE, R.string.rotation_landscape),
        LANDSCAPE_REVERSED(ActivityInfo.SCREEN_ORIENTATION_REVERSE_LANDSCAPE, R.string.rotation_landscape_reversed),
        PORTRAIT(ActivityInfo.SCREEN_ORIENTATION_PORTRAIT, R.string.rotation_portrait),
        PORTRAIT_REVERSED(ActivityInfo.SCREEN_ORIENTATION_REVERSE_PORTRAIT, R.string.rotation_portrait_reversed);

        final int orientation;
        final int label;

        Rotation(int orientation, int label) {
            this.orientation = orientation;
            this.label = label;
        }
    }

    private static final String SERVER = "server";
    private static final String ROTATION = "rotation";
    private static final String DIM = "dim";
    private static final String DIM_FROM = "dim_from";
    private static final String DIM_UNTIL = "dim_until";
    private static final String RECONNECT_USB_NETWORK = "reconnect_usb_network";
    private static final String LAST_CONNECTED = "last_connected";

    private final SharedPreferences preferences;

    PanelSettings(Context context) {
        preferences = context.getSharedPreferences("panel", Context.MODE_PRIVATE);
    }

    /** Returns the address, {@link #DEMO}, or null if there is no address yet. */
    String server() {
        return preferences.getString(SERVER, null);
    }

    void setServer(String server) {
        SharedPreferences.Editor editor = preferences.edit();
        if (!server.equals(server())) {
            editor.remove(LAST_CONNECTED);
        }
        editor.putString(SERVER, server).apply();
    }

    Rotation rotation() {
        try {
            return Rotation.valueOf(preferences.getString(ROTATION, Rotation.AUTOMATIC.name()));
        } catch (IllegalArgumentException e) {
            return Rotation.AUTOMATIC;
        }
    }

    void setRotation(Rotation rotation) {
        preferences.edit().putString(ROTATION, rotation.name()).apply();
    }

    boolean dimAtNight() {
        return preferences.getBoolean(DIM, false);
    }

    void setDimAtNight(boolean dim) {
        preferences.edit().putBoolean(DIM, dim).apply();
    }

    /** The dim period starts at this minute of the day. */
    int dimFrom() {
        return preferences.getInt(DIM_FROM, 22 * 60);
    }

    void setDimFrom(int minute) {
        preferences.edit().putInt(DIM_FROM, minute).apply();
    }

    /** The dim period ends at this minute of the day. */
    int dimUntil() {
        return preferences.getInt(DIM_UNTIL, 6 * 60);
    }

    void setDimUntil(int minute) {
        preferences.edit().putInt(DIM_UNTIL, minute).apply();
    }

    /** See {@link UsbNetwork}. */
    boolean reconnectUsbNetwork() {
        return preferences.getBoolean(RECONNECT_USB_NETWORK, false);
    }

    void setReconnectUsbNetwork(boolean reconnect) {
        preferences.edit().putBoolean(RECONNECT_USB_NETWORK, reconnect).apply();
    }

    /** Returns the time of the last successful load in milliseconds, or 0. */
    long lastConnected() {
        return preferences.getLong(LAST_CONNECTED, 0);
    }

    void setLastConnected(long time) {
        preferences.edit().putLong(LAST_CONNECTED, time).apply();
    }
}
