"""Game-free test: gpu/vk/kirby_native.cpp lets go of its images only once the GPU is past them
(docs/design.md#2026-12-15-the-window-texture-at-the-outputs-size-and-native-hdr).

The output-sized window image is made again when the output's size, HDR's Native or the 3D mode changes. drop() gave
the old one to destroy_image_later, which destroys at once on the reaper's thread: the frame's draws into it and the
present that showed it were still on the GPU, and turning Native HDR on lost the device at the next draw (as did the 3D
mode switched on). Now every image and view kirby_native.cpp lets go goes on a list freed once the GPU's timeline is
past vk_retirement_value at the letting go and 4 frames have gone by, and the list is looked at each present.

This checks the source's text:
- destroy_image_later appears once, inside retire's later([...]) lambda, and nowhere else;
- free_dead keeps an entry until both the frames and the timeline have passed, and never frees at a value of 0;
- drop (both), the HDR scene's copy and its storage view go through retire;
- note_present calls free_dead.

    python -I -B tests/test_kirby_native_retire.py
"""
import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))   # (python -I leaves the check's own folder off the path)
from srccut import block   # noqa: E402

ROOT = Path(__file__).resolve().parent.parent


def main():
    src = (ROOT / "gpu/vk/kirby_native.cpp").read_text(encoding="utf-8")
    code = re.sub(r"//[^\n]*", "", src)   # (comments say the name too)
    assert code.count("destroy_image_later(") == 1, "kirby_native.cpp: destroy_image_later outside retire frees an image in use"
    retire = block(src, "void retire(VkImage image, VmaAllocation alloc, std::vector<VkImageView> views) {")
    assert re.search(r"later\(\[[^\]]*\]\s*\{\s*destroy_image_later\(", retire), "retire must defer destroy_image_later"
    later = block(src, "void later(std::function<void()> f) {")
    assert "vk_retirement_value()" in later and "texture_frame_no()" in later, "later must note the frame and the timeline value"
    free = block(src, "void free_dead() {")
    assert "vk_timeline_completed()" in free, "free_dead must ask the GPU's timeline"
    assert re.search(r"now - dead\[i\]\.frame > 4 && dead\[i\]\.value && done >= dead\[i\]\.value", free), \
        "free_dead must wait for 4 frames and the timeline, and never free at a value of 0"
    drop_entry = block(src, "void drop(Entry& e) {")
    drop_depth = block(src, "void drop(Depth& d) {")
    for name, body in (("drop(Entry)", drop_entry), ("drop(Depth)", drop_depth)):
        assert "retire(" in body and "vkDestroyImageView" not in body, name + " must retire, not destroy"
    tonemap = block(src, "bool scene_before_tonemap(VkCommandBuffer cmd, uint64_t program, Texture* t) {")
    assert "retire(hs.before, hs.alloc, {hs.before_view});" in tonemap
    upgrade = block(src, "bool scene_upgrade(VkCommandBuffer cmd, Texture* t) {")
    assert "retire(VK_NULL_HANDLE, nullptr, {hs.scene_storage});" in upgrade
    present = block(src, "void note_present(VkCommandBuffer cmd, Texture* tex, const int crop[4]) {")
    assert "free_dead();" in present, "note_present must free what the GPU is past"
    print("test_kirby_native_retire: ok")


if __name__ == "__main__":
    main()
