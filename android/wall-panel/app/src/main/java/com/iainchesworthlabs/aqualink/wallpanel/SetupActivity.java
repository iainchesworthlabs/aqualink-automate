package com.iainchesworthlabs.aqualink.wallpanel;

import android.app.Activity;
import android.os.Bundle;
import android.text.InputType;
import android.view.Gravity;
import android.view.inputmethod.EditorInfo;
import android.widget.Button;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.TextView;

/** Asks for the address of the web interface. */
public class SetupActivity extends Activity {
    /** Optional address, to set up the panel with `am start` as root. */
    static final String EXTRA_SERVER = "server";

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        String given = PanelSettings.normalise(getIntent().getStringExtra(EXTRA_SERVER));
        if (given != null) {
            save(given);
            return;
        }

        int space = Math.round(24 * getResources().getDisplayMetrics().density);
        LinearLayout form = new LinearLayout(this);
        form.setOrientation(LinearLayout.VERTICAL);
        form.setGravity(Gravity.CENTER);
        form.setPadding(space, space, space, space);

        TextView title = new TextView(this);
        title.setText(R.string.setup_title);
        title.setTextSize(28);
        form.addView(title);

        TextView help = new TextView(this);
        help.setText(R.string.setup_help);
        help.setTextSize(16);
        help.setPadding(0, space / 2, 0, space);
        help.setMaxWidth(space * 24);
        form.addView(help);

        EditText address = new EditText(this);
        address.setHint(R.string.setup_hint);
        address.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_URI);
        address.setImeOptions(EditorInfo.IME_ACTION_GO);
        address.setMinWidth(space * 18);
        String current = new PanelSettings(this).server();
        if (current != null && !current.equals(PanelSettings.DEMO)) {
            address.setText(current);
        }
        form.addView(address, wrap());

        Button connect = new Button(this);
        connect.setText(R.string.connect);
        connect.setOnClickListener(view -> submit(address));
        address.setOnEditorActionListener((view, action, event) -> {
            submit(address);
            return true;
        });
        form.addView(connect, wrap());

        Button demo = new Button(this, null, android.R.attr.borderlessButtonStyle);
        demo.setText(R.string.demo);
        demo.setOnClickListener(view -> save(PanelSettings.DEMO));
        form.addView(demo, wrap());

        setContentView(form);
    }

    private static LinearLayout.LayoutParams wrap() {
        return new LinearLayout.LayoutParams(LinearLayout.LayoutParams.WRAP_CONTENT,
                LinearLayout.LayoutParams.WRAP_CONTENT);
    }

    private void submit(EditText address) {
        String server = PanelSettings.normalise(address.getText().toString());
        if (server == null) {
            address.setError(getString(R.string.setup_invalid));
            return;
        }
        save(server);
    }

    private void save(String server) {
        new PanelSettings(this).setServer(server);
        startActivity(new android.content.Intent(this, PanelActivity.class));
        finish();
    }
}
