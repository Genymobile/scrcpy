package com.genymobile.scrcpy;

import org.junit.Assert;
import org.junit.Test;

public class OptionsTest {

    @Test
    public void testDesktopModeDoesNotEnableFreeform() {
        Options defaults = Options.parse(BuildConfig.VERSION_NAME, "new_display=");
        Assert.assertFalse(defaults.getVDDesktopMode());
        Assert.assertFalse(defaults.getVDEnableFreeform());

        Options desktop = Options.parse(BuildConfig.VERSION_NAME, "new_display=", "vd_desktop_mode=true");
        Assert.assertTrue(desktop.getVDDesktopMode());
        Assert.assertFalse(desktop.getVDEnableFreeform());
    }

    @Test
    public void testFreeformImpliesDesktopMode() {
        Options freeform = Options.parse(BuildConfig.VERSION_NAME, "new_display=", "vd_enable_freeform=true");
        Assert.assertTrue(freeform.getVDDesktopMode());
        Assert.assertTrue(freeform.getVDEnableFreeform());

        Options both = Options.parse(BuildConfig.VERSION_NAME, "new_display=", "vd_desktop_mode=true", "vd_enable_freeform=true");
        Assert.assertTrue(both.getVDDesktopMode());
        Assert.assertTrue(both.getVDEnableFreeform());
    }
}
