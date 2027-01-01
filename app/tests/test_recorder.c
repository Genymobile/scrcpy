#include "common.h"

#include <assert.h>

#include "recorder.h"

static void
on_ended(struct sc_recorder *recorder, bool success, void *userdata) {
    (void) recorder;
    (void) success;
    (void) userdata;
    assert(!"No recorder thread started");
}

static void
push(struct sc_packet_sink *sink, int64_t pts, bool key_frame) {
    AVPacket *packet = av_packet_alloc();
    assert(packet);
    int ret = av_new_packet(packet, 1);
    assert(!ret);
    packet->pts = packet->dts = pts;
    packet->flags = key_frame ? AV_PKT_FLAG_KEY : 0;
    enum sc_sink_result result = sink->ops->push(sink, packet);
    assert(result == SC_SINK_OK);
    // The same packet is also passed to the decoder.
    assert(packet->pts == pts);
    av_packet_free(&packet);
}

static void
check_pts(struct sc_recorder_queue *queue, int64_t pts) {
    assert(!sc_vecdeque_is_empty(queue));
    AVPacket *packet = sc_vecdeque_pop(queue);
    assert(packet->pts == pts);
    av_packet_free(&packet);
}

static void
test_pause(void) {
    struct sc_recorder rec;
    const struct sc_recorder_callbacks cbs = {.on_ended = on_ended};
    bool ok = sc_recorder_init(&rec, "test.mkv", SC_RECORD_FORMAT_MKV,
                               true, true, SC_ORIENTATION_0, &cbs, NULL);
    assert(ok);

    // Inspect the queues without a muxer thread or output file.
    rec.ctx = avformat_alloc_context();
    assert(rec.ctx);
    struct sc_packet_sink *video = &rec.video_packet_sink;
    struct sc_packet_sink *audio = &rec.audio_packet_sink;
    AVCodecParameters video_params = {.codec_type = AVMEDIA_TYPE_VIDEO};
    AVCodecParameters audio_params = {.codec_type = AVMEDIA_TYPE_AUDIO};
    ok = video->ops->open(video, &video_params, NULL);
    assert(ok);
    ok = audio->ops->open(audio, &audio_params, NULL);
    assert(ok);

    push(video, 960000, true);
    push(audio, 1020000, false);
    bool request = sc_recorder_toggle_pause(&rec);
    assert(!request);

    // Audio is ahead. Cutting at the first dropped video packet would
    // overlap audio that is already recorded.
    push(video, 1000000, false);
    push(audio, 1040000, false);
    request = sc_recorder_toggle_pause(&rec);
    assert(request);

    // Wait for a key frame. Keep audio at the key frame timestamp even
    // when the audio packet arrives first.
    push(video, 2960000, false);
    push(audio, 2980000, false);
    push(audio, 3000000, false);
    push(video, 3000000, true);
    push(audio, 3020000, false);

    check_pts(&rec.video_queue, 960000);
    check_pts(&rec.video_queue, 1040000);
    assert(sc_vecdeque_is_empty(&rec.video_queue));
    check_pts(&rec.audio_queue, 1020000);
    check_pts(&rec.audio_queue, 1040000);
    check_pts(&rec.audio_queue, 1060000);
    assert(sc_vecdeque_is_empty(&rec.audio_queue));

    avformat_free_context(rec.ctx);
    sc_recorder_destroy(&rec);
}

int
main(int argc, char *argv[]) {
    (void) argc;
    (void) argv;
    test_pause();
    return 0;
}
