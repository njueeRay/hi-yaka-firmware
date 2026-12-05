#pragma once

#include "sdkconfig.h"

#if CONFIG_HI_YAKA_FIRST_ARTICLE_LAUNCHER
#include <array>
#include <cstdint>
#include <memory>
#include <string>

#include "business_flows.h"
#include "display.h"

class HiYaKaLauncher {
public:
    enum class Page : uint8_t { Home, Voice, Music, Storage, Motion, Nfc, Device, Recorder };

    void Initialize(Display& display);
    void Show(Page page);
    void MoveFocus(hi_yaka::PhysicalKey key);
    bool ShowFirstHomePage();
    Page SelectedPage() const;
    Page page() const { return page_; }
    void ShowStatus(bool online, bool card_ready, int battery);
    void ShowList(const std::array<std::string, 3>& rows, unsigned selected, const char* footer);
    void ShowDetail(const std::string& heading, const std::string& detail, const char* footer,
                    int progress = -1, bool wrap = false);
    void ShowMotion(const float* values, bool gyro);
    void SetHidden(bool hidden);

private:
    void Render();

    Display* display_ = nullptr;
    std::shared_ptr<LvglFont> text_font_owner_;
    lv_obj_t* root_ = nullptr;
    lv_obj_t* connectivity_ = nullptr;
    lv_obj_t* storage_ = nullptr;
    lv_obj_t* battery_ = nullptr;
    lv_obj_t* title_ = nullptr;
    lv_obj_t* detail_ = nullptr;
    lv_obj_t* illustration_ = nullptr;
    lv_obj_t* footer_ = nullptr;
    lv_obj_t* progress_ = nullptr;
    std::array<lv_obj_t*, 6> tiles_{};
    std::array<lv_obj_t*, 3> rows_{};
    std::array<lv_obj_t*, 3> row_labels_{};
    std::array<lv_obj_t*, 3> axis_cards_{};
    std::array<lv_obj_t*, 3> axis_values_{};
    Page page_ = Page::Home;
    unsigned focus_ = 0;
    bool second_home_page_ = false;
    bool online_ = false;
    bool card_ready_ = false;
    int battery_percent_ = -1;
};
#endif
