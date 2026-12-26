#pragma once
#include <cstdint>
#include <string>

// Texts of the game in the language the player has chosen.
class GameText {
public:
    // Watches for the moment when the game creates its text pool. Must run
    // before the game starts. Returns what was not recognised, or nothing.
    std::string install(uint8_t* module, uint8_t* spare);

    // Empty if the text does not exist or is not loaded yet.
    std::string find(uint32_t id) const;

    // Like "uk-UA", empty if unknown.
    std::string language() const;

    // For the tests: use this pool.
    void use_pool(void* pool);
};
