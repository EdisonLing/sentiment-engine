// SPDX-License-Identifier: GPL-2.0-or-later

#include "test_media.hpp"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
}

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <stdexcept>

namespace sentiment::test {

namespace {

// throws if the FFmpeg call returned an error
void check(int code, const char* step)
{
    if (code < 0) {
        throw std::runtime_error{std::string{"test media: "} + step};
    }
}

struct InputClose {
    void operator()(AVFormatContext* context) const noexcept { avformat_close_input(&context); }
};

// an output context that closes its file and frees itself
struct OutputFree {
    void operator()(AVFormatContext* context) const noexcept
    {
        if (context) {
            avio_closep(&context->pb);
            avformat_free_context(context);
        }
    }
};

// adds a stereo AAC-LC track at 48 kHz, which needs its two-byte AudioSpecificConfig
void add_audio_track(AVFormatContext* output, const std::string& title)
{
    AVStream* stream = avformat_new_stream(output, nullptr);
    AVCodecParameters* parameters = stream->codecpar;
    parameters->codec_type = AVMEDIA_TYPE_AUDIO;
    parameters->codec_id = AV_CODEC_ID_AAC;
    parameters->sample_rate = 48000;
    av_channel_layout_default(&parameters->ch_layout, 2);
    parameters->frame_size = 1024;
    parameters->extradata = static_cast<std::uint8_t*>(av_mallocz(2 + AV_INPUT_BUFFER_PADDING_SIZE));
    parameters->extradata[0] = 0x11;
    parameters->extradata[1] = 0x90;
    parameters->extradata_size = 2;
    stream->time_base = AVRational{1, 48000};
    av_dict_set(&stream->metadata, "title", title.c_str(), 0);
}

// adds an MPEG-4 video track, small and at 25 frames per second
void add_video_track(AVFormatContext* output)
{
    AVStream* stream = avformat_new_stream(output, nullptr);
    AVCodecParameters* parameters = stream->codecpar;
    parameters->codec_type = AVMEDIA_TYPE_VIDEO;
    parameters->codec_id = AV_CODEC_ID_MPEG4;
    parameters->width = 64;
    parameters->height = 48;
    stream->time_base = AVRational{1, 25};
}

// writes one packet with the payload to the stream
void write_packet(AVFormatContext* output, int stream_index, std::int64_t pts, std::int64_t duration,
                  const std::string& payload)
{
    AVPacket* packet = av_packet_alloc();
    check(av_new_packet(packet, static_cast<int>(payload.size())), "can't allocate a packet");
    std::copy(payload.begin(), payload.end(), packet->data);
    packet->stream_index = stream_index;
    packet->pts = pts;
    packet->dts = pts;
    packet->duration = duration;
    packet->flags |= AV_PKT_FLAG_KEY;
    const int result = av_interleaved_write_frame(output, packet);
    av_packet_free(&packet);
    check(result, "can't write a packet");
}

} // namespace

// unique per track and packet, and of varying length
std::string test_audio_payload(int track, int index)
{
    return "audio-" + std::to_string(track) + "-" + std::to_string(index) + std::string(index % 7, '.');
}

// unique per track
std::string test_audio_title(int track)
{
    return "track " + std::to_string(track);
}

// video and audio packets are interleaved, one of each per step
void write_test_media(const std::filesystem::path& path, const TestMedia& media)
{
    AVFormatContext* raw = nullptr;
    const std::string name = path.string();
    check(avformat_alloc_output_context2(&raw, nullptr, "mp4", name.c_str()), "can't create the output");
    const std::unique_ptr<AVFormatContext, OutputFree> output{raw};

    int video_index = -1;
    if (media.video) {
        add_video_track(output.get());
        video_index = static_cast<int>(output->nb_streams) - 1;
    }
    const int first_audio = static_cast<int>(output->nb_streams);
    for (int track = 0; track < media.audio_tracks; ++track) {
        add_audio_track(output.get(), test_audio_title(track));
    }

    check(avio_open(&output->pb, name.c_str(), AVIO_FLAG_WRITE), "can't open the file");
    check(avformat_write_header(output.get(), nullptr), "can't write the header");
    // the muxer may change the time bases while writing the header
    for (int i = 0; i < media.audio_packets; ++i) {
        for (int track = 0; track < media.audio_tracks; ++track) {
            const AVRational base = output->streams[first_audio + track]->time_base;
            write_packet(output.get(), first_audio + track, av_rescale_q(i * 1024, AVRational{1, 48000}, base),
                         av_rescale_q(1024, AVRational{1, 48000}, base), test_audio_payload(track, i));
        }
        if (video_index >= 0) {
            const AVRational base = output->streams[video_index]->time_base;
            write_packet(output.get(), video_index, av_rescale_q(i * 1024, AVRational{1, 48000}, base),
                         av_rescale_q(1024, AVRational{1, 48000}, base), "video-frame");
        }
    }
    check(av_write_trailer(output.get()), "can't finish the file");
}

// reads every packet, which is cheap for the small files the tests write
MediaContents read_media_contents(const std::filesystem::path& path)
{
    AVFormatContext* raw = nullptr;
    const std::string name = path.string();
    check(avformat_open_input(&raw, name.c_str(), nullptr, nullptr), "can't open the file");
    const std::unique_ptr<AVFormatContext, InputClose> input{raw};
    check(avformat_find_stream_info(input.get(), nullptr), "can't read the streams");

    MediaContents contents;
    contents.tracks = static_cast<int>(input->nb_streams);
    // which of the audio tracks each stream is, or -1
    std::vector<int> track_of(input->nb_streams, -1);
    for (unsigned i = 0; i < input->nb_streams; ++i) {
        if (input->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_AUDIO) {
            // where FFmpeg finds the title of an MP4's track, and of an M4A's
            const AVDictionary* tags = input->streams[i]->metadata;
            const AVDictionaryEntry* title = av_dict_get(tags, "name", nullptr, 0);
            if (title == nullptr) {
                title = av_dict_get(tags, "handler_name", nullptr, 0);
            }
            track_of[i] = static_cast<int>(contents.audio.size());
            contents.audio.push_back({title != nullptr ? title->value : "", {}});
        }
    }
    AVPacket* packet = av_packet_alloc();
    while (av_read_frame(input.get(), packet) >= 0) {
        if (const int track = track_of.at(packet->stream_index); track >= 0) {
            contents.audio[track].packets.emplace_back(reinterpret_cast<const char*>(packet->data),
                                                       static_cast<std::size_t>(packet->size));
        }
        av_packet_unref(packet);
    }
    av_packet_free(&packet);
    return contents;
}

struct CodecContextFree {
    void operator()(AVCodecContext* context) const noexcept { avcodec_free_context(&context); }
};

// decodes packets of the first video stream until one frame comes out
FrameStats read_first_frame_stats(const std::filesystem::path& path)
{
    AVFormatContext* raw = nullptr;
    const std::string name = path.string();
    check(avformat_open_input(&raw, name.c_str(), nullptr, nullptr), "can't open the file");
    const std::unique_ptr<AVFormatContext, InputClose> input{raw};
    check(avformat_find_stream_info(input.get(), nullptr), "can't read the streams");

    const int video = av_find_best_stream(input.get(), AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    check(video, "no video stream");
    const AVCodec* codec = avcodec_find_decoder(input->streams[video]->codecpar->codec_id);
    if (codec == nullptr) {
        throw std::runtime_error{"test media: no decoder for the video"};
    }
    const std::unique_ptr<AVCodecContext, CodecContextFree> decoder{avcodec_alloc_context3(codec)};
    check(avcodec_parameters_to_context(decoder.get(), input->streams[video]->codecpar), "can't set up the decoder");
    check(avcodec_open2(decoder.get(), codec, nullptr), "can't open the decoder");

    AVPacket* packet = av_packet_alloc();
    AVFrame* frame = av_frame_alloc();
    FrameStats stats;
    bool decoded = false;
    while (!decoded && av_read_frame(input.get(), packet) >= 0) {
        if (packet->stream_index == video && avcodec_send_packet(decoder.get(), packet) >= 0 &&
            avcodec_receive_frame(decoder.get(), frame) >= 0) {
            decoded = true;
            stats.width = frame->width;
            stats.height = frame->height;
            double sum = 0;
            double sum_squares = 0;
            for (int y = 0; y < frame->height; ++y) {
                const std::uint8_t* row = frame->data[0] + static_cast<std::ptrdiff_t>(y) * frame->linesize[0];
                for (int x = 0; x < frame->width; ++x) {
                    sum += row[x];
                    sum_squares += static_cast<double>(row[x]) * row[x];
                }
            }
            const double count = static_cast<double>(frame->width) * frame->height;
            stats.mean_luma = sum / count;
            stats.luma_deviation = std::sqrt(std::max(0.0, sum_squares / count - stats.mean_luma * stats.mean_luma));
        }
        av_packet_unref(packet);
    }
    av_frame_free(&frame);
    av_packet_free(&packet);
    if (!decoded) {
        throw std::runtime_error{"test media: no video frame could be decoded"};
    }
    return stats;
}

} // namespace sentiment::test
