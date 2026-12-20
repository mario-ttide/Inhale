// (inhale) The pipeline guesser: which pipelines the shader step builds into the driver's cache when Compile shaders is All
// (the Expanded pipeline guesser row, kirby_guess.h). vk_predict.cpp predict_pipelines reads the kept program variants (their
// modules and the types of their inputs and outputs) and hands them here with the notes; kirby_guesser.cpp turns the guesses
// into pipeline notes for vk_draw.cpp predict_run to build.
//
// Upstream's prediction gave every program variant no note names every vertex layout its vertex module was noted with, times
// every set of targets its fragment module was noted with: about 370,000 pipelines from this game's 22,578 notes, 9 minutes
// on an RTX 5090, past the 1 GB that NVIDIA's shader cache keeps by default. Scored against the notes play made after them
// (docs/design.md, "2026-12-16: a guesser that guesses less"), the same hits come from about a quarter of that:
// - A vertex layout is what the pipeline bakes in: the topology's class and, for each input the program reads, the format,
//   offset and stream it reads, or zeros, and each used stream's rate. Strides and the exact topology are dynamic state, and
//   the state of streams and inputs the program does not read is in no pipeline: upstream's classes told them apart, and many
//   of its pipelines were one pipeline to the driver.
// - Each layout and each set of targets is weighed by its share of the variants noted with that module (or, when the module is
//   in no note, the one most common with its inputs or outputs, as upstream), and a pair is built when the product is
//   kMinScore or more.
// - A noted variant gets the targets that most variants with its own targets were also drawn into (kRuleConf of them, at
//   least kRuleSupport variants): play drawing a known program into a new set of targets, which upstream never guessed.
// - Depth as this device has it: a GPU without 24-bit depth draws the game's 24-bit targets as their 32-bit float twins
//   (vk_texture.cpp image_format_of), and the notes of one GPU are in the same file as another's (a game folder played on
//   two). A class is taken with this device's depth; on a device that has 24-bit depth, a 32-bit twin of a noted 24-bit class
//   is the other GPU's and is left out.
// The standard library alone: tests/test_kirby_guesser.py compiles it.
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace kirby_guess {

constexpr bool kOn = true;           // (vk_predict.cpp: false gives upstream's prediction back)
constexpr double kMinScore = 0.03;   // (a layout's share times a target set's share)
constexpr double kRuleConf = 0.1;    // (of the variants with one target set, the share also drawn into another)
constexpr size_t kRuleSupport = 3;   // (variants with both)

/// A kept program variant: its modules (by their SPIR-V) and the interface the program's key was made for
struct Face {
    uint64_t prog = 0, variant = 0, vs = 0, fs = 0;
    uint32_t vmask = 0, vints = 0, vsign = 0;   // (the vertex inputs read; of those, the integer ones and the signed ones)
    uint32_t fmask = 0, fints = 0, fsign = 0;   // (the colour outputs written; likewise)
    bool mesh = false;
};
/// What the guess reads of a pipeline note (VkFormat and VkPrimitiveTopology values as numbers)
struct Note {
    uint64_t prog = 0, variant = 0;
    uint32_t topo = 0, samples = 0, n = 0, depth = 0, has_depth = 0;
    uint32_t cf[8]{}, vattr[16]{}, div[16]{};
    int nvattr = 0;
    uint8_t vtypes[16]{}, ctypes[8]{};   // (Shader::AttributeType: attribute_type_of each vattr, note_color_types)
};
/// A pipeline to build: the variant faces[face], the vertex state of notes[vdonor], the targets of notes[odonor] with depth
struct Guess {
    size_t face = 0, vdonor = 0, odonor = 0;
    uint32_t depth = 0;
};
struct Counts {
    size_t candidates = 0, kept = 0, variants = 0;            // (variants no note names: the pairs weighed, built, and for how many)
    size_t known = 0, known_variants = 0, rules = 0;          // (noted variants' new target sets, for how many, from how many rules)
    size_t twins = 0;                                        // (target sets left out as the other GPU's depth)
    size_t notes_unfit = 0;                                   // (notes whose own types do not fit their program: the rule is wrong)
};

/// vk_predict.cpp types_fit: whether a module whose variables at those locations have those types could be drawn with these
/// attribute types (Float 0, SignedInt 1, UnsignedInt 2, SignedScaled 3, UnsignedScaled 4, FloatClamped 6)
inline bool types_fit(uint32_t locs, uint32_t ints, uint32_t sign, const uint8_t* types, int count) {
    for (int i = 0; i < count; i++) {
        if (!(locs >> i & 1)) continue;
        const bool is_int = ints >> i & 1, is_signed = sign >> i & 1;
        switch (types[i]) {
        case 0: case 6: if (is_int) return false; break;
        case 1: case 3: if (!is_int || !is_signed) return false; break;
        case 2: case 4: if (!is_int || is_signed) return false; break;
        default: break;
        }
    }
    return true;
}
inline uint32_t topology_class(uint32_t t) {   // (draw_key.h's: points, lines, triangles, patches)
    return t == 0 ? 0 : (t == 1 || t == 2 || t == 6 || t == 7) ? 1 : t == 10 ? 3 : 2;
}
using Class = std::vector<uint32_t>;
constexpr uint32_t kZeros = ~0u, kStreams = ~0u - 1;
/// The vertex input a pipeline of a program reading `locs` bakes in (build_graphics): an input with no format, past the count
/// or with no stream reads zeros
inline Class vertex_class(const Note& n, uint32_t locs, bool mesh) {
    Class c{topology_class(n.topo)};
    if (mesh) return c;
    uint32_t streams = 0;
    for (uint32_t i = 0; i < 16; i++) {
        if (!(locs >> i & 1)) continue;
        const uint32_t a = n.vattr[i], fmt = a & 0xFF, offset = (a >> 8) & 0x3FFF, stream = a >> 27;
        if ((int)i >= n.nvattr || fmt == 0 || stream >= 15) {
            c.insert(c.end(), {i, kZeros});
        } else {
            c.insert(c.end(), {i, fmt, offset, stream});
            streams |= 1u << stream;
        }
    }
    c.push_back(kStreams);
    for (uint32_t b = 0; b < 15; b++)
        if (streams >> b & 1) c.insert(c.end(), {b, n.div[b] > 1 ? n.div[b] : n.div[b] ? 1u : 0u});
    return c;
}
template <class DeviceDepth> Class output_class(const Note& n, DeviceDepth device_depth) {
    Class c{n.samples};
    for (uint32_t i = 0; i < n.n && i < 8; i++) c.push_back(n.cf[i]);
    c.push_back(n.has_depth ? device_depth(n.depth) : 0);
    return c;
}
struct ClassHash {
    size_t operator()(const Class& c) const {
        uint64_t h = 0xcbf29ce484222325ull;
        for (uint32_t w : c) h = (h ^ w) * 0x100000001b3ull;
        return (size_t)h;
    }
};
/// Each class once, by number, with the first note that had it
struct Classes {
    std::unordered_map<Class, size_t, ClassHash> id;
    std::vector<const Class*> of;
    std::vector<size_t> donor;
    size_t add(const Class& c, size_t note) {
        const auto [it, fresh] = id.try_emplace(c, of.size());
        if (fresh) of.push_back(&it->first), donor.push_back(note);
        return it->second;
    }
};
/// The variants noted with a module (or a signature): each class, in the order first noted, and the variants that had it
struct Group {
    std::vector<size_t> order;
    std::unordered_map<size_t, std::unordered_set<size_t>> by;
    std::unordered_set<size_t> variants;
    void add(size_t cls, size_t face) {
        auto [it, fresh] = by.try_emplace(cls);
        if (fresh) order.push_back(cls);
        it->second.insert(face);
        variants.insert(face);
    }
};
/// The guesser's rules, in the predicted keys' stamp (vk_draw.cpp predicted_keys_write): a guess made by other rules (upstream's,
/// or these before a change) is not a finished prediction, and the next start with Compile shaders on All makes it again
constexpr uint64_t kStamp = 0x6b69726279000001ull;

inline uint64_t bake_mix(uint64_t h, uint64_t v) {   // (draw_key.h mix's arithmetic)
    h ^= v + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2);
    return h * 0xff51afd7ed558ccdull;
}
/// The key of what a graphics pipeline bakes in, from the words of its key (draw_key.h KeyInputs, or any struct with those
/// fields): pipeline_key's, with the vertex input as vertex_class has it. pipeline_key mixes every input the program reads and
/// every stream's divisor, so two draws of one pipeline can have two keys: an input past the count or of no stream reads zeros
/// whatever its word says, and an unused stream's divisor is in no pipeline. The guesses are built once each by it, and listed
/// by it in the predicted keys, which play looks its new pipelines up by (vk_draw.cpp: "predicted pipelines met in play")
template <class K> uint64_t baked_key(const K& k) {
    if (k.n < 0 || k.n > 8) return 0;
    uint64_t h = bake_mix(bake_mix(bake_mix(kStamp, k.prog), k.variant), (uint64_t)k.topo_class << 8 | (uint64_t)k.samples);
    if (k.vertex_input) {
        uint32_t streams = 0;
        for (uint32_t i = 0; i < 16; i++) {
            if (!(k.loads >> i & 1)) continue;
            const uint32_t a = (uint32_t)k.vattr[i], fmt = a & 0xFF, offset = (a >> 8) & 0x3FFF, stream = a >> 27;
            if ((int)i >= k.nvattr || fmt == 0 || stream >= 15) {
                h = bake_mix(h, (uint64_t)i << 40 | kZeros);
            } else {
                h = bake_mix(h, (uint64_t)i << 40 | (uint64_t)stream << 24 | (uint64_t)offset << 8 | fmt);
                streams |= 1u << stream;
            }
        }
        for (uint32_t b = 0; b < 15; b++)
            if (streams >> b & 1) {
                const uint64_t d = (uint64_t)k.divisor[b];
                h = bake_mix(h, (uint64_t)b << 40 | (d > 1 ? d : d ? 1 : 0));
            }
    }
    for (int i = 0; i < k.n; i++) {
        h = bake_mix(h, (uint64_t)k.color_format[i]);
        if (!k.eds3_blend) h = bake_mix(h, (k.blend_en >> i & 1) ? (uint64_t)k.blend[i] : 0);
    }
    h = bake_mix(h, (uint64_t)k.depth_format);
    if (!k.eds3_blend) h = bake_mix(h, (uint64_t)k.write_masks << 8 | (uint64_t)k.blend_en);
    if (!k.eds3_polygon) h = bake_mix(h, (uint64_t)k.poly_mode);
    if (!k.eds3_clamp) h = bake_mix(h, (uint64_t)k.depth_clamp);
    if (!k.eds3_a2c) h = bake_mix(h, (uint64_t)k.a2c);
    return h;
}

/// The 24-bit depth formats and their 32-bit float twins (VK_FORMAT_D24_UNORM_S8_UINT, X8_D24_UNORM_PACK32)
constexpr uint32_t kDepth24[2] = {129, 125}, kDepth32[2] = {130, 126};

/// The guesses. device_depth: the depth format this device draws a target of that format as (image_format_of)
template <class DeviceDepth>
std::vector<Guess> guess(const std::vector<Note>& notes, const std::vector<Face>& faces, DeviceDepth device_depth, Counts* out) {
    Counts c;
    struct PairHash {
        size_t operator()(const std::pair<uint64_t, uint64_t>& p) const { return (size_t)(p.first * 1099511628211ull ^ p.second); }
    };
    std::unordered_map<std::pair<uint64_t, uint64_t>, size_t, PairHash> face_of;
    for (size_t i = 0; i < faces.size(); i++) face_of[{faces[i].prog, faces[i].variant}] = i;
    Classes vt, ot;
    std::unordered_map<uint64_t, Group> vh, vsig, fh, fsig;
    std::vector<std::vector<std::pair<size_t, size_t>>> own_v(faces.size()), own_o(faces.size());   // (class, its note)
    std::vector<bool> noted(faces.size());
    const auto has = [](const std::vector<std::pair<size_t, size_t>>& own, size_t cls) {
        for (const auto& [k, note] : own)
            if (k == cls) return true;
        return false;
    };
    for (size_t i = 0; i < notes.size(); i++) {
        const Note& n = notes[i];
        const auto it = face_of.find({n.prog, n.variant});
        if (it == face_of.end()) continue;
        const size_t fi = it->second;
        const Face& f = faces[fi];
        const size_t v = vt.add(vertex_class(n, f.vmask, f.mesh), i), o = ot.add(output_class(n, device_depth), i);
        vh[f.vs].add(v, fi), vsig[f.vmask].add(v, fi), fh[f.fs].add(o, fi), fsig[f.fmask].add(o, fi);
        if (!has(own_v[fi], v)) own_v[fi].push_back({v, i});
        if (!has(own_o[fi], o)) own_o[fi].push_back({o, i});
        noted[fi] = true;
        c.notes_unfit += !types_fit(f.vmask, f.vints, f.vsign, n.vtypes, 16) || !types_fit(f.fmask, f.fints, f.fsign, n.ctypes, 8);
    }
    // (a class of a 32-bit twin depth whose 24-bit class is noted too, on a device that has 24-bit depth: the other GPU's)
    std::vector<bool> other_gpu(ot.of.size());
    for (size_t k = 0; k < ot.of.size(); k++)
        for (int t = 0; t < 2; t++)
            if (ot.of[k]->back() == kDepth32[t] && device_depth(kDepth24[t]) == kDepth24[t]) {
                Class twin = *ot.of[k];
                twin.back() = kDepth24[t];
                if (ot.id.count(twin)) other_gpu[k] = true, c.twins++;
            }
    const auto find = [](const std::unordered_map<uint64_t, Group>& m, uint64_t k) -> const Group* {
        const auto it = m.find(k);
        return it == m.end() ? nullptr : &it->second;
    };
    // (each class that fits with its share: all of an exact module's, else the signature's most common that fits)
    using Weighed = std::vector<std::pair<size_t, double>>;
    const auto side = [](const Group* exact, const Group* sig, const auto& fits) {
        Weighed w;
        if (exact && !exact->order.empty()) {
            for (size_t k : exact->order)
                if (fits(k)) w.push_back({k, (double)exact->by.at(k).size() / (double)exact->variants.size()});
            return w;
        }
        if (!sig) return w;
        size_t best = 0, most = 0;
        for (size_t k : sig->order)
            if (sig->by.at(k).size() > most && fits(k)) most = sig->by.at(k).size(), best = k;
        if (most) w.push_back({best, (double)most / (double)sig->variants.size()});
        return w;
    };
    std::vector<Guess> guesses;
    for (size_t fi = 0; fi < faces.size(); fi++) {
        if (noted[fi]) continue;
        const Face& f = faces[fi];
        const auto vfit = [&](size_t k) { return types_fit(f.vmask, f.vints, f.vsign, notes[vt.donor[k]].vtypes, 16); };
        const auto ofit = [&](size_t k) { return !other_gpu[k] && types_fit(f.fmask, f.fints, f.fsign, notes[ot.donor[k]].ctypes, 8); };
        const Weighed vc = side(find(vh, f.vs), find(vsig, f.vmask), vfit), oc = side(find(fh, f.fs), find(fsig, f.fmask), ofit);
        bool any = false;
        for (const auto& [v, wv] : vc)
            for (const auto& [o, wo] : oc) {
                c.candidates++;
                if (wv * wo < kMinScore) continue;
                guesses.push_back({fi, vt.donor[v], ot.donor[o], ot.of[o]->back()});
                c.kept++, any = true;
            }
        c.variants += any;
    }
    // (the noted variants: the target sets that variants with their own targets were also drawn into)
    std::unordered_map<size_t, size_t> n1;
    std::unordered_map<uint64_t, size_t> n2;
    for (size_t fi = 0; fi < faces.size(); fi++)
        for (const auto& [a, na] : own_o[fi]) {
            if (other_gpu[a]) continue;
            n1[a]++;
            for (const auto& [b, nb] : own_o[fi])
                if (b != a && !other_gpu[b]) n2[(uint64_t)a << 32 | b]++;
        }
    std::unordered_map<size_t, std::vector<size_t>> rules;
    for (const auto& [ab, n] : n2)
        if (n >= kRuleSupport && (double)n >= kRuleConf * (double)n1[(size_t)(ab >> 32)])
            rules[(size_t)(ab >> 32)].push_back((size_t)(ab & 0xFFFFFFFFu)), c.rules++;
    for (auto& [a, bs] : rules) std::sort(bs.begin(), bs.end());   // (the same guesses in the same order every run)
    for (size_t fi = 0; fi < faces.size(); fi++) {
        if (!noted[fi]) continue;
        const Face& f = faces[fi];
        std::vector<size_t> want;
        for (const auto& [a, na] : own_o[fi]) {
            if (other_gpu[a]) continue;
            const auto r = rules.find(a);
            if (r == rules.end()) continue;
            for (size_t b : r->second)
                if (!has(own_o[fi], b) && std::find(want.begin(), want.end(), b) == want.end() &&
                    types_fit(f.fmask, f.fints, f.fsign, notes[ot.donor[b]].ctypes, 8))
                    want.push_back(b);
        }
        if (want.empty()) continue;
        c.known_variants++;
        for (const auto& [v, vnote] : own_v[fi])
            for (size_t b : want) guesses.push_back({fi, vnote, ot.donor[b], ot.of[b]->back()}), c.known++;
    }
    if (out) *out = c;
    return guesses;
}

} // namespace kirby_guess
