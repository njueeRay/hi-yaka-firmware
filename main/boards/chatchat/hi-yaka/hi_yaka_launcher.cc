#include "hi_yaka_launcher.h"

#if CONFIG_HI_YAKA_FIRST_ARTICLE_LAUNCHER
#include <material_symbols.h>
#include "lvgl_font.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

LV_FONT_DECLARE(BUILTIN_ICON_FONT);

namespace {
constexpr uint32_t kBackground = 0x081324;
constexpr uint32_t kTile = 0x28384f;
constexpr uint32_t kFocus = 0x0DE9F4;
constexpr uint32_t kFocusBackground = 0x104B58;
constexpr uint32_t kWhite = 0xF3F7FD;
constexpr uint32_t kMuted = 0x7990AB;
constexpr int kWidth = 320;
constexpr int kHeight = 172;
constexpr int kHeaderEnd = 25;
constexpr int kFooterStart = 145;
constexpr const char* kTitles[] = {"小智对话", "音乐播放", "TF 卡", "姿态", "NFC", "设备", "录音"};
constexpr const char* kStorageIcons[] = {LV_SYMBOL_DIRECTORY, LV_SYMBOL_AUDIO, LV_SYMBOL_LIST};
constexpr const char* kDeviceIcons[] = {LV_SYMBOL_WIFI, LV_SYMBOL_BATTERY_2, LV_SYMBOL_SETTINGS};

lv_obj_t* Box(lv_obj_t* parent, int x, int y, int width, int height, uint32_t color,
              int radius = 0) {
    auto* object = lv_obj_create(parent);
    lv_obj_remove_style_all(object);
    lv_obj_remove_flag(object, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(object, x, y);
    lv_obj_set_size(object, width, height);
    lv_obj_set_style_bg_color(object, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(object, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(object, radius, 0);
    return object;
}

lv_obj_t* Label(lv_obj_t* parent, const char* text, int x, int y, int width, lv_text_align_t align,
                const lv_font_t* font) {
    auto* label = lv_label_create(parent);
    lv_obj_set_pos(label, x, y);
    lv_obj_set_width(label, width);
    lv_label_set_long_mode(label, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(label, align, 0);
    lv_obj_set_style_text_color(label, lv_color_hex(kWhite), 0);
    if (font != nullptr)
        lv_obj_set_style_text_font(label, font, 0);
    lv_label_set_text(label, text);
    return label;
}

void SetText(lv_obj_t* label, const char* text) {
    if (std::strcmp(lv_label_get_text(label), text) != 0)
        lv_label_set_text(label, text);
}

void SetFocus(lv_obj_t* object, bool selected) {
    lv_obj_set_style_bg_color(object, lv_color_hex(selected ? kFocusBackground : kTile), 0);
    lv_obj_set_style_border_color(object, lv_color_hex(kFocus), 0);
    lv_obj_set_style_border_width(object, selected ? 2 : 0, 0);
}

void Visible(lv_obj_t* obj, bool visible) {
    if (visible)
        lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
    else
        lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
}

template <std::size_t N>
void Stroke(lv_obj_t* parent, const lv_point_precise_t (&points)[N]) {
    auto* line = lv_line_create(parent);
    lv_obj_remove_style_all(line);
    lv_obj_set_style_line_color(line, lv_color_hex(kWhite), 0);
    lv_obj_set_style_line_width(line, 2, 0);
    lv_obj_set_style_line_rounded(line, true, 0);
    lv_line_set_points(line, points, N);
}

void Glyph(lv_obj_t* parent, HiYaKaLauncher::Page page) {
    using Page = HiYaKaLauncher::Page;
    switch (page) {
        case Page::Voice: {
            static constexpr lv_point_precise_t bubble[] = {{7, 4},   {22, 4},  {25, 7}, {25, 16},
                                                            {22, 19}, {13, 19}, {8, 23}, {8, 19},
                                                            {5, 18},  {3, 15},  {3, 8},  {7, 4}};
            Stroke(parent, bubble);
            for (int x : {8, 13, 18})
                Box(parent, x, 10, 3, 3, kWhite, 1);
            break;
        }
        case Page::Music:
            Label(parent, MATERIAL_SYMBOLS_MUSIC_NOTE, 0, 2, 29, LV_TEXT_ALIGN_CENTER,
                  &BUILTIN_ICON_FONT);
            break;
        case Page::Storage: {
            static constexpr lv_point_precise_t card[] = {{6, 23}, {6, 10},  {13, 3},
                                                          {24, 3}, {24, 23}, {6, 23}};
            Stroke(parent, card);
            for (int x : {13, 17, 21})
                Box(parent, x, 6, 2, 5, kWhite);
            break;
        }
        case Page::Motion: {
            static constexpr lv_point_precise_t outline[] = {{14, 2}, {24, 8}, {24, 19}, {14, 25},
                                                             {4, 19}, {4, 8},  {14, 2}};
            static constexpr lv_point_precise_t edges[] = {{4, 8}, {14, 14}, {24, 8}};
            static constexpr lv_point_precise_t middle[] = {{14, 14}, {14, 25}};
            Stroke(parent, outline);
            Stroke(parent, edges);
            Stroke(parent, middle);
            break;
        }
        case Page::Nfc: {
            static constexpr lv_point_precise_t tag[] = {
                {4, 6}, {15, 6}, {18, 9}, {18, 18}, {15, 21}, {4, 21}, {1, 18}, {1, 9}, {4, 6}};
            static constexpr lv_point_precise_t near_wave[] = {
                {21, 8}, {23, 11}, {24, 14}, {23, 17}, {21, 20}};
            static constexpr lv_point_precise_t far_wave[] = {
                {24, 4}, {27, 8}, {28, 14}, {27, 19}, {24, 23}};
            Stroke(parent, tag);
            Stroke(parent, near_wave);
            Stroke(parent, far_wave);
            Box(parent, 12, 12, 4, 4, kWhite, 2);
            break;
        }
        case Page::Device:
            for (int y : {5, 12, 19})
                Box(parent, 3, y, 23, 2, kWhite, 1);
            Box(parent, 10, 3, 6, 6, kWhite, 3);
            Box(parent, 18, 10, 6, 6, kWhite, 3);
            Box(parent, 6, 17, 6, 6, kWhite, 3);
            break;
        case Page::Recorder: {
            static constexpr lv_point_precise_t base[] = {{6, 13},  {6, 16},  {10, 20},
                                                          {19, 20}, {23, 16}, {23, 13}};
            Stroke(parent, base);
            Box(parent, 10, 2, 10, 15, kWhite, 5);
            Box(parent, 14, 20, 2, 6, kWhite);
            break;
        }
        case Page::Home:
            break;
    }
}
}  // namespace

void HiYaKaLauncher::Initialize(Display& display) {
    if (display_ != nullptr || display.width() != kWidth || display.height() != kHeight)
        return;
    display_ = &display;
    Render();
}

void HiYaKaLauncher::Show(Page page) {
    if (page == page_)
        return;
    page_ = page;
    Render();
}

HiYaKaLauncher::Page HiYaKaLauncher::SelectedPage() const {
    return second_home_page_ ? Page::Recorder : static_cast<Page>(focus_ + 1);
}

bool HiYaKaLauncher::ShowFirstHomePage() {
    if (page_ != Page::Home || !second_home_page_)
        return false;
    second_home_page_ = false;
    Render();
    return true;
}

void HiYaKaLauncher::MoveFocus(hi_yaka::PhysicalKey key) {
    unsigned next = focus_;
    using K = hi_yaka::PhysicalKey;
    if (second_home_page_) {
        if (key == K::kLeft)
            ShowFirstHomePage();
        return;
    }
    if (key == K::kRight && focus_ % 3 == 2) {
        second_home_page_ = true;
        Render();
        return;
    }
    if (key == K::kLeft && focus_ % 3 > 0)
        --next;
    if (key == K::kRight && focus_ % 3 < 2)
        ++next;
    if (key == K::kUp && focus_ >= 3)
        next -= 3;
    if (key == K::kDown && focus_ < 3)
        next += 3;
    if (root_ && next != focus_) {
        SetFocus(tiles_[focus_], false);
        SetFocus(tiles_[next], true);
    }
    focus_ = next;
}

void HiYaKaLauncher::Render() {
    if (!display_)
        return;
    if (!root_)
        root_ = Box(lv_layer_top(), 0, 0, kWidth, kHeight, kBackground);
    else
        lv_obj_clean(root_);
    Visible(root_, page_ != Page::Voice);
    if (page_ == Page::Voice) {
        text_font_owner_.reset();
        return;
    }
    // The overlay labels keep raw LVGL font pointers. Retain the font until
    // their styles are removed, including during a global theme font change.
    auto* theme = display_->GetTheme();
    text_font_owner_ = theme ? theme->GetTextFont() : nullptr;
    const lv_font_t* text_font = text_font_owner_ ? text_font_owner_->font() : nullptr;
    Label(root_, "HiYaKa", 8, 1, 76, LV_TEXT_ALIGN_LEFT, text_font);
    if (page_ != Page::Home) {
        Box(root_, 83, 5, 1, 15, kMuted);
        Label(root_, kTitles[static_cast<unsigned>(page_) - 1], 92, 1, 132, LV_TEXT_ALIGN_LEFT,
              text_font);
    }
    connectivity_ = Label(root_, LV_SYMBOL_WIFI, 228, 3, 25, LV_TEXT_ALIGN_CENTER, LV_FONT_DEFAULT);
    storage_ = Label(root_, LV_SYMBOL_SD_CARD, 257, 3, 25, LV_TEXT_ALIGN_CENTER, LV_FONT_DEFAULT);
    battery_ =
        Label(root_, LV_SYMBOL_BATTERY_EMPTY, 286, 3, 27, LV_TEXT_ALIGN_CENTER, LV_FONT_DEFAULT);
    ShowStatus(online_, card_ready_, battery_percent_);
    Box(root_, 0, kHeaderEnd, kWidth, 1, kMuted);
    Box(root_, 0, kFooterStart, kWidth, 1, kMuted);
    if (page_ == Page::Home) {
        Label(root_, second_home_page_ ? "< 2/2" : "1/2 >", 256, 147, 57, LV_TEXT_ALIGN_RIGHT,
              text_font);
        for (int i = 0; i < 2; ++i) {
            const int x = 90 + i * 79;
            auto* badge = Box(root_, x, 150, 18, 16, kBackground, 3);
            lv_obj_set_style_border_width(badge, 1, 0);
            lv_obj_set_style_border_color(badge, lv_color_hex(kWhite), 0);
            Label(badge, i == 0 ? "A" : "B", 0, 0, 16, LV_TEXT_ALIGN_CENTER, LV_FONT_DEFAULT);
            Label(root_, i == 0 ? "确认" : "返回", x + 24, 146, 50, LV_TEXT_ALIGN_LEFT, text_font);
        }
        const auto count = second_home_page_ ? 1 : tiles_.size();
        for (unsigned i = 0; i < count; ++i) {
            const auto app = second_home_page_ ? Page::Recorder : static_cast<Page>(i + 1);
            auto* tile = Box(root_, 5 + 104 * (i % 3), 31 + 54 * (i / 3), 101, 51, kTile, 6);
            tiles_[i] = tile;
            SetFocus(tile, second_home_page_ || i == focus_);
            auto* icon = Box(tile, 35, 0, 30, 28, kTile);
            lv_obj_set_style_bg_opa(icon, LV_OPA_TRANSP, 0);
            Glyph(icon, app);
            Label(tile, kTitles[static_cast<unsigned>(app) - 1], 3, 25, 92, LV_TEXT_ALIGN_CENTER,
                  text_font);
        }
        return;
    }
    footer_ = Label(root_, "", 5, 146, 310, LV_TEXT_ALIGN_CENTER, text_font);
    rows_.fill(nullptr);
    if (page_ == Page::Storage || page_ == Page::Device || page_ == Page::Music ||
        page_ == Page::Nfc) {
        const char* const* row_icons = page_ == Page::Storage ? kStorageIcons : kDeviceIcons;
        for (unsigned i = 0; i < rows_.size(); ++i) {
            rows_[i] = Box(root_, 8, 31 + 37 * i, 304, 32, kTile, 5);
            const char* icon = page_ == Page::Music ? LV_SYMBOL_AUDIO
                               : page_ == Page::Nfc ? LV_SYMBOL_LIST
                                                    : row_icons[i];
            Label(rows_[i], icon, 9, 7, 27, LV_TEXT_ALIGN_CENTER, LV_FONT_DEFAULT);
            row_labels_[i] = Label(rows_[i], "", 46, 3, 218, LV_TEXT_ALIGN_LEFT, text_font);
            Label(rows_[i], LV_SYMBOL_RIGHT, 269, 7, 25, LV_TEXT_ALIGN_CENTER, LV_FONT_DEFAULT);
            Visible(rows_[i], false);
        }
    }
    illustration_ = Box(root_, 144, 38, 32, 29, kBackground);
    if (page_ == Page::Music || page_ == Page::Nfc || page_ == Page::Motion ||
        page_ == Page::Recorder) {
        Glyph(illustration_, page_);
    }
    title_ = Label(root_, "", 10, 69, 300, LV_TEXT_ALIGN_CENTER, text_font);
    detail_ = Label(root_, "", 10, 99, 300, LV_TEXT_ALIGN_CENTER, text_font);
    if (page_ == Page::Motion) {
        lv_obj_set_pos(illustration_, 34, 70);
        Box(root_, 89, 38, 1, 93, kMuted);
        lv_obj_set_pos(title_, 102, 38);
        lv_obj_set_pos(detail_, 102, 76);
        lv_obj_set_width(title_, 204);
        lv_obj_set_width(detail_, 204);
        constexpr const char* kAxes[] = {"X", "Y", "Z"};
        for (unsigned i = 0; i < axis_cards_.size(); ++i) {
            axis_cards_[i] = Box(root_, 98 + 71 * i, 68, 67, 52, kTile, 5);
            Label(axis_cards_[i], kAxes[i], 2, 2, 63, LV_TEXT_ALIGN_CENTER, text_font);
            axis_values_[i] = Label(axis_cards_[i], "", 2, 26, 63, LV_TEXT_ALIGN_CENTER, text_font);
            Visible(axis_cards_[i], false);
        }
    } else if (page_ == Page::Music) {
        lv_obj_set_pos(illustration_, 52, 42);
        lv_obj_set_pos(title_, 94, 42);
        lv_obj_set_width(title_, 211);
        lv_obj_set_style_text_align(title_, LV_TEXT_ALIGN_LEFT, 0);
        lv_obj_set_pos(detail_, 10, 104);
    }
    progress_ = lv_bar_create(root_);
    lv_obj_set_pos(progress_, 28, 82);
    lv_obj_set_size(progress_, 264, 9);
    lv_obj_set_style_bg_color(progress_, lv_color_hex(kTile), 0);
    lv_obj_set_style_bg_color(progress_, lv_color_hex(kFocus), LV_PART_INDICATOR);
    Visible(progress_, false);
}

void HiYaKaLauncher::ShowStatus(bool online, bool card_ready, int battery) {
    online_ = online;
    card_ready_ = card_ready;
    battery_percent_ = battery;
    if (!root_)
        return;
    const char* icons[] = {LV_SYMBOL_BATTERY_EMPTY, LV_SYMBOL_BATTERY_1, LV_SYMBOL_BATTERY_2,
                           LV_SYMBOL_BATTERY_3, LV_SYMBOL_BATTERY_FULL};
    SetText(battery_, battery < 0 ? "?" : icons[std::clamp(battery, 0, 100) / 25]);
    lv_obj_set_style_text_color(connectivity_, lv_color_hex(online ? kWhite : kMuted), 0);
    lv_obj_set_style_text_color(storage_, lv_color_hex(card_ready ? kWhite : kMuted), 0);
}

void HiYaKaLauncher::ShowList(const std::array<std::string, 3>& rows, unsigned selected,
                              const char* footer) {
    if (!root_ || !rows_.front())
        return;
    Visible(title_, false);
    Visible(detail_, false);
    Visible(illustration_, false);
    Visible(progress_, false);
    for (unsigned i = 0; i < rows_.size(); ++i) {
        Visible(rows_[i], !rows[i].empty());
        SetFocus(rows_[i], i == selected);
        SetText(row_labels_[i], rows[i].c_str());
    }
    SetText(footer_, footer);
}

void HiYaKaLauncher::ShowDetail(const std::string& heading, const std::string& detail,
                                const char* footer, int progress, bool wrap) {
    if (!root_ || page_ == Page::Home || page_ == Page::Voice)
        return;
    for (auto* row : rows_) {
        if (row)
            Visible(row, false);
    }
    Visible(title_, true);
    Visible(detail_, true);
    Visible(illustration_, !wrap);
    if (page_ == Page::Nfc) {
        lv_obj_set_y(title_, wrap ? 34 : 69);
        lv_obj_set_y(detail_, wrap ? 63 : 99);
        lv_obj_set_height(detail_, wrap ? 76 : LV_SIZE_CONTENT);
        lv_label_set_long_mode(detail_, wrap ? LV_LABEL_LONG_WRAP : LV_LABEL_LONG_DOT);
    }
    if (page_ == Page::Motion) {
        for (auto* card : axis_cards_)
            Visible(card, false);
    }
    Visible(progress_, progress >= 0);
    if (progress >= 0)
        lv_bar_set_value(progress_, std::clamp(progress, 0, 100), LV_ANIM_OFF);
    SetText(title_, heading.c_str());
    SetText(detail_, detail.c_str());
    SetText(footer_, footer);
}

void HiYaKaLauncher::ShowMotion(const float* values, bool gyro) {
    if (!root_ || page_ != Page::Motion)
        return;
    ShowDetail(gyro ? "角速度（°/s）" : "加速度（g）", "", "A 切换读数    B 返回");
    for (unsigned i = 0; i < axis_cards_.size(); ++i) {
        char value[16];
        std::snprintf(value, sizeof(value), "%+.2f", values[i]);
        SetText(axis_values_[i], value);
        Visible(axis_cards_[i], true);
    }
}

void HiYaKaLauncher::SetHidden(bool hidden) {
    if (root_)
        Visible(root_, !hidden);
}
#endif
