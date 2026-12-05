#pragma once

#include "sdkconfig.h"

#if CONFIG_HI_YAKA_FIRST_ARTICLE_LAUNCHER
#include <atomic>
#include <string>

class HiYaKaTfPlayer {
public:
    enum class State { Idle, Playing, Paused, Finished, Failed };
    bool Start(const std::string& path);
    void TogglePause();
    void Stop() { stop_ = true; }
    bool active() const { return active_; }
    State state() const { return state_; }
    int progress() const { return progress_; }

private:
    void Play();

    std::string path_;
    std::atomic<bool> active_{false};
    std::atomic<bool> stop_{false};
    std::atomic<State> state_{State::Idle};
    std::atomic<int> progress_{0};
    bool restore_wake_ = false;
};
#endif
