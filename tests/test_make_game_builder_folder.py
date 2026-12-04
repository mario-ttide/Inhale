"""Game-free: a game folder that is Inhale's own folder (the one with Inhale.exe, python and nx2) is refused before anything
is written there (#45, #36). Windows names ignore case, so the game's inhale.exe would replace the launcher Inhale.exe,
and RecompLauncher's "Inhale.exe --play {install}/Inhale" would then start the game, which says "cannot open --play".
The folder Quiver and RecompLauncher build into, {install}/Inhale, is inside Inhale's folder and is not it: it builds.

Run with: python -I tests/test_make_game_builder_folder.py
"""
import contextlib
import importlib.util
import io
import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest import mock

SOURCE = Path(__file__).resolve().parents[1] / "nx2" / "make_game.py"
spec = importlib.util.spec_from_file_location("make_game_builder_folder_under_test", SOURCE)
make_game = importlib.util.module_from_spec(spec)
spec.loader.exec_module(make_game)


class WentOn(Exception):
    """main() got past the game folder's checks to the work folder's lock: the build would go on there"""


def fake_builder(d):
    """A folder laid out as the Windows zip unpacks: nx2/make_game.py and the launcher Inhale.exe at its top"""
    os.makedirs(os.path.join(d, "nx2"))
    for name in (os.path.join("nx2", "make_game.py"), "Inhale.exe"):
        with open(os.path.join(d, name), "wb") as f:
            f.write(b"builder's own " + name.encode())


def snapshot(d):
    return {os.path.relpath(os.path.join(r, n), d): Path(r, n).read_bytes() for r, _, names in os.walk(d) for n in names}


class BuilderFolder(unittest.TestCase):
    def run_main(self, args):
        printed = io.StringIO()
        with contextlib.redirect_stdout(printed), mock.patch.object(sys, "argv", ["make_game.py"] + args), \
                mock.patch.object(make_game, "lock_work", side_effect=WentOn), \
                mock.patch.object(make_game, "no_throttle", lambda: None):
            try:
                make_game.main()
            except WentOn:
                return None, printed.getvalue()
            except SystemExit as stop:
                return stop.code, printed.getvalue()
        self.fail("main() returned without reaching the work folder's lock")

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.root = os.path.join(self.tmp.name, "Inhale unzipped")
        fake_builder(self.root)
        self.nup = os.path.join(self.tmp.name, "game.nsp")
        with open(self.nup, "wb") as f:
            f.write(b"not a game")
        self.work = os.path.join(self.tmp.name, "work")

    def refused(self, args):
        before = snapshot(self.root)
        code, text = self.run_main(args + ["--work", self.work])
        if code is None:
            self.fail("the build went on into Inhale's own folder %s:\n%s" % (self.root, text))
        self.assertEqual(code, 1, text)
        self.assertIn("@@error The game folder %s is the folder Inhale itself is in" % self.root, text)
        self.assertIn("Choose another game folder", text)
        self.assertEqual(snapshot(self.root), before)

    def test_the_builders_own_folder_is_refused(self):
        self.refused(["--nup", self.nup, "--out", self.root])

    def test_an_update_of_the_builders_own_folder_is_refused(self):
        self.refused(["--update", self.root])

    def test_the_folder_inside_it_quiver_builds_into_goes_on(self):
        code, text = self.run_main(["--nup", self.nup, "--out", os.path.join(self.root, "Inhale"), "--work", self.work])
        self.assertIsNone(code, text)

    def test_another_folder_goes_on(self):
        code, text = self.run_main(["--nup", self.nup, "--out", os.path.join(self.tmp.name, "Games", "Inhale"),
                                    "--work", self.work])
        self.assertIsNone(code, text)


if __name__ == "__main__":
    unittest.main()
