#include "audio_decoder.h"
#include <algorithm>
#include <cstring>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libavutil/opt.h>
#include <libswresample/swresample.h>
}

namespace dcore {

bool AudioDecoder::open(const char* path) {
    close();
    if (avformat_open_input(&fmt_, path, nullptr, nullptr) < 0) { fmt_ = nullptr; return false; }
    if (avformat_find_stream_info(fmt_, nullptr) < 0) { close(); return false; }
    const AVCodec* codec = nullptr;
    stream_ = av_find_best_stream(fmt_, AVMEDIA_TYPE_AUDIO, -1, -1, &codec, 0);
    if (stream_ < 0 || !codec) { close(); return false; }       // video sin audio: normal
    for (unsigned i = 0; i < fmt_->nb_streams; ++i)
        if (int(i) != stream_) fmt_->streams[i]->discard = AVDISCARD_ALL;
    AVStream* st = fmt_->streams[stream_];
    dec_ = avcodec_alloc_context3(codec);
    if (!dec_ || avcodec_parameters_to_context(dec_, st->codecpar) < 0) { close(); return false; }
    dec_->pkt_timebase = st->time_base;
    if (avcodec_open2(dec_, codec, nullptr) < 0) { close(); return false; }
    sampleRate_ = dec_->sample_rate > 0 ? dec_->sample_rate : 48000;
    channels_ = std::max(1, dec_->ch_layout.nb_channels);
    if (st->duration != AV_NOPTS_VALUE && st->duration > 0)
        durationUs_ = av_rescale_q(st->duration, st->time_base, AVRational{1, 1'000'000});
    else if (fmt_->duration > 0) durationUs_ = fmt_->duration;
    // Conversión al formato que espera el mezclador: 16 bits intercalado,
    // misma tasa y mismos canales que la fuente.
    if (swr_alloc_set_opts2(&swr_, &dec_->ch_layout, AV_SAMPLE_FMT_S16, sampleRate_,
                            &dec_->ch_layout, dec_->sample_fmt, sampleRate_, 0, nullptr) < 0 || swr_init(swr_) < 0) {
        close(); return false;
    }
    frame_ = av_frame_alloc();
    pkt_ = av_packet_alloc();
    if (!frame_ || !pkt_) { close(); return false; }
    return true;
}

void AudioDecoder::close() {
    swr_free(&swr_);
    av_frame_free(&frame_);
    av_packet_free(&pkt_);
    avcodec_free_context(&dec_);
    if (fmt_) avformat_close_input(&fmt_);
    stream_ = -1; held_ = draining_ = eof_ = false; skipUntilUs_ = -1;
}

void AudioDecoder::seek(TimeUs t) {
    if (!dec_) return;
    t = std::max<TimeUs>(0, t);
    AVStream* st = fmt_->streams[stream_];
    const int64_t start = st->start_time != AV_NOPTS_VALUE ? st->start_time : 0;
    const int64_t ts = start + av_rescale_q(t, AVRational{1, 1'000'000}, st->time_base);
    if (av_seek_frame(fmt_, stream_, ts, AVSEEK_FLAG_BACKWARD) < 0) av_seek_frame(fmt_, stream_, start, AVSEEK_FLAG_BACKWARD);
    avcodec_flush_buffers(dec_);
    held_ = draining_ = eof_ = false;
    skipUntilUs_ = t;
}

int AudioDecoder::receive() {
    for (;;) {
        int r = avcodec_receive_frame(dec_, frame_);
        if (r == 0) return 0;
        if (r == AVERROR_EOF) { eof_ = true; return r; }
        if (r != AVERROR(EAGAIN)) return r;
        if (draining_) { eof_ = true; return AVERROR_EOF; }
        for (;;) {
            r = av_read_frame(fmt_, pkt_);
            if (r < 0) { draining_ = true; avcodec_send_packet(dec_, nullptr); break; }
            if (pkt_->stream_index != stream_) { av_packet_unref(pkt_); continue; }
            r = avcodec_send_packet(dec_, pkt_);
            av_packet_unref(pkt_);
            if (r < 0 && r != AVERROR(EAGAIN) && r != AVERROR_INVALIDDATA) return r;
            break;
        }
    }
}

void AudioDecoder::appendFrame(std::vector<int16_t>& out) {
    const int n = frame_->nb_samples;
    if (n <= 0) return;
    conv_.resize(size_t(n) * channels_);
    uint8_t* dst[1] = {reinterpret_cast<uint8_t*>(conv_.data())};
    const int got = swr_convert(swr_, dst, n, const_cast<const uint8_t**>(frame_->extended_data), n);
    if (got <= 0) return;
    size_t first = 0;
    if (skipUntilUs_ >= 0) {
        // Primer bloque tras un salto: se recorta lo anterior al instante pedido.
        AVStream* st = fmt_->streams[stream_];
        const int64_t start = st->start_time != AV_NOPTS_VALUE ? st->start_time : 0;
        const int64_t p = frame_->best_effort_timestamp != AV_NOPTS_VALUE ? frame_->best_effort_timestamp : frame_->pts;
        if (p != AV_NOPTS_VALUE) {
            const TimeUs fs = av_rescale_q(p - start, st->time_base, AVRational{1, 1'000'000});
            if (fs < skipUntilUs_)
                first = size_t(std::min<int64_t>(got, (skipUntilUs_ - fs) * sampleRate_ / 1'000'000));
        }
        skipUntilUs_ = -1;
    }
    out.insert(out.end(), conv_.begin() + ptrdiff_t(first * channels_), conv_.begin() + ptrdiff_t(size_t(got) * channels_));
}

bool AudioDecoder::decodeUpTo(TimeUs targetUs, std::vector<int16_t>& out) {
    if (!dec_) return false;
    AVStream* st = fmt_->streams[stream_];
    const int64_t start = st->start_time != AV_NOPTS_VALUE ? st->start_time : 0;
    for (int guard = 0; guard < 4096; ++guard) {
        if (!held_) {
            if (eof_ || receive() < 0) return false;
            held_ = true;
        }
        const int64_t p = frame_->best_effort_timestamp != AV_NOPTS_VALUE ? frame_->best_effort_timestamp : frame_->pts;
        const TimeUs fs = p == AV_NOPTS_VALUE ? 0 : av_rescale_q(p - start, st->time_base, AVRational{1, 1'000'000});
        const TimeUs fe = fs + TimeUs(frame_->nb_samples) * 1'000'000 / sampleRate_;
        if (fs >= targetUs) return true;                  // se queda guardado para el próximo pedido
        if (skipUntilUs_ < 0 || fe > skipUntilUs_) appendFrame(out);   // los anteriores al salto, fuera
        av_frame_unref(frame_);
        held_ = false;
    }
    return true;
}

// Instala la fábrica que usa el mezclador del núcleo.
void installAudioDecoderFactory() {
    setAudioDecoderFactory([] { return std::unique_ptr<IAudioDecoder>(new AudioDecoder()); });
}

} // namespace dcore
