// (inhale) The pipeline guesser's guesses as pipeline notes (kirby_guesser.h says what it guesses and why): vk_predict.cpp
// predict_pipelines calls it with the kept program variants it read, and vk_draw.cpp predict_run builds what it returns
#include <cstring>
#include <memory>
#include <vector>

#include "kirby_guesser.h"
#include "vk_draw.h"
#include "vk_shader.h"
#include "vk_texture.h"

namespace mkwvk {

std::vector<std::unique_ptr<PipeNote>> kirby_guess_pipelines(const std::vector<std::unique_ptr<PipeNote>>& notes,
                                                             const std::vector<kirby_guess::Face>& faces, size_t* programs,
                                                             PredictCounts* left_out) {
    std::vector<kirby_guess::Note> in(notes.size());
    for (size_t i = 0; i < notes.size(); i++) {
        const PipeNote& n = *notes[i];
        kirby_guess::Note& g = in[i];
        g.prog = n.prog, g.variant = n.variant;
        g.topo = n.topo, g.samples = n.samples, g.n = n.n, g.depth = n.depth_format, g.has_depth = n.has_depth;
        std::memcpy(g.cf, n.color_format, sizeof g.cf);
        std::memcpy(g.vattr, n.s.vattr, sizeof g.vattr);
        g.nvattr = n.s.nvattr;
        for (int k = 0; k < 16; k++) {
            g.div[k] = n.s.vstream[k].divisor;
            g.vtypes[k] = (uint8_t)attribute_type_of(n.s.vattr[k]);
        }
        note_color_types(n, g.ctypes);
    }
    // (the format this device makes a depth target of that format: a GPU without 24-bit depth draws its 32-bit float twin)
    const auto device_depth = [](uint32_t f) { return (uint32_t)image_format_of((VkFormat)f, false); };
    kirby_guess::Counts c;
    const std::vector<kirby_guess::Guess> guesses = kirby_guess::guess(in, faces, device_depth, &c);
    std::vector<std::unique_ptr<PipeNote>> out;
    out.reserve(guesses.size());
    for (const kirby_guess::Guess& g : guesses) {
        const PipeNote& V = *notes[g.vdonor];
        auto n = std::make_unique<PipeNote>(*notes[g.odonor]);
        std::memcpy(n->s.vattr, V.s.vattr, sizeof n->s.vattr);
        n->s.nvattr = V.s.nvattr;
        std::memcpy(n->s.vstream, V.s.vstream, sizeof n->s.vstream);
        n->topo = V.topo;
        if (n->has_depth) n->depth_format = g.depth;
        n->prog = faces[g.face].prog, n->variant = faces[g.face].variant;
        n->key = 0;
        out.push_back(std::move(n));
    }
    *programs = c.variants + c.known_variants;
    if (left_out) *left_out = PredictCounts{}, left_out->notes_unfit = c.notes_unfit;
    logf("vk: pipeline guesser: %zu pipelines for %zu program variants no note names (%zu of %zu layout and target pairs "
         "scored %.2f or more), %zu new target sets for %zu noted variants (%zu rules); %zu target sets left out as another "
         "GPU's depth", c.kept, c.variants, c.kept, c.candidates, kirby_guess::kMinScore, c.known, c.known_variants, c.rules,
         c.twins);
    return out;
}

} // namespace mkwvk
