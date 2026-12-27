#pragma once
#include <filesystem>
#include <string_view>

#include "base_chests.h"
#include "plan.h"

// A file per base. Entity IDs are used only while the game is running.
class LayoutStore {
public:
    void configure(const std::filesystem::path& directory, std::string_view ini);
    Layout restore(const std::vector<RawChest>& raw, const Rules& rules) const;
    bool save(const std::vector<RawChest>& raw, const Layout& layout) const;
    // Label records survive INI changes and adding or moving other chests.
    bool record_name(const ChestPosition& position, size_t capacity, std::string_view label) const;
    bool automatic_name(const RawChest& chest) const;
    // Ambiguous positions cannot identify either chest across restarts.
    static std::optional<ChestPosition> unique_position(const std::vector<RawChest>& raw, size_t index);

    // Optional migration for snapshots captured before positions were available.
    bool export_seed(const std::vector<RawChest>& raw, const Layout& layout) const;

private:
    std::filesystem::path directory_;
    uint64_t settings_ = 0;
};
