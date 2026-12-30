// Execute the complete production function and actual owners. Only translation
// (which needs the recompiler) and Vulkan calls are replaced with synthetic data.
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "FAIL:%d %s\n", __LINE__, #x); std::exit(1); } } while (0)
using VkShaderModule = uintptr_t;
using VkDescriptorSetLayout = uintptr_t;
using VkPipelineLayout = uintptr_t;
using VkPipeline = uintptr_t;
using VkDescriptorType = uint32_t;
using VkShaderStageFlagBits = uint32_t;
using VkShaderStageFlags = uint32_t;
using VkPrimitiveTopology = uint32_t;
constexpr uintptr_t VK_NULL_HANDLE = 0;
constexpr uint32_t VK_SHADER_STAGE_VERTEX_BIT = 1;
constexpr uint32_t VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST = 3;
namespace Shader { struct Info {}; }
namespace program_hooks { struct Curve {}; }   // (a mod's CURVE hook: none here)
#include "seed_types.inc"

struct {
    uintptr_t device = 123;
    bool mesh_shader = true, mesh_fallback = false;
    bool uses_mesh_fallback(bool) const { return false; }
} dev;
std::map<VkShaderModule, unsigned> destroyed;
unsigned created = 0, releases = 0;
VkShaderModule make_test_module() {
    const VkShaderModule module = ++created;
    CHECK(destroyed.emplace(module, 0).second);
    return module;
}
void vkDestroyShaderModule(uintptr_t device, VkShaderModule module, const void* allocator) {
    CHECK(device == dev.device && allocator == nullptr && module != VK_NULL_HANDLE);
    auto it = destroyed.find(module);
    CHECK(it != destroyed.end() && it->second == 0);
    ++it->second;
    ++releases;
}
struct NvnState { uint32_t nvattr = 0, vattr[16]{}; };
struct Code { bool ok = true; };
struct SeedStage { uint32_t stage = 0; };
struct { std::unordered_map<uint64_t, uint32_t> index; std::vector<SeedStage> stages; } seed;
Code stage_of_seed(const SeedStage&) { return {}; }
uint64_t mesh_key(const Code*, const Code&, const Code*, const Code*, const uint8_t*) { return 71; }
uint64_t graphics_key(const Code&, const Code*, const uint32_t*, const uint8_t*, const program_hooks::Curve*, const Code*) { return 31; }
std::shared_ptr<const program_hooks::Curve> curve_for(const Code*) { return nullptr; }
const Code* geometry_code(const Code* gs) { return gs; }   // ((inhale) geometry_stage_inhale.h)
thread_local const std::vector<uint8_t>* questions_in = nullptr;
thread_local size_t questions_at = 0;
thread_local const std::vector<Program::Answer>* answers_in = nullptr;
std::mutex shader_mu;
std::unordered_map<uint64_t, std::vector<std::unique_ptr<Program>>> programs;
bool translation_fails = false, null_only = false;
unsigned graphics_calls = 0, mesh_calls = 0;

// (inhale) A synthetic overflow variant. Real descriptor selection is covered separately.
struct Forced { std::vector<uint8_t>* graphics_questions = nullptr; };
thread_local Forced* forced = nullptr;
thread_local std::vector<std::vector<uint32_t>>* seed_capture = nullptr;
Program base, warm;
const Program* loaded = &base;
unsigned plain_calls = 0, writes = 0;
const Program* program_find_plain(uint64_t key) { CHECK(key == 31); return loaded; }
const Program* seed_plain_of(const uint64_t*, bool, const uint32_t*, const uint8_t*);
bool kirby_integer_textures(const Program& p, uint64_t wanted, Forced&) { CHECK(p.variant == 1); return wanted != 97; }
uint64_t portable_variant(const Program& p) { return p.variant; }
void program_cache_save(const Program& p, const std::vector<std::vector<uint32_t>>& blobs) {
    CHECK(!p.failed && (p.variant == 99 || p.variant == 1) && blobs.size() == 1 && blobs[0][0] == 123);
    ++writes;
}

void synthetic_translation(Program& p, const NvnState& s, unsigned modules) {
    CHECK(s.nvattr == 16 && s.vattr[0] == 12);
    const bool unbound = !forced && !questions_in;
    if (unbound) {
        ++plain_calls;
        CHECK(seed_capture && !answers_in && p.key == 31 && p.codes[0] == 42 && p.codes[1] == 43);
        seed_capture->push_back({123});
    } else if (forced) {
        CHECK(!questions_in && !answers_in && seed_capture && forced->graphics_questions == &p.questions);
        seed_capture->push_back({123});
    } else {
        CHECK(!seed_capture);
        CHECK(questions_in && questions_in->size() == 1 && (*questions_in)[0] == 4);
        CHECK(answers_in && answers_in->size() == 1 && (*answers_in)[0].type == 2);
    }
    CHECK(questions_at == 0);
    for (unsigned i = 0; i < modules; ++i) {
        Stage stage;
        if (!null_only) stage.module = make_test_module();
        p.stages.push_back(std::move(stage));
    }
    // Failed translation can also leave a stage with no module.
    p.stages.emplace_back();
    p.variant = unbound ? 1 : 99;
    p.failed = translation_fails;
    p.ready = true;
}
void translate_into(Program& p, const NvnState& s, const Code*, const Code*, const Code*, const uint8_t*, bool, const Code*) {
    if (forced || questions_in) ++graphics_calls;
    synthetic_translation(p, s, 1);
}
void translate_mesh_into(Program& p, const NvnState& s, const Code*, const Code&, const Code*, const Code*, const uint8_t*) {
    ++mesh_calls;
    synthetic_translation(p, s, 2);
}
#include "seed_function.inc"

int main(int argc, char** argv) {
    CHECK(argc == 2);
    const std::string name = argv[1];
    const bool mesh = name == "mesh_failure";
    translation_fails = name == "graphics_failure" || mesh || name == "null_failure";
    null_only = name == "null_failure";
    seed.index.emplace(42, 0);
    seed.stages.push_back({mesh ? 7u : 0u});
    seed.index.emplace(43, 1);
    seed.stages.push_back({1});
    seed.index.emplace(44, 2);
    seed.stages.push_back({6});
    const uint64_t code[3] = {42, 43, mesh ? 44u : 0u};
    uint32_t attributes[16] = {12};
    const uint8_t color_types[8]{};
    const std::vector<uint8_t> questions{4};
    const std::vector<Program::Answer> answers{{0, 0, 2, false}};
    if (name.starts_with("overflow_")) {
        base.variant = 1;
        warm.answers.push_back({0, 0, 0x82, false});
        if (name == "overflow_no_cache") loaded = nullptr;
        if (name == "overflow_typed_first" || name == "overflow_unsupported") loaded = &warm;
        if (name == "overflow_unsupported") {
            for (int attempt = 0; attempt < 2; ++attempt) {
                CHECK(!seed_variant_made(code, false, attributes, color_types, nullptr, nullptr, 97));
                CHECK(!forced && !seed_capture && !writes && !graphics_calls && programs.empty());
                CHECK(created == releases);
            }
            return 0;
        }
        if (name == "overflow_exact_base") {
            loaded = nullptr;
            const auto* exact = seed_variant_made(code, false, attributes, color_types, nullptr, nullptr, 1);
            CHECK(exact && exact->variant == 1 && programs.at(31).front().get() == exact);
            CHECK(!seed_capture && !forced && writes == 1 && !graphics_calls && created == 1 && releases == 0);
            return 0;
        }
        if (name == "overflow_unbound_failed") {
            loaded = nullptr;
            translation_fails = true;
            CHECK(!seed_variant_made(code, false, attributes, color_types, nullptr, nullptr, 99));
            CHECK(!seed_capture && !forced && !writes && !graphics_calls && created == 1 && releases == 1 && programs.empty());
            return 0;
        }
        const bool mismatch = name == "overflow_mismatch";
        translation_fails = name == "overflow_failure";
        const auto* p = seed_variant_made(code, false, attributes, color_types, nullptr, nullptr, mismatch ? 98 : 99);
        CHECK(!questions_in && !answers_in && !forced && !seed_capture);
        CHECK(plain_calls == unsigned(loaded != &base) && graphics_calls == 1 && created == 1 + plain_calls);
        if (mismatch || translation_fails) {
            CHECK(!p && programs.empty() && releases == 1 && writes == 0);
        } else {
            CHECK(p && programs.at(31).size() == 1 && programs.at(31).front().get() == p && releases == plain_calls && writes == 1);
            if (loaded == &warm) {
                // A later unbound record must persist, even after a different variant was recovered.
                const auto* exact = seed_variant_made(code, false, attributes, color_types, nullptr, nullptr, 1);
                CHECK(exact && exact->variant == 1 && programs.at(31).size() == 2 && writes == 2);
                CHECK(created == 3 && releases == 1 && !seed_capture && !forced);
            }
        }
        return 0;
    }
    const auto* result = seed_variant_of(code, mesh, attributes, color_types, questions, answers);
    CHECK(!forced && !seed_capture && !writes);
    CHECK(questions_in == nullptr && answers_in == nullptr);
    CHECK(graphics_calls == (mesh ? 0u : 1u) && mesh_calls == (mesh ? 1u : 0u));
    if (translation_fails) {
        CHECK(result == nullptr && programs.empty());
        CHECK(created == (null_only ? 0u : mesh ? 2u : 1u));
        std::printf("failed seed variant: created=%u destroyed=%u cached=%zu\n", created, releases, programs.size());
        CHECK(releases == created);
    } else {
        CHECK(result && programs.size() == 1 && programs.at(31).size() == 1);
        CHECK(result == programs.at(31).front().get());
        CHECK(result->stages[0].module == 1 && created == 1 && releases == 0);
        CHECK(result->codes[0] == 42 && result->codes[1] == 43);
        if (name == "duplicate") {
            const auto* duplicate = seed_variant_of(code, false, attributes, color_types, questions, answers);
            CHECK(duplicate == result && programs.at(31).size() == 1);
            CHECK(created == 2 && releases == 1);
            CHECK(destroyed.at(1) == 0 && destroyed.at(2) == 1);
            CHECK(questions_in == nullptr && answers_in == nullptr);
        } else CHECK(name == "success");
    }
    // The process owns the synthetic retained handles until exit; clearing the
    // cache must not supply the cleanup under test or hide premature destruction.
    programs.clear();
    std::puts("seed variant module ownership passed");
}
