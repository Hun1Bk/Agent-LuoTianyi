/**
 * 依赖传感器与会话快照、主题及共享组件，绘制待机轮播、远场智能音箱大时钟/大字幕及四态语音光条。
 */
#include "builtin_plugins.hpp"
#include <agentluo/contracts/json.hpp>
#include <agentluo/contracts/ui_layout.hpp>
#include <agentluo/contracts/ui_shell.hpp>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <ctime>
#include <iomanip>
#include <memory>
#include <sstream>
#include <string>
#include <ui_shell/draw_components.hpp>
#include <ui_shell/imgui_scope.hpp>
#include <ui_shell/ui_icons.hpp>
#include <utility>
#include <vector>

namespace agentluo::ui_shell::builtin {
namespace {

enum class VoicePhase { Idle, Listening, Thinking, Speaking };

VoicePhase current_voice_phase(const Json& snapshot) {
    if (snapshot.value("recording", false))
        return VoicePhase::Listening;
    const auto state = snapshot.value("agent_state", std::string("unknown"));
    if (state == "listening" || state == "hearing")
        return VoicePhase::Listening;
    if (state == "thinking" || state == "processing")
        return VoicePhase::Thinking;
    if (state == "speaking" || state == "talking" || state == "playing")
        return VoicePhase::Speaking;
    return VoicePhase::Idle;
}

std::string voice_phase_label(VoicePhase phase) {
    switch (phase) {
    case VoicePhase::Listening:
        return "正在听…";
    case VoicePhase::Thinking:
        return "正在思考…";
    case VoicePhase::Speaking:
        return "天依正在说…";
    case VoicePhase::Idle:
    default:
        return {};
    }
}

bool is_voice_layout(const Bridge& bridge) {
    return bridge->layout().value("layout", Json::object()).value("layout_mode", std::string("rail")) == "voice";
}

std::string sensor_number(const Json& sensors, const char* kind, const char* key, const char* unit) {
    if (!sensors.is_object() || !sensors.contains(kind) || !sensors[kind].is_object())
        return {};
    const auto& value = sensors[kind];
    if (!value.contains(key) || !value[key].is_number())
        return {};
    const double number = value[key].get<double>();
    if (!std::isfinite(number))
        return {};
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(value[key].is_number_integer() ? 0 : 1) << number << unit;
    return oss.str();
}

std::pair<std::string, std::string> voice_clock_parts() {
    const auto now = std::chrono::system_clock::now();
    const auto time = std::chrono::system_clock::to_time_t(now);
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &time);
#else
    localtime_r(&time, &local);
#endif
    static constexpr const char* kWeekdays[7]{"周日", "周一", "周二", "周三", "周四", "周五", "周六"};
    std::ostringstream time_text, date_text;
    time_text << std::put_time(&local, "%H:%M");
    date_text << std::put_time(&local, "%m/%d ") << kWeekdays[std::clamp(local.tm_wday, 0, 6)];
    return {time_text.str(), date_text.str()};
}

std::string latest_assistant_text(const Json& snapshot) {
    const auto messages = snapshot.value("messages", Json::array());
    for (auto it = messages.rbegin(); it != messages.rend(); ++it) {
        if (it->value("role", "") == "assistant") {
            const auto text_val = it->value("text", std::string{});
            if (!text_val.empty())
                return text_val;
            break;
        }
    }
    return {};
}

// 每张卡片都绑定真实的快照字段；没有数据的卡片完全不提供，
// 确保轮播不会把占位内容伪装成读数。
struct Card {
    std::string id_, title_, body_, subtitle_;
};

std::vector<Card> build_cards(const Json& snapshot) {
    std::vector<Card> cards;
    const auto sensors = snapshot.value("sensors", Json::object());
    const auto temperature = sensor_number(sensors, "temperature", "celsius", "°C");
    const auto humidity = sensor_number(sensors, "humidity", "percent", "%");
    if (!temperature.empty() || !humidity.empty()) {
        Card card{"weather", "环境", temperature.empty() ? "--" : temperature, {}};
        if (!humidity.empty())
            card.subtitle_ = "湿度 " + humidity;
        cards.push_back(std::move(card));
    }
    const auto unread = snapshot.value("unread_count", std::int64_t{});
    if (unread > 0) {
        Card card{"feed", "未读动态", std::to_string(unread) + " 条未读动态", "用语音说「看动态」即可收听"};
        cards.push_back(std::move(card));
    }
    const auto gateway = sensors.value("gateway", Json::object());
    if (gateway.is_object() && !gateway.empty()) {
        std::string on;
        for (const auto& [id, device] : gateway.items()) {
            (void)id;
            if (!device.is_object() || !device.value("on", false))
                continue;
            if (!on.empty())
                on += " · ";
            on += device.value("name", std::string("设备"));
        }
        if (!on.empty())
            cards.push_back(Card{"home", "家居", on, "当前开启的设备"});
    }
    if (const auto reply = latest_assistant_text(snapshot); !reply.empty())
        cards.push_back(Card{"greet", "洛天依", reply.size() > 72 ? reply.substr(0, 72) + "…" : reply, {}});
    return cards;
}

struct Carousel {
    std::vector<std::string> hidden_;
    std::size_t index_{};
    double elapsed_{};
    double last_time_{-1};
};

void draw_page_dots(
    const UiTheme& theme, ImVec2 minimum, ImVec2 maximum, std::size_t card_count, std::size_t active_index) {
    auto* draw = ImGui::GetWindowDrawList();
    const float dot_size_px = theme.metric("carousel_dot_size"), dot_gap_px = theme.metric("carousel_dot_gap");
    const float total =
        static_cast<float>(card_count + 2) * dot_size_px + static_cast<float>(card_count - 1) * dot_gap_px;
    float x = (minimum.x + maximum.x - total) * 0.5f;
    for (std::size_t i = 0; i < card_count; ++i) {
        draw->AddRectFilled(ImVec2(x, maximum.y - theme.metric("carousel_dot_inset")),
                            ImVec2(x + (i == active_index ? dot_size_px * 3 : dot_size_px),
                                   maximum.y - theme.metric("carousel_dot_inset") + dot_size_px),
                            ImGui::GetColorU32(theme.color(i == active_index ? "accent_deep" : "border2")),
                            dot_size_px * 0.5f);
        x += (i == active_index ? dot_size_px * 3 : dot_size_px) + dot_gap_px;
    }
}

void draw_far_field_header(const UiTheme& theme, const Json& snapshot, float width_px) {
    const auto [time_text, date_text] = voice_clock_parts();
    const bool online = snapshot.value("chat_ready", false);
    const bool muted = snapshot.value("call", Json::object()).value("muted", false);
    const auto sensors = snapshot.value("sensors", Json::object());
    const auto temp = sensor_number(sensors, "temperature", "celsius", "°C");
    const auto hum = sensor_number(sensors, "humidity", "percent", "%");

    detail::ColorScope bg(ImGuiCol_ChildBg, theme.color("surface"));
    detail::ColorScope brd(ImGuiCol_Border, theme.color("border2"));
    detail::StyleScope rnd(ImGuiStyleVar_ChildRounding, theme.metric("card_rounding"));
    detail::StyleScope pad(ImGuiStyleVar_WindowPadding,
                           ImVec2(theme.metric("card_padding_x"), theme.metric("card_padding_y")));
    const bool open = ImGui::BeginChild("##voice_far_header",
                                        ImVec2(std::max(120.f, width_px), 0.f),
                                        ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY,
                                        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    detail::EndScope child{detail::EndScope::Child};
    if (!open)
        return;

    // 48px+ 远距大时钟
    {
        detail::FontScope clock_font(theme.metric("font_size_voice_clock"));
        detail::ColorScope ink(ImGuiCol_Text, theme.color("ink"));
        ImGui::TextUnformatted(time_text.c_str());
    }
    // 日期 + 在线/静音柔和状态
    {
        detail::FontScope status_font(theme.metric("font_size_voice_status"));
        const auto pos = ImGui::GetCursorScreenPos();
        const float line_h = ImGui::GetTextLineHeight();
        const char* dot_token = muted ? "warn" : online ? "ok" : "warn";
        draw_status_dot(ImGui::GetWindowDrawList(),
                        ImVec2(pos.x + 6.f, pos.y + line_h * 0.5f),
                        5.f,
                        ImGui::GetColorU32(theme.color(dot_token)),
                        true);
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 18.f);
        const char* state_str = muted ? "麦克风已静音" : online ? "在线伴随" : "离线待机";
        ImGui::TextColored(theme.color(muted || !online ? "warn" : "ink2"), "%s · %s", date_text.c_str(), state_str);
    }
    // 真实传感器温湿度（无真实数据时不显示、绝不伪造）
    if (!temp.empty() || !hum.empty()) {
        detail::FontScope env_font(theme.metric("font_size_voice_status"));
        detail::ColorScope env_color(ImGuiCol_Text, theme.color("accent_deep"));
        std::string env = "室内 ";
        if (!temp.empty())
            env += temp;
        if (!temp.empty() && !hum.empty())
            env += " · 湿度 ";
        else if (!hum.empty())
            env += "湿度 ";
        if (!hum.empty())
            env += hum;
        ImGui::TextUnformatted(env.c_str());
    }
}

void draw_far_field_subtitle(const UiTheme& theme, const std::string& speaker, const std::string& text_body, float width_px) {
    if (text_body.empty())
        return;
    detail::ColorScope bg(ImGuiCol_ChildBg, theme.color("surface"));
    detail::ColorScope brd(ImGuiCol_Border, theme.color("border2"));
    detail::StyleScope rnd(ImGuiStyleVar_ChildRounding, theme.metric("card_rounding"));
    detail::StyleScope pad(ImGuiStyleVar_WindowPadding,
                           ImVec2(theme.metric("card_padding_x"), theme.metric("card_padding_y")));
    const bool open = ImGui::BeginChild("##voice_far_subtitle",
                                        ImVec2(std::max(120.f, width_px), 0.f),
                                        ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY,
                                        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    detail::EndScope child{detail::EndScope::Child};
    if (!open)
        return;
    {
        detail::FontScope sp_font(theme.metric("font_size_body"));
        detail::ColorScope sp_col(ImGuiCol_Text, theme.color("accent_deep"));
        ImGui::TextUnformatted(speaker.c_str());
    }
    {
        // 30-34px 超大高对比度远距字幕，自动换行
        detail::FontScope sub_font(theme.metric("font_size_voice_subtitle"));
        detail::ColorScope ink(ImGuiCol_Text, theme.color("ink"));
        ImGui::TextWrapped("%s", text_body.c_str());
    }
}

void draw_carousel(const Bridge& bridge, const std::shared_ptr<Carousel>& state, const Json& tokens, float width) {
    const UiTheme theme{bridge->theme(), tokens};
    const auto snapshot = bridge->snapshot();
    const bool voice = is_voice_layout(bridge);

    // 未登录且配对服务就绪时：voice 模式直接展示远距扫码配对引导卡，无需键盘/点击登录
    if (voice && !logged_in(snapshot)) {
        const auto pairing = snapshot.value("pairing", Json::object());
        const bool pairing_ready =
            !pairing.value("url", std::string{}).empty() && !pairing.value("code", std::string{}).empty();
        if (pairing_ready) {
            detail::draw_pairing_card(theme, pairing, true);
            return;
        }
    }

    if (voice) {
        draw_far_field_header(theme, snapshot, width);
        ImGui::Spacing();
        const auto phase = current_voice_phase(snapshot);
        const auto reply = latest_assistant_text(snapshot);
        if (phase != VoicePhase::Idle || !reply.empty()) {
            const std::string speaker = (phase == VoicePhase::Listening) ? "正在聆听"
                                        : (phase == VoicePhase::Thinking) ? "洛天依 · 思考中"
                                                                          : "洛天依";
            const std::string body = !reply.empty() ? reply : "请直接对我说话，我正在认真听。";
            draw_far_field_subtitle(theme, speaker, body, width);
            ImGui::Spacing();
            return;
        }
    }

    auto cards = build_cards(snapshot);
    cards.erase(std::remove_if(cards.begin(),
                               cards.end(),
                               [&](const Card& card) {
                                   return std::find(state->hidden_.begin(), state->hidden_.end(), card.id_) !=
                                          state->hidden_.end();
                               }),
                cards.end());
    const double now = ImGui::GetTime();
    const double delta = state->last_time_ < 0 ? 0 : std::max(0.0, now - state->last_time_);
    state->last_time_ = now;
    if (cards.empty()) {
        state->elapsed_ = 0;
        return;
    }
    if (state->index_ >= cards.size())
        state->index_ = 0;
    const double interval = theme.metric("carousel_seconds");
    if (cards.size() > 1 && interval > 0 && std::isfinite(interval)) {
        state->elapsed_ += delta;
        const auto steps = std::floor(state->elapsed_ / interval);
        state->index_ = (state->index_ + static_cast<std::size_t>(std::fmod(steps, cards.size()))) % cards.size();
        state->elapsed_ = std::fmod(state->elapsed_, interval);
    } else
        state->elapsed_ = 0;
    const auto& card = cards[state->index_];
    const float touch = theme.metric("touch_height");
    const float width_px = std::max(touch, width);
    const float card_h = theme.metric("card_height");
    const auto bounds = detail::draw_card_surface(theme, ImVec2(width_px, card_h));
    const auto minimum = bounds.minimum;
    const auto maximum = bounds.maximum;
    auto* draw = ImGui::GetWindowDrawList();
    draw->AddRect(minimum,
                  maximum,
                  ImGui::GetColorU32(theme.color("border2")),
                  theme.metric("card_rounding"),
                  0,
                  theme.metric("border_width") * 1.5f);
    const float pad_x = theme.metric("card_padding_x");
    const float pad_y = theme.metric("card_padding_y");
    ImGui::PushFont(nullptr, theme.metric("font_size_aux"));
    const auto title_size = ImGui::CalcTextSize(card.title_.c_str());
    draw_status_dot(draw,
                    ImVec2(minimum.x + pad_x + 4.f, minimum.y + pad_y + title_size.y * 0.5f),
                    3.5f,
                    ImGui::GetColorU32(theme.color("accent_deep")),
                    true);
    draw->AddText(ImVec2(minimum.x + pad_x + 14.f, minimum.y + pad_y),
                  ImGui::GetColorU32(theme.color("accent_deep")),
                  card.title_.c_str());
    ImGui::PopFont();
    ImGui::PushFont(nullptr, theme.metric("font_size_body"));
    const auto body = card.body_.size() > 72 ? card.body_.substr(0, 72) + "…" : card.body_;
    draw->AddText(ImVec2(minimum.x + pad_x, minimum.y + pad_y + title_size.y + 4.f),
                  ImGui::GetColorU32(theme.color("ink")),
                  body.c_str());
    ImGui::PopFont();
    if (!card.subtitle_.empty()) {
        ImGui::PushFont(nullptr, theme.metric("font_size_aux"));
        draw->AddText(ImVec2(minimum.x + pad_x,
                             maximum.y - theme.metric("carousel_dot_inset") - theme.metric("inner_spacing_y") -
                                 ImGui::GetTextLineHeight()),
                      ImGui::GetColorU32(theme.color("ink2")),
                      card.subtitle_.c_str());
        ImGui::PopFont();
    }
    draw_page_dots(theme, minimum, maximum, cards.size(), state->index_);
}

void draw_four_state_lightbar(
    const UiTheme& theme, VoicePhase phase, float level, bool muted, bool online, float width_px) {
    const float pad_x = theme.metric("card_padding_x");
    const float bar_h = theme.metric("voice_lightbar_height");
    const float card_h = std::max(theme.metric("card_height") * 0.88f, bar_h + 44.f);
    const auto bounds = detail::draw_card_surface(theme, ImVec2(std::max(120.f, width_px), card_h));
    auto* draw = ImGui::GetWindowDrawList();
    const bool active_accent = (phase != VoicePhase::Idle);
    draw->AddRect(bounds.minimum,
                  bounds.maximum,
                  ImGui::GetColorU32(theme.color(active_accent ? "accent" : "border2")),
                  theme.metric("card_rounding"),
                  0,
                  theme.metric("border_width") * (active_accent ? 2.f : 1.5f));

    const float time = static_cast<float>(ImGui::GetTime());
    const float cy = (bounds.minimum.y + bounds.maximum.y) * 0.5f;
    const std::string label = (phase != VoicePhase::Idle) ? voice_phase_label(phase)
                              : muted                     ? "麦克风已静音"
                              : !online                   ? "网络离线 · 等待重连"
                                                          : "待机微光 · 随时呼唤";
    ImGui::PushFont(nullptr, theme.metric("font_size_voice_status"));
    const auto label_sz = ImGui::CalcTextSize(label.c_str());
    draw->AddText(ImVec2(bounds.minimum.x + pad_x, cy - label_sz.y * 0.5f),
                  ImGui::GetColorU32(theme.color(active_accent ? "accent_deep" : (muted || !online) ? "warn" : "ink2")),
                  label.c_str());
    ImGui::PopFont();

    const float wave_left = bounds.minimum.x + pad_x + label_sz.x + 18.f;
    const float wave_right = bounds.maximum.x - pad_x;
    const float wave_w = wave_right - wave_left;
    if (wave_w < 36.f)
        return;

    if (phase == VoicePhase::Idle) {
        // 1. 待机微光：柔和呼吸天依蓝光带
        const float glow = 0.25f + 0.18f * std::sin(time * 1.6f);
        ImVec4 col = theme.color(muted || !online ? "warn" : "accent");
        col.w = glow;
        const float strip_h = 6.f;
        draw->AddRectFilled(
            ImVec2(wave_left, cy - strip_h * 0.5f), ImVec2(wave_right, cy + strip_h * 0.5f), ImGui::GetColorU32(col), 3.f);
    } else if (phase == VoicePhase::Listening) {
        // 2. 正在听：天依蓝脉冲波
        const int bars = std::min(14, std::max(5, static_cast<int>(wave_w / 10.f)));
        const float step = wave_w / static_cast<float>(bars);
        const float bw = std::max(4.f, step * 0.55f);
        for (int i = 0; i < bars; ++i) {
            const float pulse = 0.35f + 0.65f * std::abs(std::sin(time * 4.5f + static_cast<float>(i) * 0.55f));
            const float h = bar_h * pulse;
            const float x = wave_left + static_cast<float>(i) * step;
            draw->AddRectFilled(ImVec2(x, cy - h * 0.5f),
                                ImVec2(x + bw, cy + h * 0.5f),
                                ImGui::GetColorU32(theme.color("accent")),
                                bw * 0.5f);
        }
    } else if (phase == VoicePhase::Thinking) {
        // 3. 思考中：流动光点
        constexpr int kDots = 6;
        const float spacing = std::min(24.f, wave_w / static_cast<float>(kDots));
        const float start_x = wave_right - spacing * static_cast<float>(kDots - 1) - 8.f;
        for (int i = 0; i < kDots; ++i) {
            const float wave = 0.5f + 0.5f * std::sin(time * 5.0f - static_cast<float>(i) * 0.75f);
            ImVec4 col = theme.color(wave > 0.6f ? "accent_deep" : "accent");
            col.w = 0.30f + 0.70f * wave;
            draw->AddCircleFilled(
                ImVec2(start_x + static_cast<float>(i) * spacing, cy), 4.f + 3.5f * wave, ImGui::GetColorU32(col), 16);
        }
    } else {
        // 4. 正在说：真实音量驱动动态波形
        const int count = static_cast<int>(theme.metric("voice_bar_count"));
        const float bar = theme.metric("voice_bar_width"), gap = theme.metric("voice_bar_gap");
        const float total_w = static_cast<float>(count) * (bar + gap);
        const float start = std::max(wave_left, wave_right - total_w);
        const detail::LevelWaveform waveform{
            ImVec2(start, cy), count, bar + gap, bar, bar_h, bar * 0.5f, detail::kVoiceIdleAmplitude, 0, true};
        detail::draw_level_waveform(theme, waveform, std::max(level, 0.25f), true);
    }
}

void draw_voice(const Bridge& bridge, const Json& tokens, float width, float& level) {
    const UiTheme theme{bridge->theme(), tokens};
    const auto snapshot = bridge->snapshot();
    const bool voice = is_voice_layout(bridge);
    const auto phase = current_voice_phase(snapshot);

    // voice 模式下未登录且显示配对引导卡时不额外占空间
    if (voice && !logged_in(snapshot)) {
        const auto pairing = snapshot.value("pairing", Json::object());
        if (!pairing.value("url", std::string{}).empty() && !pairing.value("code", std::string{}).empty())
            return;
    }

    const float target = detail::playback_level(snapshot);
    const float smoothing = theme.metric("voice_smoothing_seconds");
    level += (target - level) * (smoothing > 0 ? 1 - std::exp(-ImGui::GetIO().DeltaTime / smoothing) : 1.f);

    if (voice) {
        const bool muted = snapshot.value("call", Json::object()).value("muted", false);
        const bool online = snapshot.value("chat_ready", false);
        draw_four_state_lightbar(theme, phase, level, muted, online, width);
        return;
    }

    if (phase == VoicePhase::Idle)
        return;

    const auto state = voice_phase_label(phase);
    const float touch = theme.metric("touch_height");
    const float width_px = std::max(touch, width);
    const auto bounds = detail::draw_card_surface(theme, ImVec2(width_px, theme.metric("card_height")));
    const auto minimum = bounds.minimum;
    const auto maximum = bounds.maximum;
    auto* draw = ImGui::GetWindowDrawList();
    ImGui::PushFont(nullptr, theme.metric("font_size_subtitle"));
    const auto text_size = ImGui::CalcTextSize(state.c_str());
    draw->AddText(
        ImVec2(minimum.x + theme.metric("card_padding_x"), minimum.y + (maximum.y - minimum.y - text_size.y) * 0.5f),
        ImGui::GetColorU32(theme.color("ink")),
        state.c_str());
    ImGui::PopFont();
    const int count = static_cast<int>(theme.metric("voice_bar_count"));
    const float bar = theme.metric("voice_bar_width"), gap = theme.metric("voice_bar_gap");
    const float start = maximum.x - theme.metric("card_padding_x") - count * (bar + gap);
    const detail::LevelWaveform waveform{ImVec2(start, (minimum.y + maximum.y) * 0.5f),
                                         count,
                                         bar + gap,
                                         bar,
                                         touch,
                                         bar * 0.5f,
                                         detail::kVoiceIdleAmplitude,
                                         0,
                                         true};
    detail::draw_level_waveform(theme, waveform, level, level > detail::kAudioLevelThreshold);
}

} // 匿名命名空间

void register_stage(IUiShellService& shell, Bridge bridge) {
    auto state = std::make_shared<Carousel>();

    auto carousel = descriptor(bridge, "builtin.stage.carousel", "待机轮播", UiSlot::StageWidget, 20);
    carousel.icon = "timer";
    carousel.custom_draw = [bridge, state](const Json& tokens, float width, float) {
        draw_carousel(bridge, state, tokens, width);
    };
    carousel.on_action = [bridge, state](const std::string& action, Json payload) {
        const auto id = payload.value("id", std::string{});
        if (action == "stage.carousel.hide" && !id.empty())
            state->hidden_.push_back(id);
        else if (action == "stage.carousel.show")
            state->hidden_.erase(std::remove(state->hidden_.begin(), state->hidden_.end(), id), state->hidden_.end());
        else if (action == "stage.carousel.next") {
            state->index_++;
            state->elapsed_ = 0;
        } else
            bridge->submit(action, std::move(payload));
    };
    shell.register_plugin(std::move(carousel));

    auto voice = descriptor(bridge, "builtin.stage.voice", "语音状态", UiSlot::StageWidget, 30);
    voice.icon = "mic";
    voice.custom_draw = [bridge, level = 0.f](const Json& tokens, float width, float) mutable {
        draw_voice(bridge, tokens, width, level);
    };
    shell.register_plugin(std::move(voice));
}
} // 命名空间 agentluo::ui_shell::builtin
