package com.genymobile.scrcpy.audio;

import com.genymobile.scrcpy.AndroidVersions;
import com.genymobile.scrcpy.FakeContext;

import android.annotation.TargetApi;
import android.content.Context;
import android.media.AudioManager;
import android.os.Handler;
import android.os.HandlerThread;

/**
 * Execute an action (from a separate thread) every time a phone call starts.
 */
@TargetApi(AndroidVersions.API_31_ANDROID_12)
public final class PhoneCallMonitor {

    // Let the system configure the audio of the phone call
    private static final int DELAY_MS = 500;

    private final AudioManager audioManager = (AudioManager) FakeContext.get().getSystemService(Context.AUDIO_SERVICE);
    private final HandlerThread thread = new HandlerThread("phone-call");
    private final Runnable action;

    private AudioManager.OnModeChangedListener listener;

    public PhoneCallMonitor(Runnable action) {
        this.action = action;
    }

    public void start() {
        thread.start();
        Handler handler = new Handler(thread.getLooper());
        listener = mode -> {
            handler.removeCallbacks(action);
            if (mode == AudioManager.MODE_IN_CALL) {
                handler.postDelayed(action, DELAY_MS);
            }
        };
        audioManager.addOnModeChangedListener(handler::post, listener);
    }

    public void stop() {
        audioManager.removeOnModeChangedListener(listener);
        thread.quit();
    }

    /**
     * Once stopped, wait for the completion of the action if it is being executed.
     */
    public void join() throws InterruptedException {
        thread.join();
    }
}
