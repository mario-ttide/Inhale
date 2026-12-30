"""Synthetic Kirby pipeline candidates. Run with python -I -B tests/test_kirby_pipeline_candidates.py."""
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

SCRIPTS = Path(__file__).resolve().parents[1] / "scripts"
sys.path.insert(0, str(SCRIPTS))
import kirby_pipeline_candidates as tool
import pipeline_states as states


def pair(v, f):
    return struct.pack("<QQ", v, f)


def draw(p, attribute=34, answer=0):
    r = bytearray(states.SIZE2)
    r[:16] = p
    struct.pack_into("<6I", r, 40, 0, 3, 5, 1, 1, 53)
    for at in (64, 96):
        struct.pack_into("<5I", r, at, 41, 56, 37, 63, 3)
    struct.pack_into("<I", r, 192, attribute)
    struct.pack_into("<I", r, 256, 1)
    if answer:
        struct.pack_into("<Q", r, 32, states.answers_hash([answer]))
        struct.pack_into("<III", r, 408, 1, 1, answer)
        r[512] = 1
    return bytes(r)


def layouts():
    a, b, c = pair(1, 2), pair(1, 3), pair(4, 5)
    sig = (7, 0x17ff7)
    programs = {a: sig, b: sig, c: (0x77, sig[1])}
    recorded = draw(a, answer=123)
    made = tool.candidates(programs, [recorded], 1)
    assert made == [draw(b)], "missing the unrecorded five-target program, or copied another pair's texture answers"
    # A complete observation for this pair must keep its own answers on another layout.
    known = draw(b, 41, 456)
    assert tool.candidates(programs, [recorded, known], 1) == [draw(b, answer=456)]
    assert not tool.candidates(programs, [recorded, draw(b)], 1)
    # An unverifiable answer list must fall back to the plain program.
    invalid = bytearray(known)
    invalid[416] ^= 1
    assert tool.candidates(programs, [recorded, bytes(invalid)], 1) == [draw(b)]
    # No mesh, geometry, wrong integer target or incompatible fragment can teach a layout.
    for offset, value in ((40, 1), (16, 1), (24, 1), (48, 4), (112, 5), (256, 17)):
        bad = bytearray(recorded)
        struct.pack_into("<I", bad, offset, value)
        assert not tool.candidates(programs, [bytes(bad)], 1)
    assert not tool.candidates({a: sig, b: (7, 15)}, [recorded], 1)
    assert not tool.candidates({b: sig}, [recorded], 1)
    assert not tool.candidates(programs, [states.compute_record(43)], 1)


def ranking():
    a, b, c, d = (pair(i, 2) for i in range(1, 5))
    full = (7, 0x17ff7)
    # Same input components or, for the last pair, only the same occupied slots.
    programs = {a: full, b: full, c: full, d: (3, full[1])}
    rows = [draw(a), draw(b, 41), draw(c, 41)]
    assert draw(d, 41) in tool.candidates(programs, rows, 1)
    assert draw(d) not in tool.candidates(programs, rows, 1)
    assert not tool.candidates({a: full, d: programs[d]}, [draw(a)], 1)
    # An unobserved, less common pass needs the very same vertex stage.
    other = pair(1, 3)
    assert tool.candidates({a: (7, 15), b: (7, 15), other: (7, 15)}, [draw(a)], 1) == [draw(other)]


def seed_data(padding=0):
    # The seed's stored key is deliberately unrelated to the renderer's code key.
    seed = bytearray(struct.pack("<8sII", b"HKSEED01", 3, 3))
    keys = []
    for i, kind in enumerate((0, 1, 1)):
        control = bytearray(0xd8)
        struct.pack_into("<I", control, 0, 0x98761234)
        struct.pack_into("<I", control, 0x38, 80)
        struct.pack_into("<I", control, 0x44, 80)
        struct.pack_into("<H", control, 0x56, kind)
        body = bytearray(80)
        body[0] = i
        struct.pack_into("<Q", body, 24, 7)
        struct.pack_into("<I", body, 72, 0x17ff7)
        keys.append(tool.stage_key(control + body))
        # The renderer hashes exactly kControlSize bytes and stops at control_end in the code.
        seed.extend(struct.pack("<QIII", i, kind, len(control) + padding, len(body) + padding))
        seed.extend(control + bytes(padding) + body + bytes(padding))
    # Both orders, then a program with more than two stages.
    for ids in ((0, 1), (2, 0), (0, 1, 2)):
        seed.extend(struct.pack("<I", len(ids)) + struct.pack(f"<{len(ids)}I", *ids))
    return seed, pair(keys[0], keys[1]), pair(keys[0], keys[2])


def command_line(root):
    seed, actual, novel = seed_data()
    (root / "seed").write_bytes(seed_data(padding=8)[0])
    assert tool.read_seed(root / "seed") == {actual: (7, 0x17ff7), novel: (7, 0x17ff7)}
    (root / "seed").write_bytes(seed)
    train = [draw(actual), states.compute_record(11)]
    (root / "train").write_bytes(states.pack(train))
    (root / "later").write_bytes(states.pack([draw(actual), draw(novel), draw(novel, 41)]))
    cmd = [sys.executable, "-I", "-B", str(SCRIPTS / "kirby_pipeline_candidates.py"),
           "--seed", "seed", "train", "--out", "extended.bin"]

    def run(*extra):
        return subprocess.run(cmd + list(extra), cwd=root, capture_output=True, text=True)

    dry = subprocess.run(cmd[:-2], cwd=root, capture_output=True, text=True)
    assert dry.returncode == 0 and "candidates" in dry.stdout and not (root / "extended.bin").exists(), dry
    result = run("--holdout", "later")
    assert result.returncode == 0, result.stderr
    assert "1 of 2 unseen eligible layouts matched" in result.stdout, result.stdout
    assert "1 with the same texture variant, 1 byte-identical" in result.stdout, result.stdout
    output = root / "extended.bin"
    assert states.read_sent(str(output)) == train + [draw(novel)]
    assert run().returncode != 0 and output.read_bytes() == states.pack(train + [draw(novel)])
    assert (root / "train").read_bytes() == states.pack(train)
    output.unlink()
    (root / "later").write_bytes(states.pack([draw(novel, answer=5)]))
    result = run("--holdout", "later")
    assert result.returncode == 0 and states.read_sent(str(output)) == train + [draw(novel)]
    assert "1 of 1 unseen eligible layouts matched" in result.stdout, result.stdout
    assert "0 with the same texture variant, 0 byte-identical" in result.stdout, result.stdout
    output.unlink()
    for broken in (bytes(16), seed[:-1], seed + b"x", seed[:-4] + struct.pack("<I", 3)):
        (root / "seed").write_bytes(broken)
        result = run()
        assert result.returncode != 0 and "Traceback" not in result.stderr and not output.exists(), result
    (root / "seed").write_bytes(seed)
    (root / "train").write_bytes(states.MAGIC + struct.pack("<I", states.SIZE) + bytes(states.SIZE))
    result = run()
    assert result.returncode and "version 2" in result.stderr and not output.exists(), result


if __name__ == "__main__":
    layouts()
    ranking()
    with tempfile.TemporaryDirectory() as tmp:
        command_line(Path(tmp))
    print("Kirby pipeline candidates: ok")
