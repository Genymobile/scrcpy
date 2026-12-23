#include "microphone.h"

#include <assert.h>
#include <stdint.h>
#include <SDL3/SDL_error.h>
#include <SDL3/SDL_hints.h>

#include "util/log.h"

// The format expected by the server: raw 16-bit little-endian, mono
#define SC_MICROPHONE_SAMPLE_RATE 48000
#define SC_MICROPHONE_BYTES_PER_MS (SC_MICROPHONE_SAMPLE_RATE / 1000 * 2)

// Capture blocks of 10ms
#define SC_MICROPHONE_BLOCK_SAMPLES "480"
#define SC_MICROPHONE_BLOCK_SIZE (10 * SC_MICROPHONE_BYTES_PER_MS)

// If more audio is pending (because the connection is stalled), drop it to keep
// the latency low
#define SC_MICROPHONE_MAX_PENDING_SIZE (100 * SC_MICROPHONE_BYTES_PER_MS)

// Called from an SDL thread which must not be blocked, so let another thread
// send the audio samples
static void SDLCALL
sc_microphone_stream_callback(void *userdata, SDL_AudioStream *stream,
                              int additional_amount, int total_amount) {
    (void) additional_amount;
    (void) total_amount;

    struct sc_microphone *mic = userdata;

    if (SDL_GetAudioStreamAvailable(stream) > SC_MICROPHONE_MAX_PENDING_SIZE) {
        LOGD("Microphone audio is not sent fast enough, dropping samples");
        SDL_ClearAudioStream(stream);
    }

    sc_mutex_lock(&mic->mutex);
    mic->data_available = true;
    sc_cond_signal(&mic->cond);
    sc_mutex_unlock(&mic->mutex);
}

bool
sc_microphone_init(struct sc_microphone *mic, sc_socket socket,
                   const struct sc_microphone_callbacks *cbs,
                   void *cbs_userdata) {
    bool ok = sc_mutex_init(&mic->mutex);
    if (!ok) {
        return false;
    }

    ok = sc_cond_init(&mic->cond);
    if (!ok) {
        goto error_destroy_mutex;
    }

    mic->socket = socket;
    mic->data_available = false;
    mic->stopped = false;

    assert(cbs && cbs->on_ended);
    mic->cbs = cbs;
    mic->cbs_userdata = cbs_userdata;

    if (!SDL_SetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES,
                     SC_MICROPHONE_BLOCK_SAMPLES)) {
        LOGW("Could not set microphone buffer size");
    }

    static const SDL_AudioSpec spec = {
        .freq = SC_MICROPHONE_SAMPLE_RATE,
        .format = SDL_AUDIO_S16LE,
        .channels = 1,
    };

    // The device is paused until sc_microphone_start()
    mic->stream =
        SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_RECORDING, &spec,
                                  sc_microphone_stream_callback, mic);
    if (!mic->stream) {
        LOGE("Could not open microphone: %s", SDL_GetError());
        goto error_destroy_cond;
    }

    return true;

error_destroy_cond:
    sc_cond_destroy(&mic->cond);
error_destroy_mutex:
    sc_mutex_destroy(&mic->mutex);

    return false;
}

void
sc_microphone_destroy(struct sc_microphone *mic) {
    // Also close the audio device
    SDL_DestroyAudioStream(mic->stream);
    sc_cond_destroy(&mic->cond);
    sc_mutex_destroy(&mic->mutex);
}

static int
run_microphone(void *data) {
    struct sc_microphone *mic = data;

    uint8_t block[SC_MICROPHONE_BLOCK_SIZE];
    bool error = false;

    for (;;) {
        int len = SDL_GetAudioStreamData(mic->stream, block, sizeof(block));
        if (len < 0) {
            LOGE("Could not read microphone: %s", SDL_GetError());
            error = true;
            break;
        }

        if (len) {
            ssize_t w = net_send_all(mic->socket, block, len);
            if (w != len) {
                LOGD("Microphone stopped (socket closed)");
                break;
            }
            continue;
        }

        // All available samples have been sent
        sc_mutex_lock(&mic->mutex);
        while (!mic->stopped && !mic->data_available) {
            sc_cond_wait(&mic->cond, &mic->mutex);
        }
        mic->data_available = false;
        bool stopped = mic->stopped;
        sc_mutex_unlock(&mic->mutex);

        if (stopped) {
            LOGD("Microphone stopped");
            break;
        }
    }

    mic->cbs->on_ended(mic, error, mic->cbs_userdata);

    return 0;
}

bool
sc_microphone_start(struct sc_microphone *mic) {
    LOGD("Starting microphone thread");

    bool ok = sc_thread_create(&mic->thread, run_microphone, "scrcpy-mic", mic);
    if (!ok) {
        LOGE("Could not start microphone thread");
        return false;
    }

    ok = SDL_ResumeAudioStreamDevice(mic->stream);
    if (!ok) {
        LOGE("Could not start microphone: %s", SDL_GetError());
        sc_microphone_stop(mic);
        sc_microphone_join(mic);
        return false;
    }

    return true;
}

void
sc_microphone_stop(struct sc_microphone *mic) {
    sc_mutex_lock(&mic->mutex);
    mic->stopped = true;
    sc_cond_signal(&mic->cond);
    sc_mutex_unlock(&mic->mutex);
}

void
sc_microphone_join(struct sc_microphone *mic) {
    sc_thread_join(&mic->thread, NULL);
}
