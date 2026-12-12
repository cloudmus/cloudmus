package app.cloudmus.signin;

import android.app.Activity;

import org.mozilla.geckoview.GeckoRuntime;
import org.mozilla.geckoview.GeckoRuntimeSettings;

// The one GeckoRuntime of the process, as GeckoView allows, for the sign-in
// and the browser both.
final class Engine {
    private static GeckoRuntime runtime;
    // The scale the runtime was made with: its density is fixed from then on.
    private static float scale = 1;

    private Engine() {
    }

    // The page as large as the player's own screens: at its density, where
    // it lays itself out for that width (a 1920 px head unit at 2.0 gets a
    // 960 px page). `wanted` is the player's scale (its Theme.scale).
    static GeckoRuntime runtime(Activity activity, float wanted) {
        if (runtime == null) {
            scale = wanted;
            runtime = GeckoRuntime.create(activity.getApplicationContext(), new GeckoRuntimeSettings.Builder()
                    .displayDensityOverride(activity.getResources().getDisplayMetrics().density * wanted)
                    .build());
        }
        return runtime;
    }

    // What the runtime's density already makes up of a wanted scale.
    static float scale() {
        return scale;
    }
}
