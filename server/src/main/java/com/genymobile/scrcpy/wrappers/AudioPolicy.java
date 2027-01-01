package com.genymobile.scrcpy.wrappers;

import com.genymobile.scrcpy.AndroidVersions;
import com.genymobile.scrcpy.FakeContext;
import com.genymobile.scrcpy.util.Ln;

import android.annotation.SuppressLint;
import android.annotation.TargetApi;
import android.content.Context;
import android.media.AudioAttributes;
import android.media.AudioFormat;
import android.media.AudioManager;
import android.media.AudioRecord;
import android.media.AudioTrack;

import java.lang.reflect.Method;
import java.util.ArrayList;
import java.util.List;

/**
 * Wrapper around the hidden class {@code android.media.audiopolicy.AudioPolicy}, containing a single "loop back" audio mix.
 */
@TargetApi(AndroidVersions.API_33_ANDROID_13)
@SuppressLint("PrivateApi")
public final class AudioPolicy {

    private final Class<?> audioPolicyClass; // android.media.audiopolicy.AudioPolicy.class
    private final Class<?> audioMixClass; // android.media.audiopolicy.AudioMix.class

    private final Object audioPolicy; // instance of hidden class android.media.audiopolicy.AudioPolicy
    private final Object audioMix; // instance of hidden class android.media.audiopolicy.AudioMix

    private AudioPolicy(String mixRoleName, String matchRuleName, List<AudioAttributes> attributesList, boolean captureVoiceCommunication,
            AudioFormat format, String routeFlagName) throws ReflectiveOperationException {
        Class<?> audioMixingRuleClass = Class.forName("android.media.audiopolicy.AudioMixingRule");
        Class<?> audioMixingRuleBuilderClass = Class.forName("android.media.audiopolicy.AudioMixingRule$Builder");

        // AudioMixingRule.Builder audioMixingRuleBuilder = new AudioMixingRule.Builder();
        Object audioMixingRuleBuilder = audioMixingRuleBuilderClass.getConstructor().newInstance();

        // audioMixingRuleBuilder.setTargetMixRole(mixRole);
        int mixRole = audioMixingRuleClass.getField(mixRoleName).getInt(null);
        audioMixingRuleBuilderClass.getMethod("setTargetMixRole", int.class).invoke(audioMixingRuleBuilder, mixRole);

        if (captureVoiceCommunication) {
            // audioMixingRuleBuilder.voiceCommunicationCaptureAllowed(true);
            audioMixingRuleBuilderClass.getMethod("voiceCommunicationCaptureAllowed", boolean.class).invoke(audioMixingRuleBuilder, true);
        }

        int matchRule = audioMixingRuleClass.getField(matchRuleName).getInt(null);
        Method addMixRuleMethod = audioMixingRuleBuilderClass.getMethod("addMixRule", int.class, Object.class);
        for (AudioAttributes attributes : attributesList) {
            // audioMixingRuleBuilder.addMixRule(matchRule, attributes);
            addMixRuleMethod.invoke(audioMixingRuleBuilder, matchRule, attributes);
        }

        // AudioMixingRule audioMixingRule = audioMixingRuleBuilder.build();
        Object audioMixingRule = audioMixingRuleBuilderClass.getMethod("build").invoke(audioMixingRuleBuilder);

        audioMixClass = Class.forName("android.media.audiopolicy.AudioMix");
        Class<?> audioMixBuilderClass = Class.forName("android.media.audiopolicy.AudioMix$Builder");

        // AudioMix.Builder audioMixBuilder = new AudioMix.Builder(audioMixingRule);
        Object audioMixBuilder = audioMixBuilderClass.getConstructor(audioMixingRuleClass).newInstance(audioMixingRule);

        // audioMixBuilder.setFormat(format);
        audioMixBuilderClass.getMethod("setFormat", AudioFormat.class).invoke(audioMixBuilder, format);

        // audioMixBuilder.setRouteFlags(routeFlags);
        int routeFlags = audioMixClass.getField(routeFlagName).getInt(null);
        audioMixBuilderClass.getMethod("setRouteFlags", int.class).invoke(audioMixBuilder, routeFlags);

        // AudioMix audioMix = audioMixBuilder.build();
        audioMix = audioMixBuilderClass.getMethod("build").invoke(audioMixBuilder);

        audioPolicyClass = Class.forName("android.media.audiopolicy.AudioPolicy");
        Class<?> audioPolicyBuilderClass = Class.forName("android.media.audiopolicy.AudioPolicy$Builder");

        // AudioPolicy.Builder audioPolicyBuilder = new AudioPolicy.Builder(context);
        Object audioPolicyBuilder = audioPolicyBuilderClass.getConstructor(Context.class).newInstance(FakeContext.get());

        // audioPolicyBuilder.addMix(audioMix);
        audioPolicyBuilderClass.getMethod("addMix", audioMixClass).invoke(audioPolicyBuilder, audioMix);

        // AudioPolicy audioPolicy = audioPolicyBuilder.build();
        audioPolicy = audioPolicyBuilderClass.getMethod("build").invoke(audioPolicyBuilder);
    }

    /**
     * Create an audio policy to capture the audio played by all apps.
     *
     * @param usages the usages to capture ({@code AudioAttributes.USAGE_*})
     * @param format the audio format
     * @param keepPlayingOnDevice whether the captured audio must still be played on the device
     */
    public static AudioPolicy createPlaybackCapture(List<Integer> usages, AudioFormat format, boolean keepPlayingOnDevice)
            throws ReflectiveOperationException {
        List<AudioAttributes> attributesList = new ArrayList<>();
        for (int usage : usages) {
            attributesList.add(new AudioAttributes.Builder().setUsage(usage).build());
        }

        boolean captureVoiceCommunication = usages.contains(AudioAttributes.USAGE_VOICE_COMMUNICATION);
        String routeFlagName = keepPlayingOnDevice ? "ROUTE_FLAG_LOOP_BACK_RENDER" : "ROUTE_FLAG_LOOP_BACK";
        return new AudioPolicy("MIX_ROLE_PLAYERS", "RULE_MATCH_ATTRIBUTE_USAGE", attributesList, captureVoiceCommunication, format, routeFlagName);
    }

    /**
     * Create an audio policy to replace the audio recorded by all apps.
     *
     * @param capturePresets the audio sources to replace ({@code MediaRecorder.AudioSource.*})
     * @param format the audio format
     */
    public static AudioPolicy createRecordInjection(List<Integer> capturePresets, AudioFormat format) throws ReflectiveOperationException {
        Method setCapturePresetMethod = AudioAttributes.Builder.class.getMethod("setCapturePreset", int.class);
        List<AudioAttributes> attributesList = new ArrayList<>();
        for (int capturePreset : capturePresets) {
            AudioAttributes.Builder builder = new AudioAttributes.Builder();
            // builder.setCapturePreset(capturePreset);
            setCapturePresetMethod.invoke(builder, capturePreset);
            attributesList.add(builder.build());
        }

        return new AudioPolicy("MIX_ROLE_INJECTOR", "RULE_MATCH_ATTRIBUTE_CAPTURE_PRESET", attributesList, false, format, "ROUTE_FLAG_LOOP_BACK");
    }

    public void register() throws ReflectiveOperationException {
        // AudioManager.registerAudioPolicyStatic(audioPolicy);
        Method method = AudioManager.class.getDeclaredMethod("registerAudioPolicyStatic", audioPolicyClass);
        method.setAccessible(true);
        int result = (int) method.invoke(null, audioPolicy);
        if (result != 0) {
            throw new RuntimeException("registerAudioPolicy() returned " + result);
        }
    }

    public void unregister() {
        try {
            // AudioManager.unregisterAudioPolicyAsyncStatic(audioPolicy);
            Method method = AudioManager.class.getDeclaredMethod("unregisterAudioPolicyAsyncStatic", audioPolicyClass);
            method.setAccessible(true);
            method.invoke(null, audioPolicy);
        } catch (ReflectiveOperationException e) {
            Ln.e("Could not unregister audio policy", e);
        }
    }

    /**
     * Create an {@link AudioRecord} to read the captured audio (the policy must be registered).
     */
    public AudioRecord createAudioRecordSink() throws ReflectiveOperationException {
        // return audioPolicy.createAudioRecordSink(audioMix);
        return (AudioRecord) audioPolicyClass.getMethod("createAudioRecordSink", audioMixClass).invoke(audioPolicy, audioMix);
    }

    /**
     * Create an {@link AudioTrack} to write the injected audio (the policy must be registered).
     */
    public AudioTrack createAudioTrackSource() throws ReflectiveOperationException {
        // return audioPolicy.createAudioTrackSource(audioMix);
        return (AudioTrack) audioPolicyClass.getMethod("createAudioTrackSource", audioMixClass).invoke(audioPolicy, audioMix);
    }
}
