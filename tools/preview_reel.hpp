#pragma once

#include "warhog/ui.hpp"
#include <array>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <vector>

// Host previews share the palette-indexed frame format consumed by ui_preview.py.
class PreviewReel {
public:
    void append(const std::array<uint16_t, warhog::ui::Width * warhog::ui::Height>& pixels) {
        for (const uint16_t color : pixels) {
            auto& slot = colorSlots_[color];
            if (slot == 0) {
                if (palette_.size() == 256) throw std::runtime_error("reel uses more than 256 colours");
                palette_.push_back(color);
                slot = static_cast<uint16_t>(palette_.size());
            }
            frames_.push_back(static_cast<uint8_t>(slot - 1));
        }
    }

    void save(const std::filesystem::path& path, unsigned frameMs) const {
        using namespace warhog::ui;
        std::ofstream out(path, std::ios::binary);
        out << "WARHOGREEL " << Width << ' ' << Height << ' ' << frames_.size() / (Width * Height)
            << ' ' << frameMs << ' ' << palette_.size() << '\n';
        for (const uint16_t color : palette_) {
            const char rgb[] = {static_cast<char>(((color >> 11) & 31) * 255 / 31),
                                static_cast<char>(((color >> 5) & 63) * 255 / 63),
                                static_cast<char>((color & 31) * 255 / 31)};
            out.write(rgb, 3);
        }
        out.write(reinterpret_cast<const char*>(frames_.data()), static_cast<std::streamsize>(frames_.size()));
        if (!out) throw std::runtime_error("reel write failed");
    }

private:
    std::array<uint16_t, 1u << 16> colorSlots_{}; // RGB565 to palette slot, one-based.
    std::vector<uint16_t> palette_;
    std::vector<uint8_t> frames_;
};
