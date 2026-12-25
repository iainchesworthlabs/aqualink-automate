package com.iainchesworthlabs.aqualink.wallpanel;

import android.content.Context;
import android.text.format.DateUtils;
import android.view.View;
import android.view.accessibility.AccessibilityEvent;
import android.widget.Button;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.TextView;

/** The screen that the panel shows when it cannot show the web interface. */
final class StatusView extends FrameLayout {
    interface Actions {
        void tryNow();

        void openNetworkSettings();

        void openSettings();
    }

    private final TextView title;
    private final TextView detail;
    private final TextView hint;
    private final TextView lastConnected;
    private final TextView countdown;
    private final LinearLayout buttons;
    private final Button network;

    StatusView(Context context, Actions actions) {
        super(context);
        Ui ui = new Ui(context);
        LinearLayout card = ui.card();
        card.addView(ui.logo());
        title = ui.title(R.string.starting_title);
        detail = ui.body(0);
        hint = ui.body(0);
        lastConnected = ui.body(0);
        countdown = ui.body(0);
        countdown.setTextColor(ui.colour(R.color.panel_accent));
        for (View view : new View[] {title, detail, hint, lastConnected, countdown}) {
            card.addView(view, Ui.wide());
        }
        buttons = new LinearLayout(context);
        buttons.setOrientation(LinearLayout.VERTICAL);
        Button tryNow = ui.primary(R.string.try_now);
        tryNow.setOnClickListener(view -> actions.tryNow());
        network = ui.secondary(R.string.network_settings);
        network.setOnClickListener(view -> actions.openNetworkSettings());
        Button settings = ui.secondary(R.string.panel_settings);
        settings.setOnClickListener(view -> actions.openSettings());
        buttons.addView(tryNow, ui.wide(24));
        buttons.addView(network, ui.wide(12));
        buttons.addView(settings, ui.wide(12));
        card.addView(buttons, Ui.wide());
        addView(ui.screen(card));
        setClickable(true);
    }

    /** Shows the first load. There are no buttons, because the load usually takes only some seconds. */
    void showStarting(String server) {
        title.setText(R.string.starting_title);
        set(detail, server == null ? null : getContext().getString(R.string.starting_detail, server));
        set(hint, null);
        set(lastConnected, null);
        set(countdown, null);
        buttons.setVisibility(GONE);
        setVisibility(VISIBLE);
    }

    void showNoNetwork(long lastTime) {
        show(R.string.no_network_title, getContext().getString(R.string.no_network_detail),
                getContext().getString(R.string.no_network_hint), lastTime);
        network.setVisibility(VISIBLE);
    }

    void showServerProblem(String server, int reason, long lastTime) {
        show(R.string.offline_title, getContext().getString(reason, server),
                getContext().getString(R.string.offline_hint), lastTime);
        network.setVisibility(GONE);
    }

    void showCountdown(int seconds) {
        set(countdown, seconds > 0
                ? getResources().getQuantityString(R.plurals.trying_again, seconds, seconds)
                : getContext().getString(R.string.trying_now));
    }

    private void show(int heading, String problem, String advice, long lastTime) {
        boolean changed = getVisibility() != VISIBLE || !getContext().getString(heading).contentEquals(title.getText());
        title.setText(heading);
        set(detail, problem);
        set(hint, advice);
        set(lastConnected, lastTime == 0 ? null : getContext().getString(R.string.last_connected,
                DateUtils.formatDateTime(getContext(), lastTime, DateUtils.FORMAT_SHOW_WEEKDAY
                        | DateUtils.FORMAT_SHOW_DATE | DateUtils.FORMAT_SHOW_TIME)));
        buttons.setVisibility(VISIBLE);
        setVisibility(VISIBLE);
        if (changed) {
            title.sendAccessibilityEvent(AccessibilityEvent.TYPE_VIEW_FOCUSED);
        }
    }

    private static void set(TextView view, String text) {
        view.setText(text);
        view.setVisibility(text == null ? GONE : VISIBLE);
    }
}
