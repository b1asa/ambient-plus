package ambientplus.hooks;

import hmgapi.hook.LoadedApp;
import hmgapi.hook.ModContext;
import hmgapi.hook.ModEntry;

/**
 * Ambient+' hooks: one thing, album art, in two of the car's apps: CarPlay (DiPO, NowPlayingHook) and Android Auto
 * (GPM, AndroidAutoHook). They only listen: nothing in either app is changed, skipped or delayed. Every other player's
 * cover comes without a hook (the app's PlayerArt).
 */
public final class AmbientPlusHooks extends ModEntry {
    static final String DIPO = "com.daudio.app.dipo", GPM = "com.google.android.projection.sink";

    @Override
    public void appLoaded(ModContext mod, LoadedApp app) {
        if (DIPO.equals(app.packageName) && (app.processName == null || DIPO.equals(app.processName))) NowPlayingHook.install(mod, app);
        else if (GPM.equals(app.packageName)) AndroidAutoHook.install(mod, app);
    }

    @Override
    public void onSettingsChanged(ModContext mod) {
        NowPlayingHook.settingsChanged(mod);
        AndroidAutoHook.settingsChanged(mod);
    }

    @Override
    public void onEnabled(ModContext mod, boolean enabled) {
        if (enabled) return;
        NowPlayingHook.stopped("Ambient+ turned off");
        AndroidAutoHook.stopped("Ambient+ turned off");
    }
}
