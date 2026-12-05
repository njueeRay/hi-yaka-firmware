#include "hi_yaka_tf_player.h"

#if CONFIG_HI_YAKA_FIRST_ARTICLE_LAUNCHER
#include "application.h"
#include "audio/demuxer/ogg_demuxer.h"

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <algorithm>
#include <array>
#include <cstdio>
#include <limits>
#include <memory>

namespace {
extern const uint8_t kDemoStart[] asm("_binary_hi_yaka_demo_ogg_start");
extern const uint8_t kDemoEnd[] asm("_binary_hi_yaka_demo_ogg_end");
}  // namespace

bool HiYaKaTfPlayer::Start(const std::string& path) { return !path.empty() && StartSource(path); }

bool HiYaKaTfPlayer::StartDemo() { return StartSource({}); }

bool HiYaKaTfPlayer::StartSource(const std::string& path) {
    if (active_.exchange(true)) {
        return false;
    }
    path_ = path;
    stop_ = false;
    elapsed_ms_ = 0;
    duration_ms_ = 0;
    auto& audio = Application::GetInstance().GetAudioService();
    playback_id_ = audio.OpenLocalPlayback();
    if (playback_id_ == 0) {
        active_ = false;
        state_ = State::Failed;
        return false;
    }

    state_ = State::Playing;
    restore_wake_ = audio.IsWakeWordRunning();
    audio.EnableWakeWordDetection(false);
    if (xTaskCreate(
            [](void* context) {
                static_cast<HiYaKaTfPlayer*>(context)->Play();
                vTaskDelete(nullptr);
            },
            "yaka_tf_music", 6144, this, 3, nullptr) == pdPASS) {
        return true;
    }
    audio.CloseLocalPlayback(playback_id_);
    active_ = false;
    state_ = State::Failed;
    if (restore_wake_) {
        audio.EnableWakeWordDetection(true);
    }
    return false;
}

void HiYaKaTfPlayer::TogglePause() {
    const auto current = state_.load();
    if (current == State::Playing || current == State::Paused) {
        const bool pause = current == State::Playing;
        Application::GetInstance().GetAudioService().SetLocalPlaybackPaused(playback_id_, pause);
        state_ = pause ? State::Paused : State::Playing;
    }
}

void HiYaKaTfPlayer::Stop() {
    if (active_) {
        stop_ = true;
        Application::GetInstance().GetAudioService().CloseLocalPlayback(playback_id_);
    }
    state_ = State::Idle;
    elapsed_ms_ = 0;
    duration_ms_ = 0;
}

int HiYaKaTfPlayer::progress() const {
    const uint32_t duration = duration_ms_;
    return duration == 0
               ? 0
               : static_cast<int>(uint64_t{std::min(elapsed_ms(), duration)} * 100 / duration);
}

void HiYaKaTfPlayer::Play() {
    auto& app = Application::GetInstance();
    auto& audio = app.GetAudioService();
    const auto result = StreamTrack();
    audio.CloseLocalPlayback(playback_id_);
    app.Schedule([this, result]() {
        auto& app = Application::GetInstance();
        const auto state = app.GetDeviceState();
        if (restore_wake_ && (state == kDeviceStateIdle || state == kDeviceStateActivating ||
                              state == kDeviceStateWifiConfiguring)) {
            app.GetAudioService().EnableWakeWordDetection(true);
        }
        if (stop_) {
            state_ = State::Idle;
            elapsed_ms_ = 0;
            duration_ms_ = 0;
        } else {
            state_ = result;
        }
        active_ = false;
    });
}

HiYaKaTfPlayer::State HiYaKaTfPlayer::StreamTrack() {
    auto& audio = Application::GetInstance().GetAudioService();
    const bool demo = path_.empty();
    std::unique_ptr<FILE, decltype(&std::fclose)> file(
        demo ? nullptr : std::fopen(path_.c_str(), "rb"), &std::fclose);
    if (!demo && !file) {
        return State::Failed;
    }

    const auto update_position = [&]() {
        uint32_t position;
        if (stop_ || !audio.GetLocalPlaybackPosition(playback_id_, position)) {
            return false;
        }
        elapsed_ms_ = position;
        return true;
    };

    auto demux = std::make_unique<OggDemuxer>();
    uint32_t queued_ms = 0;
    bool valid = true;
    demux->OnPacket([&](const uint8_t* bytes, int rate, int duration, size_t size) {
        if (!valid || stop_ || duration <= 0 ||
            queued_ms > std::numeric_limits<uint32_t>::max() - static_cast<uint32_t>(duration)) {
            valid = false;
            return;
        }
        auto packet = std::make_unique<AudioStreamPacket>();
        packet->sample_rate = rate;
        packet->frame_duration = duration;
        packet->media_position_ms = queued_ms + static_cast<uint32_t>(duration);
        packet->payload.assign(bytes, bytes + size);
        using Push = AudioService::LocalPlaybackPush;
        while (update_position()) {
            const auto result = audio.PushLocalPlaybackPacket(playback_id_, packet);
            if (result == Push::Queued) {
                queued_ms += static_cast<uint32_t>(duration);
                return;
            }
            if (result == Push::Closed) {
                break;
            }
            vTaskDelay(1);
        }
        valid = false;
    });
    std::array<uint8_t, 1024> buffer{};
    const auto* demo_cursor = kDemoStart;
    while (valid && !demux->HasError() && update_position()) {
        if (state_ == State::Paused) {
            vTaskDelay(1);
            continue;
        }
        const auto* data = demo ? demo_cursor : buffer.data();
        const size_t read =
            demo ? std::min(buffer.size(), static_cast<size_t>(kDemoEnd - demo_cursor))
                 : std::fread(buffer.data(), 1, buffer.size(), file.get());
        if (read == 0) {
            break;
        }
        if (demo) {
            demo_cursor += read;
        }
        demux->Process(data, read);
    }
    const bool at_end =
        demo ? demo_cursor == kDemoEnd : std::feof(file.get()) && !std::ferror(file.get());
    if (!valid || !at_end || !demux->Finish()) {
        return State::Failed;
    }
    duration_ms_ = queued_ms;
    // Release the TF file before waiting for the final PCM block or a paused player.
    file.reset();
    while (update_position()) {
        if (elapsed_ms() == queued_ms) {
            return State::Finished;
        }
        vTaskDelay(1);
    }
    return State::Failed;
}
#endif
