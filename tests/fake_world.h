#pragma once
// A tiny game world in memory, laid out the way the functions of the game
// expect it. Lets the tests run the real lookups without starting the game.
#include <cstdint>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <vector>

class FakeWorld {
public:
    static constexpr uint32_t kPlayer = 3;

    FakeWorld() {
        put(ecs_, 0x0, system_);
        put(ecs_, 0x8, uint32_t{1});
        put(system_, 0x30, world_);
        put(system_, 0x38, world_);
        put(world_, 0x8, uint8_t{1});  // changes do not have to be sent to players
        put(system_, 0x838, rows_);
        put(rows_, 0x0, kPlayer);
        make_map(world_ + 0x148, 4);
        make_map(items_ + 0x38, 4);
        // The table of strings keeps the same map with 64-bit keys at +190h.
        make_map(strings_ + 0x190, 8);
        put(strings_, 0x1E0, static_cast<uint32_t>(kCapacity / 2));  // grow above this
        // The texts themselves lie in a pool.
        put(strings_, 0x1E8, block(kMaxNames * kNodeSize));
        put(strings_, 0x210, kMaxNames);
        put(strings_, 0x214, kNodeSize);

        put(state_, 0x58, strings_);
        // The server is another object, it owns the state.
        put(server_, 0x58, strings_);
        put(server_, 0x1D0, server_world_);
        put(server_, 0x1D8, state_);
        put(state_, 0x1D8, items_);
        put(state_, 0x2B0, bases_);
        uint8_t* const players = state_ + 0x498;
        put(players, (kPlayer - 1) * 0xA0, kPlayer);
        put(players, (kPlayer - 1) * 0xA0 + 0x9D, uint8_t{2});

        put(bases_, 0x10, players);
        put(bases_, 0x24, uint32_t{1});
        const float box[] = {0, 0, 0}, box_end[] = {100, 100, 100};
        std::memcpy(bases_ + 0x120, box, sizeof box);
        std::memcpy(bases_ + 0x130, box_end, sizeof box_end);
        put(bases_, 0x140, uint32_t{1});

        put(action_, 0x10, input_);
        put(action_, 0xB0, players);
        put(action_, 0xC8, bases_);
        put(action_, 0xD8, items_);
        for (const size_t type : {0xA8, 0x100, 0x110, 0x130, 0x148, 0x150, 0x158, 0x160, 0x168, 0x178, 0x190}) {
            auto* const handle = block(8);
            put(handle, 0, static_cast<uint16_t>(type / 8));
            put(action_, type, handle);
        }
    }

    void* ecs() { return ecs_; }
    uint8_t* action() { return action_; }
    uint8_t* server_state() { return state_; }
    uint8_t* server() { return server_; }
    void open(uint32_t id) { put(input_, 0x74, id); }
    void move_player_out() { put(state_ + 0x498, (kPlayer - 1) * 0xA0 + 0x9D, uint8_t{0}); }

    // An item with its own state, like a weapon, is an entity too.
    void add_instance(uint32_t id) {
        auto* const entity = add_entity(id);
        for (const size_t type : {0x158, 0x168, 0x178, 0x190}) component(entity, type, 0x80);
    }

    const uint8_t* instance_component(uint32_t id, size_t type) {
        return get<uint8_t*>(entities_.at(id), 0x20) + type / 8 * 0x100 + 0x80;
    }

    void add_item(uint32_t id, const uint8_t* info) { add(items_ + 0x38, id, info, id); }

    // What the message handler of the game needs to find the name of an entity.
    void set_name_type(uint32_t type) {
        auto* const types = block(0x100);
        auto* const map = types + 0x88;
        make_map(map, 4);
        const uint64_t slot = type % kCapacity;
        get<uint8_t*>(map, 0x08)[slot / 8] |= static_cast<uint8_t>(1 << slot % 8);
        put(get<uint8_t*>(map, 0x28), slot * 4, type);
        put(get<uint8_t*>(map, 0x40), slot * 2, static_cast<uint16_t>(0x130 / 8));
        put(map, 0x54, uint32_t{1});
        put(world_, 0, types);
    }

    // The game makes this change in its own memory layout, the test only needs the result.
    void add_name(uint32_t id, uint64_t string_id) { put(component(entities_.at(id), 0x130, 8), 0, string_id); }

    uint32_t name_count() const { return get<uint32_t>(strings_, 0x200); }
    void set_name_count(uint32_t count) { put(strings_, 0x200, count); }
    // How many chests have this name, 0 if it is not in the table.
    uint32_t name_uses(const std::string& name) const {
        const auto* const nodes = get<const uint8_t*>(strings_, 0x1E8);
        uint32_t uses = 0;
        for (uint32_t i = 0; i < get<uint32_t>(strings_, 0x218); ++i) {
            const auto* const node = nodes + i * kNodeSize;
            const auto uses_here = get<uint32_t>(node, 0x138);
            if (uses_here && get<uint64_t>(node, 0x20) == name.size() &&
                std::memcmp(get<const char*>(node, 0x18), name.data(), name.size()) == 0) {
                uses += uses_here;
            }
        }
        return uses;
    }

    void forget_names() { put(strings_, 0x1E4, uint32_t{0}); }

    // stacks: item id, amount, instance id
    void add_chest(uint32_t id, const std::string& name, std::vector<std::vector<uint32_t>> stacks, uint32_t pages = 1,
                   bool accepts = true, int choice = -1, bool in_base = true, float x = 50) {
        auto* const chest = add_entity(id);
        auto* const setup = component(chest, 0x160, 0x54);
        for (uint32_t p = 0; p < pages; ++p) {
            const uint32_t page_id = id * 100 + p;
            put(setup, p * 4, page_id);
            setup[0x40 + p] = 4;
            auto* const page = component(add_entity(page_id), 0x148, 0x60);
            pages_[page_id] = page;
            for (uint32_t s = 0; s < 8 && p * 8 + s < stacks.size(); ++s) {
                std::memcpy(page + s * 12, stacks[p * 8 + s].data(), 12);
            }
        }
        setup[0x53] = 1;
        auto* const transform = component(chest, 0x110, 0x38);
        put(transform, 0, static_cast<int64_t>(x * 4294967296.0));
        put(transform, 8, int64_t{50} << 32);
        put(transform, 16, int64_t{50} << 32);

        auto* const stock = block(8);
        stock[0] = accepts;
        shared_component(chest, 0x100, stock);
        if (choice >= 0) {
            auto* const dynamic = component(chest, 0x150, 2);
            dynamic[0] = 1;
            dynamic[1] = static_cast<uint8_t>(choice);
        }
        if (!name.empty()) {
            const uint64_t string_id = 0xABC00000000ull + id;
            put(component(chest, 0x130, 8), 0, string_id);
            const auto used = get<uint32_t>(strings_, 0x218);
            auto* const node = get<uint8_t*>(strings_, 0x1E8) + used * kNodeSize;
            put(strings_, 0x200, used + 1);
            put(strings_, 0x218, used + 1);
            std::memcpy(node + 0x38, name.data(), name.size());
            put(node, 0x10, string_id);
            put(node, 0x18, node + 0x38);
            put(node, 0x20, static_cast<uint64_t>(name.size()));
            put(node, 0x28, uint64_t{0x100});
            put(node, 0x138, uint32_t{1});
            add(strings_ + 0x190, string_id, node, string_id & 0xFFFFFFFF);
        }
        if (in_base) {
            chests_.push_back(id);
            put(bases_, 0x30, chests_.data());
            put(bases_, 0x38, static_cast<uint64_t>(chests_.size()));
        }
    }

    void deposit(uint32_t inventory, uint32_t index, uint32_t item, uint32_t instance) {
        const uint32_t stack[] = {item, 1, instance};
        std::memcpy(pages_.at(inventory) + index * sizeof(stack), stack, sizeof(stack));
    }

private:
    std::map<uint32_t, uint8_t*> pages_;
    static constexpr uint64_t kCapacity = 4096;
    static constexpr uint32_t kMaxNames = 1024, kNodeSize = 0x140;

    template <class T>
    static void put(uint8_t* base, size_t offset, T value) {
        std::memcpy(base + offset, &value, sizeof value);
    }
    template <class T>
    static T get(const uint8_t* base, size_t offset) {
        T value;
        std::memcpy(&value, base + offset, sizeof value);
        return value;
    }

    uint8_t* block(size_t size) {
        blocks_.push_back(std::make_unique<uint8_t[]>(size));
        return blocks_.back().get();
    }

    // Open addressing with a bitmap of used slots, like in the game.
    void make_map(uint8_t* map, size_t key_size) {
        put(map, 0x08, block(kCapacity / 8));
        put(map, 0x10, kCapacity);
        put(map, 0x28, block(kCapacity * key_size));
        put(map, 0x40, block(kCapacity * 8));
    }

    static uint64_t entity_hash(uint32_t id) {
        uint32_t x = (id ^ id >> 16) * 0x45D9F3B;
        x = (x ^ x >> 16) * 0x45D9F3B;
        return x ^ x >> 16;
    }

    template <class Key>
    static void add(uint8_t* map, Key key, const void* value, uint64_t hash) {
        auto* const used = get<uint8_t*>(map, 0x08);
        uint64_t slot = hash % kCapacity;
        while (used[slot / 8] >> slot % 8 & 1) slot = (slot + 1) % kCapacity;
        used[slot / 8] |= static_cast<uint8_t>(1 << slot % 8);
        put(get<uint8_t*>(map, 0x28), slot * sizeof key, key);
        put(get<uint8_t*>(map, 0x40), slot * 8, value);
        put(map, 0x54, get<uint32_t>(map, 0x54) + 1);
    }

    // Every entity gets its own archetype and storage, at index 1 of 2.
    uint8_t* add_entity(uint32_t id) {
        auto* const entity = block(0x40);
        put(entity, 0x18, block(0x1000));
        put(entity, 0x20, block(0x4000));
        put(entity, 0x30, uint32_t{1});
        add(world_ + 0x148, id, entity, entity_hash(id));
        entities_[id] = entity;
        return entity;
    }

    static uint8_t* mark(uint8_t* entity, size_t index) {
        auto* const archetype = get<uint8_t*>(entity, 0x18);
        put(archetype, index / 64 * 8, get<uint64_t>(archetype, index / 64 * 8) | 1ull << index % 64);
        return archetype;
    }

    static uint8_t* component(uint8_t* entity, size_t type, uint16_t size) {
        const size_t index = type / 8;
        const auto offset = static_cast<uint16_t>(index * 0x100);
        auto* const archetype = mark(entity, index);
        put(archetype, 0x84 + index * 2, offset);
        put(archetype, 0xA84 + index * 2, size);
        return get<uint8_t*>(entity, 0x20) + offset + size;
    }

    static void shared_component(uint8_t* entity, size_t type, const void* value) {
        const size_t index = type / 8;
        const auto offset = static_cast<uint16_t>(index * 0x100);
        put(mark(entity, index), 0x584 + index * 2, offset);
        put(get<uint8_t*>(entity, 0x20), offset + 8, value);
    }

    std::vector<std::unique_ptr<uint8_t[]>> blocks_;
    std::vector<uint32_t> chests_;
    std::map<uint32_t, uint8_t*> entities_;
    uint8_t* const ecs_ = block(0x10);
    uint8_t* const system_ = block(0x900);
    uint8_t* const rows_ = block(0x20);
    uint8_t* const server_world_ = block(0xE195C0 + 0x200);
    uint8_t* const world_ = server_world_ + 0xE195C0;
    uint8_t* const items_ = block(0x100);
    uint8_t* const strings_ = block(0x240);
    uint8_t* const bases_ = block(0x200);
    uint8_t* const state_ = block(0xEA0);
    uint8_t* const server_ = block(0x2300);
    uint8_t* const action_ = block(0x1B8);
    uint8_t* const input_ = block(0x100);
};
