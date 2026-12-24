package com.genymobile.scrcpy.audio;

import com.genymobile.scrcpy.AndroidVersions;
import com.genymobile.scrcpy.util.Ln;
import com.genymobile.scrcpy.wrappers.AudioPolicy;

import android.annotation.TargetApi;
import android.media.AudioAttributes;
import android.media.AudioRecord;
import android.media.MediaCodec;
import android.os.Build;

import java.nio.ByteBuffer;
import java.util.ArrayList;
import java.util.List;

public final class AudioPlaybackCapture implements AudioCapture {

    private final boolean keepPlayingOnDevice;

    private AudioPolicy audioPolicy;

    private AudioRecord recorder;
    private AudioRecordReader reader;

    public AudioPlaybackCapture(boolean keepPlayingOnDevice) {
        this.keepPlayingOnDevice = keepPlayingOnDevice;
    }

    private AudioRecord createAudioRecord() throws AudioCaptureException {
        // See <https://github.com/Genymobile/scrcpy/issues/4380>
        List<Integer> usages = new ArrayList<>();
        usages.add(AudioAttributes.USAGE_ALARM);
        usages.add(AudioAttributes.USAGE_ASSISTANCE_ACCESSIBILITY);
        usages.add(AudioAttributes.USAGE_ASSISTANCE_NAVIGATION_GUIDANCE);
        usages.add(AudioAttributes.USAGE_ASSISTANCE_SONIFICATION);
        usages.add(AudioAttributes.USAGE_ASSISTANT);
        usages.add(AudioAttributes.USAGE_GAME);
        usages.add(AudioAttributes.USAGE_MEDIA);
        usages.add(AudioAttributes.USAGE_NOTIFICATION);
        usages.add(AudioAttributes.USAGE_NOTIFICATION_EVENT);
        usages.add(AudioAttributes.USAGE_NOTIFICATION_RINGTONE);
        usages.add(AudioAttributes.USAGE_UNKNOWN);
        usages.add(AudioAttributes.USAGE_VOICE_COMMUNICATION_SIGNALLING);

        if (Build.VERSION.SDK_INT >= AndroidVersions.API_34_ANDROID_14) {
            // Capturing USAGE_VOICE_COMMUNICATION requires the CAPTURE_VOICE_COMMUNICATION_OUTPUT permission, which is granted to the shell only
            // since Android 14
            usages.add(AudioAttributes.USAGE_VOICE_COMMUNICATION);
        }

        try {
            AudioPolicy policy = AudioPolicy.createPlaybackCapture(usages, AudioConfig.createAudioFormat(), keepPlayingOnDevice);
            policy.register();

            // Keep the AudioPolicy instance to unregister on stop()
            audioPolicy = policy;

            return policy.createAudioRecordSink();
        } catch (Exception e) {
            Ln.e("Could not capture audio playback", e);
            throw new AudioCaptureException();
        }
    }

    @Override
    public void checkCompatibility() throws AudioCaptureException {
        if (Build.VERSION.SDK_INT < AndroidVersions.API_33_ANDROID_13) {
            Ln.w("Audio disabled: audio playback capture source not supported before Android 13");
            throw new AudioCaptureException();
        }
    }

    @Override
    public void start() throws AudioCaptureException {
        recorder = createAudioRecord();
        recorder.startRecording();
        reader = new AudioRecordReader(recorder);
    }

    @Override
    public void stop() {
        if (recorder != null) {
            // Will call .stop() if necessary, without throwing an IllegalStateException
            recorder.release();
        }
        if (audioPolicy != null) {
            audioPolicy.unregister();
        }
    }

    @Override
    @TargetApi(AndroidVersions.API_24_ANDROID_7_0)
    public int read(ByteBuffer outDirectBuffer, MediaCodec.BufferInfo outBufferInfo) {
        return reader.read(outDirectBuffer, outBufferInfo);
    }
}
