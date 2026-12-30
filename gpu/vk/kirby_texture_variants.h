// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// Included by vk_shader.cpp after Forced. The direct texture handles of the graphics stages
// in driver_bank_word's c2. These tokens are used only during preparation, with nothing bound.
inline uint32_t kirby_texture_token(int stage, uint32_t offset) {
    if ((stage != 0 && stage != 1) || offset < 0x20 || offset >= 0x120 || (offset & 7)) return 0;
    return 0x4000u + (uint32_t(stage) << 12) + offset;
}

// StateRec2 omits both lists when more than 32 texture questions were asked. Some of Kirby's
// records then differ from the plain variant by one run of up to four integer textures.
// Try those runs on this program's descriptors only. The resulting translation must also match
// the recorded variant before it can enter the program cache.
inline bool kirby_integer_textures(const Program& p, uint64_t wanted, Forced& f) {
    if (!wanted || p.stages.size() != 2 || p.questions.size() <= 32 || p.answers.empty() ||
        p.answers.size() > 24 || answers_hash(p) == wanted) return false;

    const auto direct = [&](const Program::Answer& a) -> uint32_t {
        if (a.image || (a.type & 0x80) || a.stage >= p.stages.size()) return 0;
        const Stage& stage = p.stages[a.stage];
        const auto& list = stage.info.texture_descriptors;
        if (a.desc >= list.size()) return 0;
        const auto& d = list[a.desc];
        if (d.count != 1 || !d.type_fixed || d.cbuf_index != 2 || d.has_secondary ||
            d.is_depth || d.handle_is_pointer_word || d.shift_single_word || d.handle_program != ~0u) return 0;
        return kirby_texture_token(stage.nvn_stage, d.cbuf_offset);
    };
    for (size_t first = 0; first < p.answers.size(); ++first) {
        const uint32_t token = direct(p.answers[first]);
        if (!token) continue;
        auto typed = p.answers;
        for (size_t end = first; end < typed.size() && end < first + 4; ++end) {
            if (direct(typed[end]) != token + 8 * (end - first)) break;
            typed[end].type |= 0x80;
            if (answers_hash_of(typed) != wanted) continue;
            for (size_t i = first; i <= end; ++i) {
                const uint32_t handle = direct(p.answers[i]);
                f.want[{handle, 0}] = p.answers[i].type;
                f.want[{handle, 1}] = 1;
            }
            return true;
        }
    }
    return false;
}
