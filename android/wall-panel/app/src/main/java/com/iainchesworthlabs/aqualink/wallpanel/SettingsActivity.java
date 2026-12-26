package com.iainchesworthlabs.aqualink.wallpanel;

import android.app.Activity;
import android.app.AlertDialog;
import android.app.TimePickerDialog;
import android.content.ActivityNotFoundException;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.content.pm.ResolveInfo;
import android.os.Bundle;
import android.provider.Settings;
import android.text.format.DateFormat;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.TextView;
import android.widget.Toast;

import java.util.Calendar;
import java.util.function.IntConsumer;

/** The settings of the panel, and the way to the Android settings when the panel is the home app. */
public class SettingsActivity extends Activity {
    private PanelSettings settings;
    private Ui ui;

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        settings = new PanelSettings(this);
        ui = new Ui(this);
    }

    @Override
    protected void onResume() {
        super.onResume();
        show();
    }

    @Override
    public void onWindowFocusChanged(boolean focused) {
        super.onWindowFocusChanged(focused);
        if (focused) {
            Ui.fullScreen(getWindow().getDecorView());
        }
    }

    private void show() {
        setRequestedOrientation(settings.rotation().orientation);
        LinearLayout card = ui.card();
        TextView title = ui.title(R.string.panel_settings);
        title.setPadding(0, 0, 0, ui.dp(8));
        card.addView(title, Ui.wide());

        String server = settings.server();
        String shown = server == null ? getString(R.string.server_none)
                : server.equals(PanelSettings.DEMO) ? getString(R.string.server_demo) : ServerAddress.display(server);
        add(card, R.string.server, shown, () -> startActivity(new Intent(this, SetupActivity.class)));
        add(card, R.string.rotation, getString(settings.rotation().label), this::chooseRotation);
        add(card, R.string.dim, getString(settings.dimAtNight() ? R.string.on : R.string.off), () -> {
            settings.setDimAtNight(!settings.dimAtNight());
            show();
        });
        if (settings.dimAtNight()) {
            add(card, R.string.dim_from, time(settings.dimFrom()),
                    () -> chooseTime(settings.dimFrom(), settings::setDimFrom));
            add(card, R.string.dim_until, time(settings.dimUntil()),
                    () -> chooseTime(settings.dimUntil(), settings::setDimUntil));
        }
        add(card, R.string.network_settings, null, () -> open(Settings.ACTION_WIRELESS_SETTINGS));
        add(card, R.string.usb_network, getString(settings.reconnectUsbNetwork() ? R.string.on : R.string.off),
                this::changeUsbNetwork);
        add(card, R.string.home_app, getString(isHomeApp() ? R.string.home_app_selected : R.string.home_app_detail), () -> open(Settings.ACTION_HOME_SETTINGS));
        add(card, R.string.android_settings, null, () -> open(Settings.ACTION_SETTINGS));

        Button done = ui.primary(R.string.done);
        done.setOnClickListener(view -> finish());
        card.addView(done, ui.wide(24));
        TextView version = ui.text(14, R.color.panel_text_faint);
        version.setText(getString(R.string.version, BuildConfig.VERSION_NAME));
        card.addView(version, ui.wide(16));
        setContentView(ui.screen(card));
    }

    /** The function does nothing without root access, so examine this before it goes on. */
    private void changeUsbNetwork() {
        if (settings.reconnectUsbNetwork()) {
            settings.setReconnectUsbNetwork(false);
            show();
            return;
        }
        new Thread(() -> {
            boolean root = UsbNetwork.hasRootAccess();
            runOnUiThread(() -> finishUsbNetworkChange(root));
        }).start();
    }

    void finishUsbNetworkChange(boolean root) {
        if (isDestroyed()) {
            return;
        }
        if (root) {
            settings.setReconnectUsbNetwork(true);
            show();
        } else {
            Toast.makeText(this, R.string.usb_network_no_root, Toast.LENGTH_LONG).show();
        }
    }

    private void add(LinearLayout card, int label, String value, Runnable action) {
        card.addView(ui.row(getString(label), value, view -> action.run()), ui.wide(12));
    }

    private void chooseRotation() {
        PanelSettings.Rotation[] all = PanelSettings.Rotation.values();
        CharSequence[] labels = new CharSequence[all.length];
        for (int i = 0; i < all.length; i++) {
            labels[i] = getString(all[i].label);
        }
        new AlertDialog.Builder(this)
                .setTitle(R.string.rotation)
                .setSingleChoiceItems(labels, settings.rotation().ordinal(), (dialog, which) -> {
                    settings.setRotation(all[which]);
                    dialog.dismiss();
                    show();
                })
                .setNegativeButton(R.string.cancel, null)
                .show();
    }

    private void chooseTime(int current, IntConsumer save) {
        new TimePickerDialog(this, (picker, hour, minute) -> {
            save.accept(hour * 60 + minute);
            show();
        }, current / 60, current % 60, DateFormat.is24HourFormat(this)).show();
    }

    private String time(int minuteOfDay) {
        Calendar calendar = Calendar.getInstance();
        calendar.set(Calendar.HOUR_OF_DAY, minuteOfDay / 60);
        calendar.set(Calendar.MINUTE, minuteOfDay % 60);
        return DateFormat.getTimeFormat(this).format(calendar.getTime());
    }

    private boolean isHomeApp() {
        Intent home = new Intent(Intent.ACTION_MAIN).addCategory(Intent.CATEGORY_HOME);
        ResolveInfo current = getPackageManager().resolveActivity(home, PackageManager.MATCH_DEFAULT_ONLY);
        return current != null && getPackageName().equals(current.activityInfo.packageName);
    }

    /** Some photo frames do not have all the screens of the Android settings. */
    private void open(String action) {
        try {
            startActivity(new Intent(action));
        } catch (ActivityNotFoundException e) {
            Toast.makeText(this, R.string.settings_missing, Toast.LENGTH_LONG).show();
        }
    }
}
