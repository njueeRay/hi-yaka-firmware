#include "hi_yaka_tf_player.h"

#if CONFIG_HI_YAKA_FIRST_ARTICLE_LAUNCHER
#include "application.h"
#include "audio/demuxer/ogg_demuxer.h"

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <array>
#include <cstdio>
#include <memory>

bool HiYaKaTfPlayer::Start(const std::string& path) {
    if (path.empty() || active_.exchange(true))
        return false;
    path_ = path;
    stop_ = false;
    progress_ = 0;
    state_ = State::Playing;
    auto& audio = Application::GetInstance().GetAudioService();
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
    active_ = false;
    state_ = State::Failed;
    if (restore_wake_)
        audio.EnableWakeWordDetection(true);
    return false;
}

void HiYaKaTfPlayer::TogglePause() {
    const auto current = state_.load();
    if (current == State::Playing)
        state_ = State::Paused;
    else if (current == State::Paused)
        state_ = State::Playing;
}

void HiYaKaTfPlayer::Play() {
    auto& app = Application::GetInstance();
    auto& audio = app.GetAudioService();
    std::unique_ptr<FILE, decltype(&std::fclose)> file(std::fopen(path_.c_str(), "rb"),
                                                       &std::fclose);
    long length = 0;
    if (file && std::fseek(file.get(), 0, SEEK_END) == 0) {
        length = std::ftell(file.get());
        if (std::fseek(file.get(), 0, SEEK_SET) != 0)
            length = 0;
    }
    auto demux = std::make_unique<OggDemuxer>();
    demux->OnPacket([&](const uint8_t* bytes, int rate, int duration, size_t size) {
        while (!stop_) {
            if (state_ != State::Paused) {
                auto packet = std::make_unique<AudioStreamPacket>();
                packet->sample_rate = rate;
                packet->frame_duration = duration;
                packet->payload.assign(bytes, bytes + size);
                if (audio.PushPacketToDecodeQueue(std::move(packet)))
                    return;
            }
            vTaskDelay(pdMS_TO_TICKS(20));
        }
    });
    std::array<uint8_t, 1024> buffer{};
    long consumed = 0;
    while (length > 0 && !stop_ && !demux->HasError()) {
        const size_t read = std::fread(buffer.data(), 1, buffer.size(), file.get());
        if (read == 0)
            break;
        demux->Process(buffer.data(), read);
        consumed += read;
        progress_ = static_cast<int>(static_cast<int64_t>(consumed) * 100 / length);
    }
    const bool ready = length > 0 && consumed == length && demux->Finish();
    while (ready && !stop_ && !audio.IsPlaybackIdle())
        vTaskDelay(pdMS_TO_TICKS(20));
    if (stop_)
        audio.ResetDecoder();
    state_ = stop_ ? State::Idle : ready ? State::Finished : State::Failed;
    app.Schedule([this]() {
        auto& app = Application::GetInstance();
        if (restore_wake_ && (app.GetDeviceState() == kDeviceStateIdle ||
                              app.GetDeviceState() == kDeviceStateActivating)) {
            app.GetAudioService().EnableWakeWordDetection(true);
        }
        active_ = false;
    });
}
#endif
