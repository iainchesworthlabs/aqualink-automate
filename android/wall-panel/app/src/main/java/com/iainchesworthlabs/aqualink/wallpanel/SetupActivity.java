package com.iainchesworthlabs.aqualink.wallpanel;

import android.app.Activity;
import android.content.Intent;
import android.os.Bundle;
import android.text.InputType;
import android.view.View;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputMethodManager;
import android.widget.Button;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.TextView;

import java.util.List;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/** Finds the server or asks for its address, and saves it after a successful test. */
public class SetupActivity extends Activity {
    /** Optional address, to set up the panel with `am start` as root. */
    static final String EXTRA_SERVER = "server";
    private static final int TEST_TIMEOUT_MS = 4_000;

    private final ExecutorService worker = Executors.newSingleThreadExecutor();
    private PanelSettings settings;
    private Ui ui;
    private EditText address;
    private Button connect;
    private Button find;
    private Button useAnyway;
    private TextView message;
    private LinearLayout results;
    private ServerSearch search;

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        settings = new PanelSettings(this);
        ui = new Ui(this);
        setRequestedOrientation(settings.rotation().orientation);

        String given = getIntent().getStringExtra(EXTRA_SERVER);
        if (PanelSettings.DEMO.equals(given)) {
            save(given);
            return;
        }
        List<String> addresses = ServerAddress.candidates(given);
        if (!addresses.isEmpty()) {
            save(addresses.get(0));
            return;
        }
        createScreen();
    }

    @Override
    protected void onDestroy() {
        if (search != null) {
            search.cancel();
        }
        worker.shutdownNow();
        super.onDestroy();
    }

    /** Without a server there is nothing to go back to. */
    @Override
    public void onBackPressed() {
        if (settings.server() != null) {
            super.onBackPressed();
        }
    }

    @Override
    public void onWindowFocusChanged(boolean focused) {
        super.onWindowFocusChanged(focused);
        if (focused) {
            Ui.fullScreen(getWindow().getDecorView());
        }
    }

    private void createScreen() {
        LinearLayout card = ui.card();
        card.addView(ui.logo());
        card.addView(ui.title(R.string.setup_title), Ui.wide());
        card.addView(ui.body(R.string.setup_help), Ui.wide());

        find = ui.secondary(R.string.find);
        find.setOnClickListener(view -> find());
        card.addView(find, ui.wide(24));
        results = new LinearLayout(this);
        results.setOrientation(LinearLayout.VERTICAL);
        card.addView(results, Ui.wide());

        TextView label = ui.text(15, R.color.panel_text_dim);
        label.setText(R.string.address_label);
        card.addView(label, ui.wide(24));
        address = new EditText(this);
        address.setId(R.id.server_address);
        label.setLabelFor(R.id.server_address);
        address.setHint(R.string.address_example);
        address.setHintTextColor(ui.colour(R.color.panel_text_faint));
        address.setTextColor(ui.colour(R.color.panel_text));
        address.setTextSize(ui.textSize(20));
        address.setSingleLine(true);
        address.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_URI);
        address.setImeOptions(EditorInfo.IME_ACTION_GO | EditorInfo.IME_FLAG_NO_EXTRACT_UI);
        address.setPadding(ui.dp(18), ui.dp(14), ui.dp(18), ui.dp(14));
        address.setBackground(ui.shape(R.color.panel_background, R.color.panel_border, 14));
        address.setOnEditorActionListener((view, action, event) -> {
            connect();
            return true;
        });
        String current = settings.server();
        if (current != null && !current.equals(PanelSettings.DEMO)) {
            address.setText(ServerAddress.display(current));
        }
        card.addView(address, ui.wide(8));

        message = ui.body(0);
        message.setVisibility(View.GONE);
        message.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        card.addView(message, ui.wide(4));

        connect = ui.primary(R.string.connect);
        connect.setOnClickListener(view -> connect());
        card.addView(connect, ui.wide(16));
        useAnyway = ui.secondary(R.string.use_anyway);
        useAnyway.setVisibility(View.GONE);
        card.addView(useAnyway, ui.wide(12));

        Button demo = ui.secondary(R.string.demo);
        demo.setOnClickListener(view -> save(PanelSettings.DEMO));
        card.addView(demo, ui.wide(12));
        if (current != null) {
            Button cancel = ui.secondary(R.string.cancel);
            cancel.setOnClickListener(view -> finish());
            card.addView(cancel, ui.wide(12));
        }
        setContentView(ui.screen(card));
        // Without this, the keyboard opens immediately and hides the search button.
        card.setFocusableInTouchMode(true);
        card.requestFocus();
    }

    private void find() {
        hideKeyboard();
        results.removeAllViews();
        find.setEnabled(false);
        find.setText(R.string.finding);
        search = new ServerSearch(new ServerSearch.Listener() {
            @Override
            public void onFound(String found) {
                showFound(found);
            }

            @Override
            public void onFinished() {
                find.setEnabled(true);
                find.setText(R.string.find_again);
                if (results.getChildCount() == 0) {
                    results.addView(ui.body(R.string.found_none), Ui.wide());
                }
            }
        });
        search.start();
    }

    void showFound(String found) {
        results.addView(ui.row(ServerAddress.display(found), getString(R.string.found_detail), view -> save(found)),
                ui.wide(12));
    }

    private void connect() {
        hideKeyboard();
        useAnyway.setVisibility(View.GONE);
        List<String> addresses = ServerAddress.candidates(address.getText().toString());
        if (addresses.isEmpty()) {
            showMessage(getString(R.string.address_invalid), true);
            return;
        }
        connect.setEnabled(false);
        showMessage(getString(R.string.testing), false);
        worker.execute(() -> {
            ServerProbe.Result best = null;
            String bestAddress = null;
            for (String candidate : addresses) {
                ServerProbe.Result result = ServerProbe.probe(candidate, TEST_TIMEOUT_MS);
                if (result == ServerProbe.Result.OK) {
                    runOnUiThread(() -> save(candidate));
                    return;
                }
                // A server that answers gives a more useful reason than one that does not.
                if (best == null || result.compareTo(best) > 0) {
                    best = result;
                    bestAddress = candidate;
                }
            }
            ServerProbe.Result result = best;
            String tested = bestAddress;
            runOnUiThread(() -> showFailure(result, tested));
        });
    }

    void showFailure(ServerProbe.Result result, String tested) {
        connect.setEnabled(true);
        showMessage(getString(result.message, ServerAddress.display(tested)), true);
        useAnyway.setOnClickListener(view -> save(tested));
        useAnyway.setVisibility(View.VISIBLE);
    }

    private void showMessage(String text, boolean problem) {
        message.setText(text);
        message.setTextColor(ui.colour(problem ? R.color.panel_warning : R.color.panel_text_dim));
        message.setVisibility(View.VISIBLE);
    }

    private void hideKeyboard() {
        getSystemService(InputMethodManager.class).hideSoftInputFromWindow(address.getWindowToken(), 0);
    }

    private void save(String server) {
        settings.setServer(server);
        startActivity(new Intent(this, PanelActivity.class).addFlags(Intent.FLAG_ACTIVITY_CLEAR_TOP));
        finish();
    }
}
