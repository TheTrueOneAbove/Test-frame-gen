// Implemented by PrivilegedService, which Shizuku runs as the shell (or root) user.
package io.github.thetrueoneabove.framegen;

import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.Surface;

interface IPrivilegedService {
    /** Reserved by Shizuku: called when the service is unbound with remove = true. */
    void destroy() = 16777114;

    /** Creates a private virtual display rendering into surface. Returns the display id or -1. */
    int createDisplay(in Surface surface, int width, int height, int densityDpi) = 1;

    /** Launches component on the display. Returns null on success, else an error message. */
    String launchApp(int displayId, String component, boolean restart) = 2;

    /** Injects a touch event (already in display coordinates) into the display. */
    oneway void injectMotion(in MotionEvent event, int displayId) = 3;

    /** Injects a key press (down + up) into the display. */
    oneway void injectKey(int keyCode, int displayId) = 4;

    /** Releases the display; its apps move back to the main screen. */
    void releaseDisplay() = 5;

    /** Enables the given accessibility service and allows restricted settings for the package. */
    String enableAccessibility(String component, String packageName) = 6;

    /** Last error message of createDisplay. */
    String lastError() = 7;

    /** uid the service runs as (2000 = shell, 0 = root). */
    int uid() = 8;

    /**
     * Sets Meta Quest tuning properties (VR Boost). Only the debug.oculus.* keys listed in
     * VrProfile.KEYS are accepted; values must be small numbers or empty (= game default).
     * Returns null on success, else an error message.
     */
    String setTuningProps(in String[] keys, in String[] values) = 9;

    /** Reads tuning properties: one "key=value" line per key (allowed keys only). */
    String getTuningProps(in String[] keys) = 10;

    /** Stops an app (am force-stop) so it re-reads the tuning properties on its next start. */
    String forceStop(String packageName) = 11;

    /** Injects a keyboard event (DeX / Bluetooth keyboard) into the display. */
    oneway void injectKeyEvent(in KeyEvent event, int displayId) = 12;

    /**
     * Asks Android's display manager to prefer the given mode on a monitor
     * ("cmd display set-user-preferred-display-mode W H HZ DISPLAY"). The vendor
     * (e.g. Samsung DeX) can still cap the refresh rate. Returns null or an error.
     */
    String setPreferredDisplayMode(int displayId, int width, int height, float refreshRate) = 13;

    /** Removes the preferred mode set by setPreferredDisplayMode. Returns null or an error. */
    String clearPreferredDisplayMode(int displayId) = 14;

    /** Root only: returns the GPU devfreq governor, then sets it to value unless empty. Errors start with "!". */
    String gpuGovernor(String value) = 15;

    /** Closes cached background apps (am kill-all). Returns null or an error. */
    String freeMemory() = 16;
}
