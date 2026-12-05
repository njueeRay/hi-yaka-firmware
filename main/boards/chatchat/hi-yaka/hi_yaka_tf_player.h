#pragma once

#include "sdkconfig.h"

#if CONFIG_HI_YAKA_FIRST_ARTICLE_LAUNCHER
#include <atomic>
#include <cstdint>
#include <string>

class HiYaKaTfPlayer {
public:
    enum class State { Idle, Playing, Paused, Finished, Failed };
    bool Start(const std::string& path);
    bool StartDemo();
    void TogglePause();
    void Stop();
    bool active() const { return active_; }
    State state() const { return state_; }
    uint32_t elapsed_ms() const { return elapsed_ms_; }
    // The demuxer knows the total packet time only after it reaches EOF.
    uint32_t duration_ms() const { return duration_ms_; }
    int progress() const;

private:
    bool StartSource(const std::string& path);
    void Play();
    State StreamTrack();

    std::string path_;
    uint32_t playback_id_ = 0;
    std::atomic<bool> active_{false};
    std::atomic<bool> stop_{false};
    std::atomic<State> state_{State::Idle};
    std::atomic<uint32_t> elapsed_ms_{0};
    std::atomic<uint32_t> duration_ms_{0};
    bool restore_wake_ = false;
};
#endif
