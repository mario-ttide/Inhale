"""The game folder a build may write to: not a folder Inhale itself is in (#45, #36).

Inhale's Windows zip holds the launcher Inhale.exe beside python\\ and nx2\\, and a build writes the game's inhale.exe
into its game folder. Windows names ignore case, so a game built into the folder Inhale was unzipped into replaces the
launcher: RecompLauncher's "Inhale.exe --play {install}/Inhale" (packaging/recomplauncher.json) then starts the game,
which reads --play as a file and stops with "cannot open --play", and the Builder is gone. Such a folder is known by
nx2/make_game.py in it, whatever its case: the running Inhale's own, another unzipped copy, a checkout. The folder
RecompLauncher and Quiver build into, {install}/Inhale, is inside Inhale's folder and is not it.
"""
import os


def check_not_builder_folder(out, fail):
    """Calls fail (make_game's: @@error, then exit) with what to do when the game folder out is a folder Inhale is in"""
    if os.path.isfile(os.path.join(out, "nx2", "make_game.py")):
        example = r"C:\Games\Inhale" if os.name == "nt" else "~/Games/Inhale"
        fail("The game folder %s is the folder Inhale itself is in (the one with Inhale.exe, python and nx2): the game's "
             "inhale.exe would replace Inhale.exe there. Choose another game folder, for example %s, and build again."
             % (out, example))
