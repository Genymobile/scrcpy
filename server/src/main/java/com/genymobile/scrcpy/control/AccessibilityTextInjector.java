package com.genymobile.scrcpy.control;

import com.genymobile.scrcpy.AndroidVersions;
import com.genymobile.scrcpy.FakeContext;
import com.genymobile.scrcpy.util.Ln;

import android.annotation.SuppressLint;
import android.app.UiAutomation;
import android.content.Context;
import android.os.Build;
import android.os.Bundle;
import android.os.HandlerThread;
import android.os.Looper;
import android.view.accessibility.AccessibilityNodeInfo;

import java.lang.reflect.Constructor;
import java.lang.reflect.Method;

/**
 * Insert text into the focused editable field via the accessibility API, without using the clipboard.
 */
public final class AccessibilityTextInjector {

    private UiAutomation uiAutomation;
    private HandlerThread thread;
    private boolean failed;

    public boolean isSupported() {
        return Build.VERSION.SDK_INT >= AndroidVersions.API_24_ANDROID_7_0;
    }

    public boolean inject(String text) {
        UiAutomation automation = getUiAutomation();
        if (automation == null) {
            return false;
        }

        AccessibilityNodeInfo node = findFocusedEditableNode(automation);
        if (node == null) {
            Ln.w("Could not inject text: no focused editable field");
            return false;
        }
        if (node.isPassword()) {
            // The current content of a password field is not exposed, so it cannot be edited
            Ln.w("Could not inject text into a password field");
            return false;
        }

        CharSequence current = node.getText();
        if (current == null || (Build.VERSION.SDK_INT >= AndroidVersions.API_26_ANDROID_8_0 && node.isShowingHintText())) {
            current = "";
        }

        int length = current.length();
        int start = node.getTextSelectionStart();
        int end = node.getTextSelectionEnd();
        if (start < 0 || end < 0 || start > length || end > length) {
            start = length;
            end = length;
        } else if (start > end) {
            int tmp = start;
            start = end;
            end = tmp;
        }

        String newText = current.subSequence(0, start) + text + current.subSequence(end, length);
        Bundle setTextArgs = new Bundle();
        setTextArgs.putCharSequence(AccessibilityNodeInfo.ACTION_ARGUMENT_SET_TEXT_CHARSEQUENCE, newText);
        if (!node.performAction(AccessibilityNodeInfo.ACTION_SET_TEXT, setTextArgs)) {
            Ln.w("Could not set text of the focused field");
            return false;
        }

        int cursor = start + text.length();
        Bundle selectionArgs = new Bundle();
        selectionArgs.putInt(AccessibilityNodeInfo.ACTION_ARGUMENT_SELECTION_START_INT, cursor);
        selectionArgs.putInt(AccessibilityNodeInfo.ACTION_ARGUMENT_SELECTION_END_INT, cursor);
        node.performAction(AccessibilityNodeInfo.ACTION_SET_SELECTION, selectionArgs);
        return true;
    }

    private static AccessibilityNodeInfo findFocusedEditableNode(UiAutomation automation) {
        AccessibilityNodeInfo node = automation.findFocus(AccessibilityNodeInfo.FOCUS_INPUT);
        if (node == null) {
            AccessibilityNodeInfo root = automation.getRootInActiveWindow();
            if (root != null) {
                node = root.findFocus(AccessibilityNodeInfo.FOCUS_INPUT);
            }
        }
        if (node == null) {
            return null;
        }

        // The cached node may not reflect the previous injection yet
        node.refresh();
        return node.isEditable() ? node : null;
    }

    private UiAutomation getUiAutomation() {
        if (uiAutomation == null && !failed) {
            try {
                uiAutomation = connectUiAutomation();
                Ln.i("Accessibility text injection enabled");
            } catch (Exception e) {
                failed = true;
                Ln.e("Could not connect UiAutomation for text injection", e);
                release();
            }
        }
        return uiAutomation;
    }

    @SuppressLint({"PrivateApi", "DiscouragedPrivateApi"})
    private UiAutomation connectUiAutomation() throws Exception {
        Class<?> connectionInterface = Class.forName("android.app.IUiAutomationConnection");
        Object connection = Class.forName("android.app.UiAutomationConnection").getConstructor().newInstance();

        UiAutomation automation;
        if (Build.VERSION.SDK_INT >= AndroidVersions.API_34_ANDROID_14) {
            Constructor<UiAutomation> ctor = UiAutomation.class.getDeclaredConstructor(Context.class, connectionInterface);
            automation = ctor.newInstance(FakeContext.get(), connection);
        } else {
            thread = new HandlerThread("scrcpy-a11y");
            thread.start();
            Constructor<UiAutomation> ctor = UiAutomation.class.getDeclaredConstructor(Looper.class, connectionInterface);
            automation = ctor.newInstance(thread.getLooper(), connection);
        }

        Method connect = UiAutomation.class.getDeclaredMethod("connect", int.class);
        connect.invoke(automation, UiAutomation.FLAG_DONT_SUPPRESS_ACCESSIBILITY_SERVICES);
        return automation;
    }

    public void release() {
        if (uiAutomation != null) {
            try {
                UiAutomation.class.getDeclaredMethod("disconnect").invoke(uiAutomation);
            } catch (Exception e) {
                Ln.w("Could not disconnect UiAutomation", e);
            }
            uiAutomation = null;
        }
        if (thread != null) {
            thread.quitSafely();
            thread = null;
        }
    }
}
