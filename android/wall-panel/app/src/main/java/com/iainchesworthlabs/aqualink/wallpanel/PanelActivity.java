package com.iainchesworthlabs.aqualink.wallpanel;

import android.app.Activity;
import android.content.Intent;
import android.content.pm.ApplicationInfo;
import android.net.Uri;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.util.Log;
import android.view.Gravity;
import android.view.MotionEvent;
import android.view.View;
import android.view.WindowManager;
import android.webkit.ConsoleMessage;
import android.webkit.RenderProcessGoneDetail;
import android.webkit.WebChromeClient;
import android.webkit.WebResourceError;
import android.webkit.WebResourceRequest;
import android.webkit.WebResourceResponse;
import android.webkit.WebSettings;
import android.webkit.WebView;
import android.webkit.WebViewClient;
import android.widget.Button;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.TextView;

import java.util.Calendar;

/** Shows the Aqualink Automate web interface on the full screen, and keeps it there. */
public class PanelActivity extends Activity {
    private static final String TAG = "AqualinkPanel";
    private static final long RETRY_FIRST_MS = 5_000;
    private static final long RETRY_LONGEST_MS = 60_000;
    private static final long SETUP_HOLD_MS = 5_000;
    private static final int SETUP_CORNER_DP = 72;
    private static final int RELOAD_HOUR = 4;

    private final Handler handler = new Handler(Looper.getMainLooper());
    private final Runnable load = this::load;
    private final Runnable openSetup = this::openSetup;
    private final Runnable dailyReload = this::reloadEachDay;

    private FrameLayout root;
    private LinearLayout status;
    private TextView statusText;
    private WebView web;
    private String server;
    private boolean failed;
    private long retryDelay = RETRY_FIRST_MS;

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        root = new FrameLayout(this);
        setContentView(root);
        createStatus();
        scheduleDailyReload();
    }

    @Override
    protected void onResume() {
        super.onResume();
        String saved = new PanelSettings(this).server();
        if (saved == null) {
            openSetup();
        } else if (!saved.equals(server)) {
            server = saved;
            retryDelay = RETRY_FIRST_MS;
            load();
        }
    }

    @Override
    protected void onDestroy() {
        handler.removeCallbacksAndMessages(null);
        destroyWeb();
        super.onDestroy();
    }

    /** The panel is the first screen of the device, so there is no previous screen. */
    @Override
    public void onBackPressed() {
        if (web != null && web.canGoBack()) {
            web.goBack();
        }
    }

    @Override
    public void onWindowFocusChanged(boolean focused) {
        super.onWindowFocusChanged(focused);
        if (focused) {
            getWindow().getDecorView().setSystemUiVisibility(View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY
                    | View.SYSTEM_UI_FLAG_FULLSCREEN | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
                    | View.SYSTEM_UI_FLAG_LAYOUT_STABLE | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
                    | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION);
        }
    }

    /** A long hold in the top left corner opens the setup. The web page still gets the touch. */
    @Override
    public boolean dispatchTouchEvent(MotionEvent event) {
        float corner = SETUP_CORNER_DP * getResources().getDisplayMetrics().density;
        boolean inCorner = event.getX() < corner && event.getY() < corner;
        if (event.getActionMasked() == MotionEvent.ACTION_DOWN && inCorner) {
            handler.postDelayed(openSetup, SETUP_HOLD_MS);
        } else if (event.getActionMasked() != MotionEvent.ACTION_MOVE || !inCorner) {
            handler.removeCallbacks(openSetup);
        }
        return super.dispatchTouchEvent(event);
    }

    private void openSetup() {
        startActivity(new Intent(this, SetupActivity.class));
    }

    private void load() {
        handler.removeCallbacks(load);
        failed = false;
        if (web == null) {
            createWeb();
        }
        web.loadUrl(isDemo() ? DemoAssets.URL : server);
    }

    private boolean isDemo() {
        return PanelSettings.DEMO.equals(server);
    }

    private void retryLater() {
        failed = true;
        statusText.setText(getString(R.string.offline, Uri.parse(server).getAuthority()));
        status.setVisibility(View.VISIBLE);
        handler.removeCallbacks(load);
        handler.postDelayed(load, retryDelay);
        retryDelay = Math.min(retryDelay * 2, RETRY_LONGEST_MS);
    }

    /** A panel stays on for months. The reload gets a new version of the interface after an update. */
    private void reloadEachDay() {
        if (web != null && !failed) {
            web.reload();
        }
        scheduleDailyReload();
    }

    private void scheduleDailyReload() {
        Calendar next = Calendar.getInstance();
        next.set(Calendar.HOUR_OF_DAY, RELOAD_HOUR);
        next.set(Calendar.MINUTE, 0);
        next.set(Calendar.SECOND, 0);
        if (next.getTimeInMillis() <= System.currentTimeMillis()) {
            next.add(Calendar.DAY_OF_MONTH, 1);
        }
        handler.postDelayed(dailyReload, next.getTimeInMillis() - System.currentTimeMillis());
    }

    private void createStatus() {
        status = new LinearLayout(this);
        status.setOrientation(LinearLayout.VERTICAL);
        status.setGravity(Gravity.CENTER);
        status.setBackgroundColor(getColor(R.color.panel_background));
        statusText = new TextView(this);
        statusText.setText(R.string.loading);
        statusText.setTextSize(24);
        statusText.setGravity(Gravity.CENTER);
        status.addView(statusText);
        Button change = new Button(this, null, android.R.attr.borderlessButtonStyle);
        change.setText(R.string.change_server);
        change.setOnClickListener(view -> openSetup());
        status.addView(change, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.WRAP_CONTENT,
                LinearLayout.LayoutParams.WRAP_CONTENT));
        root.addView(status);
    }

    private void createWeb() {
        boolean debuggable = (getApplicationInfo().flags & ApplicationInfo.FLAG_DEBUGGABLE) != 0;
        WebView.setWebContentsDebuggingEnabled(debuggable);
        web = new WebView(this);
        web.setBackgroundColor(getColor(R.color.panel_background));
        WebSettings settings = web.getSettings();
        settings.setJavaScriptEnabled(true);
        settings.setDomStorageEnabled(true);
        settings.setAllowFileAccess(false);
        settings.setAllowContentAccess(false);
        web.setWebViewClient(new PanelClient());
        web.setWebChromeClient(new WebChromeClient() {
            @Override
            public boolean onConsoleMessage(ConsoleMessage message) {
                Log.i(TAG, message.messageLevel() + " " + message.message());
                return true;
            }
        });
        root.addView(web, 0);
    }

    private void destroyWeb() {
        if (web != null) {
            root.removeView(web);
            web.destroy();
            web = null;
        }
    }

    private final class PanelClient extends WebViewClient {
        /** Only the configured server can open in the panel. */
        @Override
        public boolean shouldOverrideUrlLoading(WebView view, WebResourceRequest request) {
            String allowed = isDemo() ? DemoAssets.HOST : Uri.parse(server).getAuthority();
            return request.isForMainFrame() && !allowed.equalsIgnoreCase(request.getUrl().getAuthority());
        }

        @Override
        public WebResourceResponse shouldInterceptRequest(WebView view, WebResourceRequest request) {
            Uri url = request.getUrl();
            return DemoAssets.HOST.equals(url.getHost()) ? DemoAssets.open(getAssets(), url.getPath()) : null;
        }

        @Override
        public void onReceivedError(WebView view, WebResourceRequest request, WebResourceError error) {
            if (request.isForMainFrame()) {
                Log.w(TAG, "Load failed: " + error.getDescription());
                retryLater();
            }
        }

        /** For example, a reverse proxy that answers while the app restarts. */
        @Override
        public void onReceivedHttpError(WebView view, WebResourceRequest request, WebResourceResponse response) {
            if (request.isForMainFrame() && response.getStatusCode() >= 500) {
                Log.w(TAG, "Load failed: HTTP " + response.getStatusCode());
                retryLater();
            }
        }

        @Override
        public void onPageFinished(WebView view, String url) {
            if (!failed) {
                retryDelay = RETRY_FIRST_MS;
                status.setVisibility(View.GONE);
            }
        }

        /** The system can stop the renderer when memory is low. Start a new one. */
        @Override
        public boolean onRenderProcessGone(WebView view, RenderProcessGoneDetail detail) {
            Log.w(TAG, "The web renderer stopped; crash=" + detail.didCrash());
            destroyWeb();
            statusText.setText(R.string.loading);
            status.setVisibility(View.VISIBLE);
            handler.postDelayed(load, RETRY_FIRST_MS);
            return true;
        }
    }
}
