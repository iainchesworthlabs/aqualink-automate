package com.iainchesworthlabs.aqualink.wallpanel;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.robolectric.Shadows.shadowOf;

import android.app.Activity;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.view.View;
import android.view.ViewGroup;
import android.widget.EditText;
import android.widget.TextView;

import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.annotation.GraphicsMode;
import org.robolectric.shadows.ShadowToast;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.util.TimeZone;

/** Operates the native screens, and saves a picture of each state in app/build/screenshots. */
@RunWith(RobolectricTestRunner.class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
public class ScreensTest {
    private static final String SERVER = "http://192.168.1.10:8080/";
    private static final long LAST_TIME = 1_798_200_000_000L;
    private static final String[][] SIZES = {
            {"landscape", "w1920dp-h1080dp-land-mdpi"}, {"portrait", "w1080dp-h1920dp-port-mdpi"}, {"phone", "w400dp-h800dp-port-xhdpi"}};

    private Context context;
    private PanelSettings settings;
    private String size;

    @Before
    public void prepare() {
        TimeZone.setDefault(TimeZone.getTimeZone("Australia/Melbourne"));
        context = RuntimeEnvironment.getApplication();
        settings = new PanelSettings(context);
    }

    @Test
    public void setupWithoutAServerHasNoCancel() throws IOException {
        for (String[] each : SIZES) {
            use(each);
            SetupActivity setup = Robolectric.buildActivity(SetupActivity.class).setup().get();
            assertNull(find(setup, R.string.cancel));
            save(setup, "setup-first");
            setup.showFound(SERVER);
            save(setup, "setup-found");
        }
    }

    @Test
    public void incorrectAddressGivesTheReason() {
        SetupActivity setup = Robolectric.buildActivity(SetupActivity.class).setup().get();
        ((EditText) setup.findViewById(R.id.server_address)).setText("my pool");
        find(setup, R.string.connect).performClick();
        assertNotNull(find(setup, R.string.address_invalid));
        assertNull(settings.server());
    }

    @Test
    public void failedTestExplainsAndCanBeIgnored() throws IOException {
        settings.setServer("http://old:8080/");
        for (String[] each : SIZES) {
            use(each);
            SetupActivity setup = Robolectric.buildActivity(SetupActivity.class).setup().get();
            assertNotNull(find(setup, R.string.cancel));
            for (ServerProbe.Result result : ServerProbe.Result.values()) {
                if (result != ServerProbe.Result.OK) {
                    setup.showFailure(result, SERVER);
                }
            }
            save(setup, "setup-failed");
            find(setup, R.string.use_anyway).performClick();
            assertEquals(SERVER, settings.server());
            assertTrue(setup.isFinishing());
        }
    }

    @Test
    public void addressFromTheCommandLineNeedsNoScreen() {
        Intent intent = new Intent(context, SetupActivity.class).putExtra(SetupActivity.EXTRA_SERVER, "10.0.0.2:8099");
        SetupActivity setup = Robolectric.buildActivity(SetupActivity.class, intent).create().get();
        assertEquals("http://10.0.0.2:8099/", settings.server());
        assertTrue(setup.isFinishing());
    }

    @Test
    public void panelWithoutAServerOpensSetup() {
        PanelActivity panel = Robolectric.buildActivity(PanelActivity.class).setup().get();
        Intent next = shadowOf(panel).getNextStartedActivity();
        assertEquals(SetupActivity.class.getName(), next.getComponent().getClassName());
    }

    @Test
    public void statusScreens() throws IOException {
        for (String[] each : SIZES) {
            use(each);
            Activity host = Robolectric.buildActivity(Activity.class).setup().get();
            StatusView status = new StatusView(host, new NoActions());
            host.setContentView(status);
            status.showStarting("192.168.1.10:8080");
            save(host, "starting");
            status.showServerProblem("192.168.1.10:8080", R.string.reason_no_answer, LAST_TIME);
            status.showCountdown(10);
            assertNull(find(host, R.string.network_settings));
            save(host, "server-not-available");
            status.showNoNetwork(0);
            status.showCountdown(1);
            assertNotNull(find(host, R.string.network_settings));
            save(host, "no-network");
        }
    }

    @Test
    public void settingsChangeTheDimPeriod() throws IOException {
        settings.setServer(SERVER);
        for (String[] each : SIZES) {
            use(each);
            settings.setDimAtNight(false);
            SettingsActivity screen = Robolectric.buildActivity(SettingsActivity.class).setup().get();
            assertNull(find(screen, R.string.dim_from));
            ((View) find(screen, R.string.dim).getParent()).performClick();
            assertTrue(settings.dimAtNight());
            assertNotNull(find(screen, R.string.dim_from));
            save(screen, "settings");
        }
    }

    @Test
    public void settingsTellIfThePanelIsTheHomeApp() {
        settings.setServer(SERVER);
        SettingsActivity screen = Robolectric.buildActivity(SettingsActivity.class).setup().get();
        assertNotNull(find(screen, R.string.home_app_selected));

        shadowOf(context.getPackageManager()).removeActivity(new ComponentName(context, PanelActivity.class));
        screen = Robolectric.buildActivity(SettingsActivity.class).setup().get();
        assertNotNull(find(screen, R.string.home_app_detail));
    }

    @Test
    public void usbNetworkNeedsRootAccessToGoOn() {
        settings.setServer(SERVER);
        SettingsActivity screen = Robolectric.buildActivity(SettingsActivity.class).setup().get();
        screen.finishUsbNetworkChange(false);
        assertEquals(context.getString(R.string.usb_network_no_root), ShadowToast.getTextOfLatestToast());
        assertFalse(settings.reconnectUsbNetwork());

        screen.finishUsbNetworkChange(true);
        assertTrue(settings.reconnectUsbNetwork());
        ((View) find(screen, R.string.usb_network).getParent()).performClick();
        assertFalse(settings.reconnectUsbNetwork());
    }

    @Test
    public void newServerForgetsTheLastConnection() {
        settings.setServer(SERVER);
        settings.setLastConnected(LAST_TIME);
        settings.setServer(SERVER);
        assertEquals(LAST_TIME, settings.lastConnected());
        settings.setServer("http://other:8080/");
        assertEquals(0, settings.lastConnected());
    }

    private void use(String[] each) {
        size = each[0];
        RuntimeEnvironment.setQualifiers("+" + each[1]);
    }

    private void save(Activity activity, String name) throws IOException {
        shadowOf(android.os.Looper.getMainLooper()).idle();
        View view = activity.findViewById(android.R.id.content);
        int width = activity.getResources().getDisplayMetrics().widthPixels;
        int height = activity.getResources().getDisplayMetrics().heightPixels;
        view.measure(View.MeasureSpec.makeMeasureSpec(width, View.MeasureSpec.EXACTLY),
                View.MeasureSpec.makeMeasureSpec(height, View.MeasureSpec.EXACTLY));
        view.layout(0, 0, width, height);
        Bitmap bitmap = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888);
        view.draw(new Canvas(bitmap));
        File folder = new File(System.getProperty("screenshots"));
        folder.mkdirs();
        try (FileOutputStream file = new FileOutputStream(new File(folder, name + "-" + size + ".png"))) {
            bitmap.compress(Bitmap.CompressFormat.PNG, 100, file);
        }
    }

    /** Returns the visible view with this text, or null. */
    private static TextView find(Activity activity, int text) {
        return find(activity.findViewById(android.R.id.content), activity.getString(text));
    }

    private static TextView find(View view, String text) {
        if (view.getVisibility() != View.VISIBLE) {
            return null;
        }
        if (view instanceof TextView && text.contentEquals(((TextView) view).getText())) {
            return (TextView) view;
        }
        if (view instanceof ViewGroup) {
            for (int i = 0; i < ((ViewGroup) view).getChildCount(); i++) {
                TextView found = find(((ViewGroup) view).getChildAt(i), text);
                if (found != null) {
                    return found;
                }
            }
        }
        return null;
    }

    private static final class NoActions implements StatusView.Actions {
        @Override
        public void tryNow() {
        }

        @Override
        public void openNetworkSettings() {
        }

        @Override
        public void openSettings() {
        }
    }
}
