"""Predict extra Kirby draw states from a local shader seed and recorded HKSTATE2 lists.

Run python -I scripts/kirby_pipeline_candidates.py --help. See docs/dev/reference/pipeline-states.md.
"""
import argparse
import struct
import sys
from collections import Counter, defaultdict
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import pipeline_states as states


def u32(data, at):
    return struct.unpack_from("<I", data, at)[0]


def stage_key(data):
    """vk_shader.cpp code_key. The key stored in HKSEED01 is the builder's, not this one."""
    h = 0xcbf29ce484222325
    for b in data:
        h = ((h ^ b) * 0x100000001b3) & 0xffffffffffffffff
    return h


def read_seed(path):
    """Map only the seed's own vertex/fragment pairs to their component masks, in seed order."""
    with open(path, "rb") as seed:
        def take(n):
            data = seed.read(n)
            if len(data) != n:
                raise SystemExit(f"{path}: truncated shader seed")
            return data

        magic, programs, stages = struct.unpack("<8sII", take(16))
        if magic != b"HKSEED01":
            raise SystemExit(f"{path}: expected HKSEED01")
        table = []
        for _ in range(stages):
            _, kind, control_size, code_size = struct.unpack("<QIII", take(20))
            if max(control_size, code_size) > 16 << 20:
                raise SystemExit(f"{path}: invalid shader stage size")
            data = take(control_size + code_size)
            table.append(None)
            if kind not in (0, 1) or control_size < 0xd8:
                continue
            # As control_end and seed_open in vk_shader.cpp. Skip a stage the renderer cannot use.
            end = u32(data, 0x44)
            if (u32(data, 0) != 0x98761234 or not 0 < u32(data, 0x38) <= end <= code_size
                    or u32(data, 0x40) > end or struct.unpack_from("<H", data, 0x56)[0] != kind or end < 80):
                continue
            # The control record and code can each be padded independently.
            key = stage_key(data[:0xd8] + data[control_size:control_size + end])
            # ProgramHeader: the first 16 generic inputs, or the eight colour outputs, four bits each.
            if kind == 0:
                mask = struct.unpack_from("<Q", data, control_size + 24)[0]
            else:
                mask = u32(data, control_size + 72)
            table[-1] = (kind, key, mask)

        pairs = {}
        for _ in range(programs):
            count = u32(take(4), 0)
            if count > stages:
                raise SystemExit(f"{path}: invalid stage count")
            ids = struct.unpack(f"<{count}I", take(4 * count))
            if any(i >= stages for i in ids):
                raise SystemExit(f"{path}: stage index out of range")
            if count != 2:
                continue
            a, b = (table[i] for i in ids)
            if a and b and a[0] != b[0]:
                v, f = (a, b) if a[0] == 0 else (b, a)
                pairs[struct.pack("<QQ", v[1], f[1])] = (v[2], f[2])
        if seed.read(1):
            raise SystemExit(f"{path}: trailing bytes in shader seed")
        return pairs


# Kirby's five-target pass writes an unsigned value to the fifth attachment. Its translation
# needs that target's type before vk_predict.cpp can find a layout for the translated program.
GBUFFER = 0x17ff7
R8UI = 3  # gpu/render/nvn_api.h


def input_slots(inputs):
    return tuple(i for i in range(16) if inputs >> (4 * i) & 15)


def layouts_of(programs, records):
    """A portable layout proxy for ranking and measurement. Vulkan can merge or split these further."""
    for r in records:
        pair = r[:16]
        if states.kind(r) or any(r[16:32]) or u32(r, 40) or pair not in programs:
            continue
        inputs, outputs = programs[pair]
        if not inputs or outputs not in (GBUFFER, 0x7fff, 0xf, 0):
            continue
        if outputs == GBUFFER and (u32(r, 48) != 5 or not u32(r, 80) or u32(r, 112) != R8UI):
            continue
        count = u32(r, 256)
        if count > 16 or u32(r, 48) > 8 or u32(r, 408) > 24 or u32(r, 412) > 32:
            continue
        slots = input_slots(inputs)
        attrs = tuple((u32(r, 192 + i * 4), i < count) for i in slots)
        # Topology, samples, depth and colour targets, used attributes and stream divisors.
        layout = (r[44:128], attrs, r[324:388])
        yield pair, inputs, outputs, slots, layout, r


def candidates(programs, records, layouts):
    """Rank complete observed draw states. Never cross product vertex and fragment stages."""
    by_vertex = defaultdict(Counter)
    by_mask = defaultdict(Counter)
    by_slots = defaultdict(Counter)
    templates, variants, known = {}, {}, set()
    for pair, inputs, outputs, slots, layout, r in layouts_of(programs, records):
        key = (outputs, slots, layout)
        templates.setdefault(key, r)
        known.add((pair, layout))
        by_vertex[pair[:8], outputs][key] += 1
        by_mask[inputs, outputs][key] += 1
        by_slots[slots, outputs][key] += 1
        # A nonzero variant without its answers cannot teach the compiler a new variant.
        count = u32(r, 408)
        if count:
            answers = struct.unpack_from(f"<{count}I", r, 416)
            if states.answers_hash(answers) == struct.unpack_from("<Q", r, 32)[0]:
                variants.setdefault(pair, r)

    extra = []
    smaller = max(1, layouts // 2)
    for pair, (inputs, outputs) in programs.items():
        choices = by_vertex.get((pair[:8], outputs), Counter())
        # Spend most of the budget on the five-target pass. Other passes require the exact vertex stage.
        ranked = choices.most_common(layouts if outputs == GBUFFER else smaller)
        if outputs == GBUFFER:
            same = by_mask.get((inputs, outputs))
            slots = input_slots(inputs)
            pool = same or by_slots.get((slots, outputs), Counter())
            for key, n in pool.most_common(smaller if choices else layouts):
                if same or n >= 2:
                    ranked.append((key, n))
        for key, _ in ranked:
            layout = key[2]
            if (pair, layout) in known:
                continue
            known.add((pair, layout))
            # StateRec2's draw state is [40,408). Keep texture answers only from this exact pair.
            # Otherwise request the renderer's plain variant (variant, answers and questions all zero).
            r = variants.get(pair) or pair + bytes(states.SIZE2 - 16)
            extra.append(r[:40] + templates[key][40:408] + r[408:])
    return extra


def report_holdout(programs, records, extra, holdout):
    """Count each unseen layout once, even if the recording saw several texture variants."""
    unseen = defaultdict(set)
    for pair, _, _, _, layout, r in layouts_of(programs, holdout):
        unseen[pair, layout].add(r)
    for pair, _, _, _, layout, _ in layouts_of(programs, records):
        unseen.pop((pair, layout), None)
    matched = variants = identical = 0
    # candidates() emits at most one record per (pair, layout).
    for pair, _, _, _, layout, r in layouts_of(programs, extra):
        actual = unseen.get((pair, layout))
        if actual:
            matched += 1
            variants += any(r[32:40] == row[32:40] for row in actual)
            identical += r in actual
    print(f"Holdout: {matched} of {len(unseen)} unseen eligible layouts matched "
          f"({variants} with the same texture variant, {identical} byte-identical)")


def read_list(path):
    records = states.read_sent(path)
    if len(records[0]) != states.SIZE2:
        raise SystemExit(f"{path}: expected a version 2 state list")
    return records


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--seed", required=True, help="local inhale_shaders.bin")
    parser.add_argument("lists", nargs="+", help="recorded version 2 state lists, shipped list first")
    parser.add_argument("--layouts", type=int, default=6, choices=range(1, 13),
                        help="number of top layouts per group to consider (default 6)")
    parser.add_argument("--holdout", help="measure layout matches on a separate list excluded from prediction")
    parser.add_argument("--out", type=Path, help="new .bin with input records and candidates (default: report only)")
    args = parser.parse_args()
    if args.out and (args.out.suffix != ".bin" or args.out.exists()):
        parser.error("--out must be a new .bin file")
    records = states.unique(read_list(p) for p in args.lists)
    holdout = read_list(args.holdout) if args.holdout else []
    programs = read_seed(args.seed)
    extra = candidates(programs, records, args.layouts)
    print(f"{len(programs)} shader pairs, {len(records)} recorded states, {len(extra)} candidates")
    if holdout:
        report_holdout(programs, records, extra, holdout)
    if args.out:
        with args.out.open("xb") as f:
            f.write(states.pack(records + extra))


if __name__ == "__main__":
    try:
        main()
    except OSError as exc:
        sys.exit(str(exc))
