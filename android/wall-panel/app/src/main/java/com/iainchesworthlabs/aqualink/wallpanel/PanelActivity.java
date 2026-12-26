package com.iainchesworthlabs.aqualink.wallpanel;

import android.app.Activity;
import android.content.Intent;
import android.content.pm.ApplicationInfo;
import android.net.ConnectivityManager;
import android.net.Network;
import android.net.NetworkInfo;
import android.net.Uri;
import android.net.http.SslError;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.provider.Settings;
import android.util.Log;
import android.view.Gravity;
import android.view.MotionEvent;
import android.view.WindowManager;
import android.webkit.ConsoleMessage;
import android.webkit.RenderProcessGoneDetail;
import android.webkit.SslErrorHandler;
import android.webkit.WebChromeClient;
import android.webkit.WebResourceError;
import android.webkit.WebResourceRequest;
import android.webkit.WebResourceResponse;
import android.webkit.WebSettings;
import android.webkit.WebView;
import android.webkit.WebViewClient;
import android.widget.FrameLayout;
import android.widget.TextView;

import java.util.Calendar;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/** Shows the Aqualink Automate web interface on the full screen, and keeps it there. */
public class PanelActivity extends Activity implements StatusView.Actions {
    private static final String TAG = "AqualinkPanel";
    private static final int RETRY_FIRST_S = 5;
    private static final int RETRY_LONGEST_S = 60;
    private static final long HOLD_HINT_MS = 1_000;
    private static final long HOLD_MS = 4_000;
    private static final int TEST_TIMEOUT_MS = 5_000;
    private static final int CORNER_DP = 72;
    private static final int RELOAD_HOUR = 4;
    private static final float DIM_BRIGHTNESS = 0.01f;
    private static final long WAKE_MS = 60_000;

    private final Handler handler = new Handler(Looper.getMainLooper());
    private final Runnable tick = this::tick;
    private final Runnable showHoldHint = this::showHoldHint;
    private final Runnable holdDone = this::openSettings;
    private final Runnable dailyReload = this::reloadEachDay;
    private final Runnable updateBrightness = this::updateBrightness;
    private final ConnectivityManager.NetworkCallback networkCallback = new ConnectivityManager.NetworkCallback() {
        @Override
        public void onAvailable(Network network) {
            handler.post(() -> {
                if (failed) {
                    tryNow();
                }
            });
        }
    };

    private final ExecutorService worker = Executors.newSingleThreadExecutor();
    private final UsbNetwork usbNetwork = new UsbNetwork();
    private PanelSettings settings;
    private FrameLayout root;
    private StatusView status;
    private TextView holdHint;
    private WebView web;
    private String server;
    private boolean failed;
    private boolean dimmed;
    private boolean swallowTouch;
    private long wakeUntil;
    private int retryDelay = RETRY_FIRST_S;
    private int secondsLeft;
    private int attempt;

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        settings = new PanelSettings(this);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        root = new FrameLayout(this);
        status = new StatusView(this, this);
        root.addView(status);
        createHoldHint();
        setContentView(root);
        getSystemService(ConnectivityManager.class).registerDefaultNetworkCallback(networkCallback);
        scheduleDailyReload();
    }

    @Override
    protected void onResume() {
        super.onResume();
        setRequestedOrientation(settings.rotation().orientation);
        usbNetwork.setEnabled(settings.reconnectUsbNetwork());
        // A person who comes back from the settings is in front of the panel.
        wakeUntil = SystemClock.elapsedRealtime() + WAKE_MS;
        updateBrightness();
        String saved = settings.server();
        if (saved == null) {
            startActivity(new Intent(this, SetupActivity.class));
        } else if (!saved.equals(server)) {
            server = saved;
            destroyWeb();
            status.showStarting(isDemo() ? null : ServerAddress.display(server));
            tryNow();
        } else if (failed) {
            tryNow();
        }
    }

    @Override
    protected void onDestroy() {
        getSystemService(ConnectivityManager.class).unregisterNetworkCallback(networkCallback);
        attempt++;
        usbNetwork.setEnabled(false);
        worker.shutdownNow();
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
            Ui.fullScreen(getWindow().getDecorView());
        }
    }

    /**
     * A long hold in the top left corner opens the settings. The web page also gets the touch. When the
     * screen is dim, the first touch only makes it bright, because a person cannot see what they touch.
     */
    @Override
    public boolean dispatchTouchEvent(MotionEvent event) {
        int action = event.getActionMasked();
        if (action == MotionEvent.ACTION_DOWN) {
            swallowTouch = dimmed;
            wakeUntil = SystemClock.elapsedRealtime() + WAKE_MS;
            updateBrightness();
        }
        if (swallowTouch) {
            return true;
        }
        float corner = CORNER_DP * getResources().getDisplayMetrics().density;
        boolean inCorner = event.getX() < corner && event.getY() < corner;
        if (action == MotionEvent.ACTION_DOWN && inCorner) {
            handler.postDelayed(showHoldHint, HOLD_HINT_MS);
            handler.postDelayed(holdDone, HOLD_MS);
        } else if (action != MotionEvent.ACTION_MOVE || !inCorner) {
            endHold();
        }
        return super.dispatchTouchEvent(event);
    }

    private void showHoldHint() {
        holdHint.setVisibility(TextView.VISIBLE);
    }

    private void endHold() {
        handler.removeCallbacks(showHoldHint);
        handler.removeCallbacks(holdDone);
        holdHint.setVisibility(TextView.GONE);
    }

    @Override
    public void openSettings() {
        endHold();
        startActivity(new Intent(this, SettingsActivity.class));
    }

    @Override
    public void openNetworkSettings() {
        startActivity(new Intent(Settings.ACTION_WIRELESS_SETTINGS));
    }

    @Override
    public void tryNow() {
        handler.removeCallbacks(tick);
        failed = false;
        int current = ++attempt;
        if (isDemo()) {
            load(DemoAssets.URL);
            return;
        }
        status.showCountdown(0);
        // WebView can wait for minutes when no device answers, so test the server first.
        String address = server;
        worker.execute(() -> {
            ServerProbe.Result result = ServerProbe.probe(address, TEST_TIMEOUT_MS);
            handler.post(() -> {
                if (current != attempt) {
                    return;
                }
                // A person can use an address that the test does not know, for example with a login page in front.
                if (result == ServerProbe.Result.OK || result == ServerProbe.Result.NOT_AQUALINK) {
                    load(address);
                } else {
                    loadFailed(result.message);
                }
            });
        });
    }

    private void load(String url) {
        if (web == null) {
            createWeb();
        }
        web.loadUrl(url);
    }

    private boolean isDemo() {
        return PanelSettings.DEMO.equals(server);
    }

    private void loadFailed(int reason) {
        failed = true;
        NetworkInfo network = getSystemService(ConnectivityManager.class).getActiveNetworkInfo();
        if (network == null || !network.isConnected()) {
            status.showNoNetwork(settings.lastConnected());
        } else {
            status.showServerProblem(ServerAddress.display(server), reason, settings.lastConnected());
        }
        secondsLeft = retryDelay;
        retryDelay = Math.min(retryDelay * 2, RETRY_LONGEST_S);
        handler.removeCallbacks(tick);
        tick();
    }

    private void tick() {
        if (secondsLeft == 0) {
            tryNow();
            return;
        }
        status.showCountdown(secondsLeft--);
        handler.postDelayed(tick, 1_000);
    }

    private void updateBrightness() {
        handler.removeCallbacks(updateBrightness);
        Calendar now = Calendar.getInstance();
        int minute = now.get(Calendar.HOUR_OF_DAY) * 60 + now.get(Calendar.MINUTE);
        boolean night = settings.dimAtNight()
                && DimPeriod.contains(settings.dimFrom(), settings.dimUntil(), minute);
        dimmed = night && SystemClock.elapsedRealtime() >= wakeUntil;
        WindowManager.LayoutParams window = getWindow().getAttributes();
        window.screenBrightness = dimmed ? DIM_BRIGHTNESS
                : WindowManager.LayoutParams.BRIGHTNESS_OVERRIDE_NONE;
        getWindow().setAttributes(window);
        handler.postDelayed(updateBrightness, 30_000);
    }

    /** A panel stays on for months. The reload gets a new version of the interface after an update. */
    private void reloadEachDay() {
        if (server != null && !failed) {
            tryNow();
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

    private void createHoldHint() {
        Ui ui = new Ui(this);
        holdHint = ui.text(17, R.color.panel_text);
        holdHint.setText(R.string.hold_hint);
        holdHint.setPadding(ui.dp(20), ui.dp(12), ui.dp(20), ui.dp(12));
        holdHint.setBackground(ui.shape(R.color.panel_surface_raised, R.color.panel_border, 14));
        holdHint.setVisibility(TextView.GONE);
        FrameLayout.LayoutParams place = new FrameLayout.LayoutParams(FrameLayout.LayoutParams.WRAP_CONTENT,
                FrameLayout.LayoutParams.WRAP_CONTENT, Gravity.TOP | Gravity.CENTER_HORIZONTAL);
        place.topMargin = ui.dp(24);
        root.addView(holdHint, place);
    }

    private void createWeb() {
        boolean debuggable = (getApplicationInfo().flags & ApplicationInfo.FLAG_DEBUGGABLE) != 0;
        WebView.setWebContentsDebuggingEnabled(debuggable);
        web = new WebView(this);
        web.setBackgroundColor(getColor(R.color.panel_background));
        WebSettings options = web.getSettings();
        options.setJavaScriptEnabled(true);
        options.setDomStorageEnabled(true);
        options.setAllowFileAccess(false);
        options.setAllowContentAccess(false);
        web.setWebViewClient(new PanelClient());
        web.setWebChromeClient(new WebChromeClient() {
            @Override
            public boolean onConsoleMessage(ConsoleMessage message) {
                Log.i(TAG, message.messageLevel() + " " + message.message());
                return true;
            }
        });
        // Holding text selects it, and the menu for the selection stops the hold that opens the settings.
        // A text field keeps the menu, to paste a password.
        web.setOnLongClickListener(view ->
                web.getHitTestResult().getType() != WebView.HitTestResult.EDIT_TEXT_TYPE);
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
            if (request.isForMainFrame() && !failed) {
                Log.w(TAG, "Load failed: " + error.getDescription());
                loadFailed(reasonFor(error.getErrorCode()));
            }
        }

        /** The panel does not continue with a certificate that Android does not trust. */
        @Override
        public void onReceivedSslError(WebView view, SslErrorHandler ssl, SslError error) {
            ssl.cancel();
            Log.w(TAG, "Certificate problem: " + error.getPrimaryError());
            if (!failed) {
                loadFailed(R.string.reason_certificate);
            }
        }

        private int reasonFor(int code) {
            switch (code) {
                case ERROR_HOST_LOOKUP:
                    return R.string.reason_unknown_host;
                case ERROR_CONNECT:
                    return R.string.reason_refused;
                case ERROR_FAILED_SSL_HANDSHAKE:
                    return R.string.reason_certificate;
                default:
                    return R.string.reason_no_answer;
            }
        }

        /** For example, a reverse proxy that answers while the app restarts. */
        @Override
        public void onReceivedHttpError(WebView view, WebResourceRequest request, WebResourceResponse response) {
            if (request.isForMainFrame() && response.getStatusCode() >= 400) {
                Log.w(TAG, "Load failed: HTTP " + response.getStatusCode());
                loadFailed(R.string.reason_server_error);
            }
        }

        @Override
        public void onPageFinished(WebView view, String url) {
            if (!failed) {
                retryDelay = RETRY_FIRST_S;
                status.setVisibility(StatusView.GONE);
                if (!isDemo()) {
                    settings.setLastConnected(System.currentTimeMillis());
                }
            }
        }

        /** The system can stop the renderer when memory is low. Start a new one. */
        @Override
        public boolean onRenderProcessGone(WebView view, RenderProcessGoneDetail detail) {
            Log.w(TAG, "The web renderer stopped; crash=" + detail.didCrash());
            destroyWeb();
            status.showStarting(isDemo() ? null : ServerAddress.display(server));
            secondsLeft = RETRY_FIRST_S;
            handler.removeCallbacks(tick);
            tick();
            return true;
        }
    }
}
