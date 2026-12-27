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
    // Optional migration for snapshots captured before positions were available.
    bool export_seed(const std::vector<RawChest>& raw, const Layout& layout) const;

private:
    std::filesystem::path directory_;
    uint64_t settings_ = 0;
};
