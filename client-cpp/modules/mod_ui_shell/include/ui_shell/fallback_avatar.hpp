/**
 * 依赖 GLES3、ImGui 与模块内主题/舞台边界，为 Live2D 降级态提供零外部依赖 PNG 解码、
 * GL 纹理上传、圆形天依蓝呼吸光环头像与平滑兜底徽标绘制。
 */
#pragma once

#include <GLES3/gl3.h>
#include <agentluo/kernel/module.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <ui_shell/shell_core.hpp>
#include <ui_shell/theme.hpp>
#include <ui_shell/ui_icons.hpp>
#include <vector>

namespace agentluo::ui_shell {
namespace fallback_png {

struct DecodedRgba {
    std::uint32_t width{};
    std::uint32_t height{};
    std::vector<std::uint8_t> pixels;
};

struct BitReader {
    const std::uint8_t* data{};
    std::size_t size{};
    std::size_t byte_pos{};
    std::uint32_t bit_buf{};
    int bit_count{};

    bool ensure(int bits) {
        while (bit_count < bits) {
            if (byte_pos >= size)
                return false;
            bit_buf |= static_cast<std::uint32_t>(data[byte_pos++]) << bit_count;
            bit_count += 8;
        }
        return true;
    }

    bool read_bits(int bits, std::uint32_t& out) {
        if (bits == 0) {
            out = 0;
            return true;
        }
        if (!ensure(bits))
            return false;
        out = bit_buf & ((1u << bits) - 1u);
        bit_buf >>= bits;
        bit_count -= bits;
        return true;
    }

    void align_byte() {
        const int discard = bit_count & 7;
        bit_buf >>= discard;
        bit_count -= discard;
    }

    bool read_bytes(std::uint8_t* dst, std::size_t len) {
        align_byte();
        while (len > 0 && bit_count >= 8) {
            *dst++ = static_cast<std::uint8_t>(bit_buf & 0xFFu);
            bit_buf >>= 8;
            bit_count -= 8;
            --len;
        }
        if (byte_pos + len > size)
            return false;
        if (len > 0) {
            std::memcpy(dst, data + byte_pos, len);
            byte_pos += len;
        }
        return true;
    }
};

struct HuffmanTree {
    static constexpr int kMaxBits = 15;
    std::array<int, kMaxBits + 1> count{};
    std::vector<int> symbols;

    bool build(const int* lengths, int num_symbols) {
        count.fill(0);
        for (int i = 0; i < num_symbols; ++i) {
            if (lengths[i] < 0 || lengths[i] > kMaxBits)
                return false;
            if (lengths[i] > 0)
                ++count[lengths[i]];
        }
        int left = 1;
        for (int len = 1; len <= kMaxBits; ++len) {
            left <<= 1;
            left -= count[len];
            if (left < 0)
                return false;
        }
        std::array<int, kMaxBits + 1> offsets{};
        int total = 0;
        for (int len = 1; len <= kMaxBits; ++len) {
            offsets[len] = total;
            total += count[len];
        }
        symbols.assign(static_cast<std::size_t>(total), 0);
        for (int sym = 0; sym < num_symbols; ++sym) {
            if (lengths[sym] > 0)
                symbols[static_cast<std::size_t>(offsets[lengths[sym]]++)] = sym;
        }
        return true;
    }

    bool decode(BitReader& br, int& out_symbol) const {
        int code = 0;
        int first = 0;
        int index = 0;
        for (int len = 1; len <= kMaxBits; ++len) {
            std::uint32_t bit = 0;
            if (!br.read_bits(1, bit))
                return false;
            code |= static_cast<int>(bit);
            const int cnt = count[len];
            if (code - cnt < first) {
                out_symbol = symbols[static_cast<std::size_t>(index + (code - first))];
                return true;
            }
            index += cnt;
            first = (first + cnt) << 1;
            code <<= 1;
        }
        return false;
    }
};

inline bool inflate_zlib(const std::vector<std::uint8_t>& src,
                         std::size_t expected_size,
                         std::vector<std::uint8_t>& out) {
    if (src.size() < 6)
        return false;
    const std::uint8_t cmf = src[0];
    const std::uint8_t flg = src[1];
    if ((cmf & 0x0Fu) != 8 || ((static_cast<unsigned>(cmf) * 256u + flg) % 31u) != 0 || (flg & 0x20u) != 0)
        return false;

    BitReader br{src.data() + 2, src.size() - 2};
    out.clear();
    out.reserve(expected_size);

    static constexpr std::array<int, 29> kLenBase{
        3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
        35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
    static constexpr std::array<int, 29> kLenExtra{
        0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
        3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
    static constexpr std::array<int, 30> kDistBase{
        1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
        257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
    static constexpr std::array<int, 30> kDistExtra{
        0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
        7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
    static constexpr std::array<int, 19> kCodeLenOrder{
        16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};

    std::uint32_t bfinal = 0;
    do {
        std::uint32_t btype = 0;
        if (!br.read_bits(1, bfinal) || !br.read_bits(2, btype))
            return false;
        if (btype == 0) {
            std::array<std::uint8_t, 4> hdr{};
            if (!br.read_bytes(hdr.data(), 4))
                return false;
            const std::uint16_t len = static_cast<std::uint16_t>(hdr[0] | (hdr[1] << 8));
            const std::uint16_t nlen = static_cast<std::uint16_t>(hdr[2] | (hdr[3] << 8));
            if (static_cast<std::uint16_t>(len ^ 0xFFFFu) != nlen)
                return false;
            if (out.size() + len > expected_size)
                return false;
            const std::size_t prev = out.size();
            out.resize(prev + len);
            if (!br.read_bytes(out.data() + prev, len))
                return false;
        } else if (btype == 1 || btype == 2) {
            HuffmanTree lit_tree, dist_tree;
            if (btype == 1) {
                std::array<int, 288> lit_lens{};
                for (int i = 0; i <= 143; ++i) lit_lens[i] = 8;
                for (int i = 144; i <= 255; ++i) lit_lens[i] = 9;
                for (int i = 256; i <= 279; ++i) lit_lens[i] = 7;
                for (int i = 280; i <= 287; ++i) lit_lens[i] = 8;
                std::array<int, 32> dist_lens{};
                dist_lens.fill(5);
                if (!lit_tree.build(lit_lens.data(), 288) || !dist_tree.build(dist_lens.data(), 32))
                    return false;
            } else {
                std::uint32_t hlit = 0, hdist = 0, hclen = 0;
                if (!br.read_bits(5, hlit) || !br.read_bits(5, hdist) || !br.read_bits(4, hclen))
                    return false;
                const int nlit = static_cast<int>(hlit) + 257;
                const int ndist = static_cast<int>(hdist) + 1;
                const int nclen = static_cast<int>(hclen) + 4;
                if (nlit > 286 || ndist > 30)
                    return false;
                std::array<int, 19> clen_lens{};
                for (int i = 0; i < nclen; ++i) {
                    std::uint32_t v = 0;
                    if (!br.read_bits(3, v))
                        return false;
                    clen_lens[kCodeLenOrder[i]] = static_cast<int>(v);
                }
                HuffmanTree clen_tree;
                if (!clen_tree.build(clen_lens.data(), 19))
                    return false;
                std::vector<int> all_lens(static_cast<std::size_t>(nlit + ndist), 0);
                int idx = 0;
                while (idx < nlit + ndist) {
                    int sym = 0;
                    if (!clen_tree.decode(br, sym))
                        return false;
                    if (sym < 16) {
                        all_lens[static_cast<std::size_t>(idx++)] = sym;
                    } else if (sym == 16) {
                        std::uint32_t rep = 0;
                        if (idx == 0 || !br.read_bits(2, rep))
                            return false;
                        const int prev = all_lens[static_cast<std::size_t>(idx - 1)];
                        for (std::uint32_t k = 0; k < rep + 3 && idx < nlit + ndist; ++k)
                            all_lens[static_cast<std::size_t>(idx++)] = prev;
                    } else if (sym == 17) {
                        std::uint32_t rep = 0;
                        if (!br.read_bits(3, rep))
                            return false;
                        for (std::uint32_t k = 0; k < rep + 3 && idx < nlit + ndist; ++k)
                            all_lens[static_cast<std::size_t>(idx++)] = 0;
                    } else if (sym == 18) {
                        std::uint32_t rep = 0;
                        if (!br.read_bits(7, rep))
                            return false;
                        for (std::uint32_t k = 0; k < rep + 11 && idx < nlit + ndist; ++k)
                            all_lens[static_cast<std::size_t>(idx++)] = 0;
                    } else {
                        return false;
                    }
                }
                if (!lit_tree.build(all_lens.data(), nlit) || !dist_tree.build(all_lens.data() + nlit, ndist))
                    return false;
            }
            for (;;) {
                int sym = 0;
                if (!lit_tree.decode(br, sym))
                    return false;
                if (sym < 256) {
                    if (out.size() >= expected_size)
                        return false;
                    out.push_back(static_cast<std::uint8_t>(sym));
                } else if (sym == 256) {
                    break;
                } else if (sym <= 285) {
                    const int li = sym - 257;
                    std::uint32_t lextra = 0;
                    if (!br.read_bits(kLenExtra[li], lextra))
                        return false;
                    const std::size_t match_len = static_cast<std::size_t>(kLenBase[li]) + lextra;
                    int dsym = 0;
                    if (!dist_tree.decode(br, dsym) || dsym >= 30)
                        return false;
                    std::uint32_t dextra = 0;
                    if (!br.read_bits(kDistExtra[dsym], dextra))
                        return false;
                    const std::size_t dist = static_cast<std::size_t>(kDistBase[dsym]) + dextra;
                    if (dist == 0 || dist > out.size() || out.size() + match_len > expected_size)
                        return false;
                    for (std::size_t k = 0; k < match_len; ++k)
                        out.push_back(out[out.size() - dist]);
                } else {
                    return false;
                }
            }
        } else {
            return false;
        }
    } while (!bfinal);

    return out.size() == expected_size;
}

inline std::uint32_t read_be32(const std::uint8_t* p) {
    return (static_cast<std::uint32_t>(p[0]) << 24) | (static_cast<std::uint32_t>(p[1]) << 16) |
           (static_cast<std::uint32_t>(p[2]) << 8) | static_cast<std::uint32_t>(p[3]);
}

inline std::uint8_t paeth_predictor(std::uint8_t a, std::uint8_t b, std::uint8_t c) {
    const int p = static_cast<int>(a) + static_cast<int>(b) - static_cast<int>(c);
    const int pa = std::abs(p - static_cast<int>(a));
    const int pb = std::abs(p - static_cast<int>(b));
    const int pc = std::abs(p - static_cast<int>(c));
    if (pa <= pb && pa <= pc)
        return a;
    if (pb <= pc)
        return b;
    return c;
}

inline bool decode_png_file(const std::filesystem::path& path, DecodedRgba& result) {
    std::error_code ec;
    const auto file_size = std::filesystem::file_size(path, ec);
    if (ec || file_size < 33 || file_size > 4u * 1024u * 1024u)
        return false;
    std::ifstream file(path, std::ios::binary);
    if (!file)
        return false;
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(file_size));
    if (!file.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size())))
        return false;

    static constexpr std::array<std::uint8_t, 8> kSig{137, 80, 78, 71, 13, 10, 26, 10};
    if (std::memcmp(bytes.data(), kSig.data(), kSig.size()) != 0)
        return false;

    std::uint32_t width = 0, height = 0;
    std::uint8_t bit_depth = 0, color_type = 0, interlace = 0;
    bool have_ihdr = false;
    std::vector<std::uint8_t> idat;

    std::size_t pos = 8;
    while (pos + 12 <= bytes.size()) {
        const std::uint32_t len = read_be32(bytes.data() + pos);
        const std::uint8_t* type = bytes.data() + pos + 4;
        if (pos + 12 + len > bytes.size())
            return false;
        const std::uint8_t* chunk = bytes.data() + pos + 8;
        if (std::memcmp(type, "IHDR", 4) == 0 && len == 13) {
            width = read_be32(chunk);
            height = read_be32(chunk + 4);
            bit_depth = chunk[8];
            color_type = chunk[9];
            interlace = chunk[12];
            if (width == 0 || height == 0 || width > 1024 || height > 1024 || bit_depth != 8 ||
                (color_type != 2 && color_type != 6) || chunk[10] != 0 || chunk[11] != 0 || interlace != 0)
                return false;
            have_ihdr = true;
        } else if (std::memcmp(type, "IDAT", 4) == 0) {
            if (idat.size() + len > 4u * 1024u * 1024u)
                return false;
            idat.insert(idat.end(), chunk, chunk + len);
        } else if (std::memcmp(type, "IEND", 4) == 0) {
            break;
        }
        pos += 12 + len;
    }

    if (!have_ihdr || idat.empty())
        return false;

    const std::size_t bpp = (color_type == 6) ? 4 : 3;
    const std::size_t stride = static_cast<std::size_t>(width) * bpp;
    const std::size_t raw_size = static_cast<std::size_t>(height) * (stride + 1);
    std::vector<std::uint8_t> raw;
    if (!inflate_zlib(idat, raw_size, raw))
        return false;

    std::vector<std::uint8_t> recon(static_cast<std::size_t>(height) * stride, 0);
    for (std::uint32_t y = 0; y < height; ++y) {
        const std::uint8_t filter = raw[static_cast<std::size_t>(y) * (stride + 1)];
        const std::uint8_t* src_row = raw.data() + static_cast<std::size_t>(y) * (stride + 1) + 1;
        std::uint8_t* dst_row = recon.data() + static_cast<std::size_t>(y) * stride;
        const std::uint8_t* prev_row = (y > 0) ? (recon.data() + static_cast<std::size_t>(y - 1) * stride) : nullptr;
        for (std::size_t x = 0; x < stride; ++x) {
            const std::uint8_t left = (x >= bpp) ? dst_row[x - bpp] : 0;
            const std::uint8_t up = prev_row ? prev_row[x] : 0;
            const std::uint8_t up_left = (prev_row && x >= bpp) ? prev_row[x - bpp] : 0;
            std::uint8_t val = src_row[x];
            switch (filter) {
            case 0:
                break;
            case 1:
                val = static_cast<std::uint8_t>(val + left);
                break;
            case 2:
                val = static_cast<std::uint8_t>(val + up);
                break;
            case 3:
                val = static_cast<std::uint8_t>(val + ((static_cast<int>(left) + static_cast<int>(up)) >> 1));
                break;
            case 4:
                val = static_cast<std::uint8_t>(val + paeth_predictor(left, up, up_left));
                break;
            default:
                return false;
            }
            dst_row[x] = val;
        }
    }

    result.width = width;
    result.height = height;
    result.pixels.resize(static_cast<std::size_t>(width) * height * 4);
    if (bpp == 4) {
        result.pixels = std::move(recon);
    } else {
        for (std::size_t i = 0, n = static_cast<std::size_t>(width) * height; i < n; ++i) {
            result.pixels[i * 4 + 0] = recon[i * 3 + 0];
            result.pixels[i * 4 + 1] = recon[i * 3 + 1];
            result.pixels[i * 4 + 2] = recon[i * 3 + 2];
            result.pixels[i * 4 + 3] = 255;
        }
    }
    return true;
}

} // namespace fallback_png

class FallbackAvatarRenderer {
    GLuint texture_{0};
    bool load_attempted_{false};

    static std::vector<std::filesystem::path> candidate_paths(const RuntimePaths& paths) {
        std::vector<std::filesystem::path> list;
        if (!paths.data_dir.empty())
            list.push_back(std::filesystem::path(paths.data_dir) / "assets/ui/tianyi_icon.png");
        if (!paths.config_dir.empty()) {
            const std::filesystem::path cfg(paths.config_dir);
            list.push_back(cfg / "assets/ui/tianyi_icon.png");
            list.push_back(cfg.parent_path() / "assets/ui/tianyi_icon.png");
        }
        list.push_back("assets/ui/tianyi_icon.png");
#ifdef AGENTLUO_UI_CONFIG_DIR
        list.push_back(std::filesystem::path(AGENTLUO_UI_CONFIG_DIR) / "assets/ui/tianyi_icon.png");
#endif
        return list;
    }

    void ensure_loaded(const RuntimePaths& paths) {
        if (load_attempted_)
            return;
        load_attempted_ = true;
        fallback_png::DecodedRgba decoded;
        for (const auto& candidate : candidate_paths(paths)) {
            std::error_code ec;
            if (!std::filesystem::is_regular_file(candidate, ec))
                continue;
            if (fallback_png::decode_png_file(candidate, decoded))
                break;
        }
        if (decoded.pixels.empty() || decoded.width == 0 || decoded.height == 0)
            return;
        glGenTextures(1, &texture_);
        if (!texture_)
            return;
        glBindTexture(GL_TEXTURE_2D, texture_);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexImage2D(GL_TEXTURE_2D,
                     0,
                     GL_RGBA8,
                     static_cast<GLsizei>(decoded.width),
                     static_cast<GLsizei>(decoded.height),
                     0,
                     GL_RGBA,
                     GL_UNSIGNED_BYTE,
                     decoded.pixels.data());
        glBindTexture(GL_TEXTURE_2D, 0);
    }

  public:
    void destroy() noexcept {
        if (texture_) {
            glDeleteTextures(1, &texture_);
            texture_ = 0;
        }
        load_attempted_ = false;
    }

    void draw(const RuntimePaths& paths,
              const std::string& theme_id,
              const Json& theme_tokens,
              const UiStageBounds& stage,
              bool speaking,
              bool in_call) {
        if (stage.width < 80.f || stage.height < 80.f)
            return;
        ensure_loaded(paths);

        const UiTheme theme{theme_id, theme_tokens};
        auto* draw_list = ImGui::GetBackgroundDrawList();
        const float min_side = std::min(stage.width, stage.height);
        const float scale = std::clamp(stage.scale, 0.75f, 1.25f);
        const float time = static_cast<float>(ImGui::GetTime());
        const float breath = 1.0f + (speaking ? 0.036f : 0.022f) * std::sin(time * (speaking ? 3.2f : 1.75f));
        const float radius = std::clamp(min_side * 0.17f, 54.f, 108.f) * scale * breath;

        const ImVec2 center(stage.x + stage.width * 0.5f + stage.offset_x,
                            stage.y + stage.height * 0.44f + stage.offset_y);

        // 柔和天依蓝呼吸光环
        ImVec4 glow_outer = theme.color("accent");
        glow_outer.w = speaking ? 0.16f : 0.10f;
        draw_list->AddCircleFilled(center, radius + 20.f * breath, ImGui::GetColorU32(glow_outer), 64);

        ImVec4 glow_inner = theme.color("accent");
        glow_inner.w = speaking ? 0.28f : 0.18f;
        draw_list->AddCircleFilled(center, radius + 10.f, ImGui::GetColorU32(glow_inner), 64);

        // 天依蓝双层渐变描边环
        draw_list->AddCircleFilled(center, radius + 4.f, ImGui::GetColorU32(theme.color("accent")), 64);
        draw_list->AddCircle(center, radius + 4.f, ImGui::GetColorU32(theme.color("accent_deep")), 64, 2.0f);

        const ImVec2 img_min(center.x - radius, center.y - radius);
        const ImVec2 img_max(center.x + radius, center.y + radius);
        if (texture_) {
            draw_list->AddCircleFilled(center, radius, ImGui::GetColorU32(theme.color("surface")), 64);
            draw_list->AddImageRounded(static_cast<ImTextureID>(texture_),
                                       img_min,
                                       img_max,
                                       ImVec2(0.f, 0.f),
                                       ImVec2(1.f, 1.f),
                                       IM_COL32_WHITE,
                                       radius);
        } else {
            // 图片缺失时平滑回退到高对比度天依蓝圆形徽标
            draw_list->AddCircleFilled(center, radius, ImGui::GetColorU32(theme.color("accent_soft")), 64);
            draw_icon(draw_list,
                      "music",
                      ImVec2(center.x, center.y - radius * 0.14f),
                      radius * 0.68f,
                      ImGui::GetColorU32(theme.color("accent_deep")),
                      2.6f);
            ImGui::PushFont(nullptr, theme.metric("font_size_body"));
            const char* monogram = "洛天依";
            const auto msize = ImGui::CalcTextSize(monogram);
            draw_list->AddText(ImVec2(center.x - msize.x * 0.5f, center.y + radius * 0.30f),
                               ImGui::GetColorU32(theme.color("ink")),
                               monogram);
            ImGui::PopFont();
        }

        // 底部克制的状态胶囊
        const char* pill_text = in_call ? "语音通话中 · 头像呼吸态" : "Live2D 降级模式 · 静态头像占位";
        ImGui::PushFont(nullptr, theme.metric("font_size_aux"));
        const auto text_size = ImGui::CalcTextSize(pill_text);
        const float pad_x = 14.f;
        const float pad_y = 6.f;
        const float pill_w = text_size.x + pad_x * 2.f + 14.f;
        const float pill_h = text_size.y + pad_y * 2.f;
        const float pill_y = center.y + radius + 16.f;
        if (pill_y + pill_h < stage.y + stage.height - 10.f) {
            const ImVec2 pmin(center.x - pill_w * 0.5f, pill_y);
            const ImVec2 pmax(center.x + pill_w * 0.5f, pill_y + pill_h);
            draw_list->AddRectFilled(pmin, pmax, ImGui::GetColorU32(theme.color("surface")), pill_h * 0.5f);
            draw_list->AddRect(
                pmin, pmax, ImGui::GetColorU32(theme.color("border2")), pill_h * 0.5f, 0, theme.metric("border_width"));
            draw_status_dot(draw_list,
                            ImVec2(pmin.x + pad_x + 3.f, pmin.y + pill_h * 0.5f),
                            3.5f,
                            ImGui::GetColorU32(theme.color(in_call ? "ok" : "accent_deep")),
                            true);
            draw_list->AddText(ImVec2(pmin.x + pad_x + 12.f, pmin.y + (pill_h - text_size.y) * 0.5f),
                               ImGui::GetColorU32(theme.color("ink2")),
                               pill_text);
        }
        ImGui::PopFont();
    }
};

} // namespace agentluo::ui_shell
