package com.genymobile.scrcpy.control;

import android.content.ClipData;
import android.content.ClipDescription;
import android.content.ClipboardManager;
import android.content.Context;
import android.os.Build;
import android.os.PersistableBundle;
import android.view.KeyEvent;

import com.genymobile.scrcpy.FakeContext;
import com.genymobile.scrcpy.device.Device;
import com.genymobile.scrcpy.util.Ln;

/** Serialize pastes on the control thread so each word is pasted before the next clipboard write. */
final class WindowsIme {
    private static final String LABEL = "scrcpy.IME." + java.util.UUID.randomUUID();
    private static volatile long restoredAt;

    private static ClipboardManager clipboard() {
        return (ClipboardManager) FakeContext.get().getSystemService(Context.CLIPBOARD_SERVICE);
    }

    // Ignore delayed clipboard callbacks for the temporary text and the restored clip.
    static boolean isInternalChange() {
        try {
            ClipDescription clip = clipboard().getPrimaryClipDescription();
            return clip != null && (LABEL.equals(clip.getLabel())
                    || (Build.VERSION.SDK_INT >= 26 && restoredAt > 0 && restoredAt == clip.getTimestamp()));
        } catch (RuntimeException e) {
            return false;
        }
    }

    static boolean commit(String text) {
        try {
            ClipboardManager manager = clipboard();
            ClipData previous = manager.getPrimaryClip();
            ClipData input = ClipData.newPlainText(LABEL, text);
            PersistableBundle extras = new PersistableBundle();
            extras.putBoolean("android.content.extra.IS_SENSITIVE", true);
            input.getDescription().setExtras(extras);
            manager.setPrimaryClip(input);
            try {
                ClipDescription current = manager.getPrimaryClipDescription();
                return current != null && LABEL.equals(current.getLabel())
                        && Device.pressReleaseKeycode(KeyEvent.KEYCODE_PASTE, 0, Device.INJECT_MODE_WAIT_FOR_FINISH);
            } finally {
                // Preserve any new clip copied by the user or another application.
                ClipDescription current = manager.getPrimaryClipDescription();
                if (current != null && LABEL.equals(current.getLabel())) {
                    if (previous == null && Build.VERSION.SDK_INT >= 28) {
                        manager.clearPrimaryClip();
                    } else {
                        manager.setPrimaryClip(previous != null ? previous : ClipData.newPlainText(null, ""));
                        if (Build.VERSION.SDK_INT >= 26) {
                            ClipDescription restored = manager.getPrimaryClipDescription();
                            restoredAt = restored == null ? 0 : restored.getTimestamp();
                        }
                    }
                }
            }
        } catch (RuntimeException e) {
            Ln.w("Windows IME clipboard unavailable");
            return false;
        }
    }
}
