package com.genymobile.scrcpy;

import com.genymobile.scrcpy.video.CameraAspectRatio;

import org.junit.Assert;
import org.junit.Test;

public class OptionsTest {
    private static CameraAspectRatio parseCameraAspectRatio(String value) {
        return Options.parse(BuildConfig.VERSION_NAME, "camera_ar=" + value).getCameraAspectRatio();
    }

    @Test
    public void testCameraAspectRatio() {
        Assert.assertTrue(parseCameraAspectRatio("sensor").isSensor());
        Assert.assertEquals(1.6f, parseCameraAspectRatio("1.6").getAspectRatio(), 0f);
        Assert.assertEquals(4f / 3f, parseCameraAspectRatio("4:3").getAspectRatio(), 0f);
    }

    @Test
    public void testInvalidCameraAspectRatio() {
        for (String value : new String[]{"0", "-0.0", "NaN", "Infinity", "1e50", "0:3", "4:0"}) {
            Assert.assertThrows(value, IllegalArgumentException.class, () -> parseCameraAspectRatio(value));
        }
    }

    @Test
    public void testInvalidCameraAspectRatioFormat() {
        for (String value : new String[]{"4:", "4:3:", "4:3:2", ":"}) {
            Assert.assertThrows(value, IllegalArgumentException.class, () -> parseCameraAspectRatio(value));
        }
    }
}
