package com.genymobile.scrcpy;

import org.junit.Assert;
import org.junit.Test;

public class OptionsTest {

    @Test
    public void testCleanupDefaults() {
        Options options = Options.parse(BuildConfig.VERSION_NAME);
        Assert.assertTrue(options.getCleanup());
        Assert.assertEquals(0, options.getCleanupSkipMask());

        Options disabled = Options.parse(BuildConfig.VERSION_NAME, "cleanup=false");
        Assert.assertFalse(disabled.getCleanup());
        Assert.assertEquals(0, disabled.getCleanupSkipMask());
    }

    @Test
    public void testCleanupSkipMask() {
        for (int mask = 0; mask <= 0x3F; ++mask) {
            Options options = Options.parse(BuildConfig.VERSION_NAME, "cleanup_skip_mask=" + mask);
            Assert.assertTrue(options.getCleanup());
            Assert.assertEquals(mask, options.getCleanupSkipMask());
        }

        Options options = Options.parse(BuildConfig.VERSION_NAME, "cleanup_skip_mask=3");
        Assert.assertEquals(Options.CLEANUP_SKIP_SCREEN_POWER | Options.CLEANUP_SKIP_STAY_AWAKE, options.getCleanupSkipMask());
    }

    @Test(expected = IllegalArgumentException.class)
    public void testCleanupSkipMaskTooLarge() {
        Options.parse(BuildConfig.VERSION_NAME, "cleanup_skip_mask=64");
    }

    @Test(expected = IllegalArgumentException.class)
    public void testCleanupSkipMaskNegative() {
        Options.parse(BuildConfig.VERSION_NAME, "cleanup_skip_mask=-1");
    }

    @Test(expected = NumberFormatException.class)
    public void testCleanupSkipMaskNotANumber() {
        Options.parse(BuildConfig.VERSION_NAME, "cleanup_skip_mask=abc");
    }
}
