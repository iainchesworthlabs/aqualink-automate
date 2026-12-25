package com.iainchesworthlabs.aqualink.wallpanel;

import android.content.Context;
import android.content.res.ColorStateList;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.RippleDrawable;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

/** Makes the native views. The colours are those of the dark theme of the web interface. */
final class Ui {
    private static final int CARD_WIDTH_DP = 640;
    private static final int TOUCH_HEIGHT_DP = 56;

    /** People look at a large display from a larger distance. */
    private static final int LARGE_DISPLAY_DP = 900;
    private static final float LARGE_DISPLAY_SCALE = 1.35f;

    final Context context;
    private final float scale;

    Ui(Context context) {
        this.context = context;
        boolean large = context.getResources().getConfiguration().smallestScreenWidthDp >= LARGE_DISPLAY_DP;
        scale = large ? LARGE_DISPLAY_SCALE : 1;
    }

    int dp(int value) {
        return Math.round(value * scale * context.getResources().getDisplayMetrics().density);
    }

    float textSize(int size) {
        return size * scale;
    }

    int colour(int id) {
        return context.getColor(id);
    }

    /** Returns a screen with one card in the centre. It scrolls if the card is too high. */
    ScrollView screen(LinearLayout card) {
        LinearLayout centre = new LinearLayout(context);
        centre.setGravity(Gravity.CENTER);
        centre.setPadding(dp(24), dp(24), dp(24), dp(24));
        int width = Math.min(dp(CARD_WIDTH_DP), context.getResources().getDisplayMetrics().widthPixels - dp(48));
        centre.addView(card, new LinearLayout.LayoutParams(width, ViewGroup.LayoutParams.WRAP_CONTENT));
        ScrollView scroll = new ScrollView(context);
        scroll.setFillViewport(true);
        scroll.setBackgroundColor(colour(R.color.panel_background));
        scroll.addView(centre);
        return scroll;
    }

    LinearLayout card() {
        LinearLayout card = new LinearLayout(context);
        card.setOrientation(LinearLayout.VERTICAL);
        card.setPadding(dp(32), dp(32), dp(32), dp(32));
        card.setBackground(shape(R.color.panel_surface, R.color.panel_border, 22));
        return card;
    }

    ImageView logo() {
        ImageView logo = new ImageView(context);
        logo.setImageResource(R.drawable.ic_logo);
        logo.setLayoutParams(new LinearLayout.LayoutParams(dp(56), dp(56)));
        return logo;
    }

    TextView title(int text) {
        TextView view = text(28, R.color.panel_text);
        view.setText(text);
        view.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
        view.setPadding(0, dp(16), 0, 0);
        return view;
    }

    TextView body(int text) {
        TextView view = text(17, R.color.panel_text_dim);
        view.setLineSpacing(0, 1.25f);
        view.setPadding(0, dp(8), 0, 0);
        if (text != 0) {
            view.setText(text);
        }
        return view;
    }

    TextView text(int size, int colour) {
        TextView view = new TextView(context);
        view.setTextSize(textSize(size));
        view.setTextColor(colour(colour));
        view.setTextAlignment(View.TEXT_ALIGNMENT_VIEW_START);
        return view;
    }

    Button primary(int text) {
        return button(text, R.color.panel_accent, R.color.panel_accent, R.color.panel_on_accent);
    }

    Button secondary(int text) {
        return button(text, R.color.panel_surface_raised, R.color.panel_border, R.color.panel_text);
    }

    private Button button(int text, int fill, int border, int label) {
        Button view = new Button(context);
        view.setText(text);
        view.setAllCaps(false);
        view.setTextSize(textSize(17));
        view.setTextColor(new ColorStateList(new int[][] {{-android.R.attr.state_enabled}, {}},
                new int[] {colour(R.color.panel_text_faint), colour(label)}));
        view.setMinHeight(dp(TOUCH_HEIGHT_DP));
        view.setPadding(dp(24), 0, dp(24), 0);
        view.setStateListAnimator(null);
        view.setBackground(new RippleDrawable(ColorStateList.valueOf(0x33FFFFFF), shape(fill, border, 14), null));
        return view;
    }

    /** Returns a row for a list: a label, a value below it, and the full width as the touch area. */
    LinearLayout row(CharSequence label, CharSequence value, View.OnClickListener action) {
        LinearLayout row = new LinearLayout(context);
        row.setOrientation(LinearLayout.VERTICAL);
        row.setGravity(Gravity.CENTER_VERTICAL);
        row.setMinimumHeight(dp(68));
        row.setPadding(dp(18), dp(10), dp(18), dp(10));
        row.setBackground(new RippleDrawable(ColorStateList.valueOf(0x33FFFFFF),
                shape(R.color.panel_surface_raised, R.color.panel_border, 14), null));
        TextView name = text(17, R.color.panel_text);
        name.setText(label);
        row.addView(name, wide());
        if (value != null) {
            TextView detail = text(15, R.color.panel_text_dim);
            detail.setText(value);
            row.addView(detail, wide());
        }
        row.setClickable(true);
        row.setFocusable(true);
        row.setOnClickListener(action);
        return row;
    }

    GradientDrawable shape(int fill, int border, int radius) {
        GradientDrawable shape = new GradientDrawable();
        shape.setColor(colour(fill));
        shape.setStroke(dp(1), colour(border));
        shape.setCornerRadius(dp(radius));
        return shape;
    }

    static LinearLayout.LayoutParams wide() {
        return new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
    }

    LinearLayout.LayoutParams wide(int top) {
        LinearLayout.LayoutParams params = wide();
        params.topMargin = dp(top);
        return params;
    }

    static void fullScreen(View decor) {
        decor.setSystemUiVisibility(View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY | View.SYSTEM_UI_FLAG_FULLSCREEN
                | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_LAYOUT_STABLE
                | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION);
    }
}
