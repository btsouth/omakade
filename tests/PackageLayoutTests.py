#!/usr/bin/env python3
"""Installs the build into a scratch prefix and checks what the package ships."""

import json
import re
import shutil
import subprocess
import sys
import tempfile
import tomllib
import unittest
from pathlib import Path

CMAKE, BUILD, VERSION, LIBDIR, DATADIR, BINDIR, SOURCE, NM, HARNESS_OBJECTS = sys.argv[1:10]
OBJDUMP = sys.argv[10] if len(sys.argv) > 10 and sys.argv[10] else (shutil.which("objdump") or "")
del sys.argv[1:]

LINK = re.compile(r"\]\(<?([^)\s>]+)>?(?:\s+\"[^\"]*\")?\)|<img\s[^>]*src=\"([^\"]+)\"|^\[[^\]]+\]:\s*(\S+)",
                  re.MULTILINE)


def without_code_blocks(path: Path) -> str:
    return re.sub(r"^\s*```.*?^\s*```", "", path.read_text(), flags=re.MULTILINE | re.DOTALL)


def markdown_text(path: Path) -> str:
    """The page without code, where link-like text is not a link."""
    return re.sub(r"`[^`\n]*`", "", without_code_blocks(path))


def anchors(path: Path) -> set[str]:
    """Heading anchors as GitHub makes them, plus explicit ids."""
    found: set[str] = set()
    counts: dict[str, int] = {}
    for heading in re.findall(r"^#{1,6}\s+(.+?)\s*#*\s*$", without_code_blocks(path), re.MULTILINE):
        slug = re.sub(r"[^\w\- ]", "", heading.lower()).replace(" ", "-")
        found.add(f"{slug}-{counts[slug]}" if slug in counts else slug)
        counts[slug] = counts.get(slug, 0) + 1
    found.update(re.findall(r"<a\s+(?:id|name)=\"([^\"]+)\"", path.read_text()))
    return found


class PackageLayoutTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.scratch = tempfile.TemporaryDirectory()
        cls.prefix = Path(cls.scratch.name) / "usr"
        subprocess.run([CMAKE, "--install", BUILD, "--prefix", str(cls.prefix)],
                       check=True, stdout=subprocess.DEVNULL)

    @classmethod
    def tearDownClass(cls) -> None:
        cls.scratch.cleanup()

    def test_user_services_are_not_enabled_for_every_account(self) -> None:
        units = self.prefix / LIBDIR / "systemd" / "user"
        self.assertTrue((units / "omakade-sessiond.service").is_file())
        self.assertTrue((units / "omakade-guide-button.service").is_file())
        self.assertEqual([str(path) for path in units.glob("*.wants")], [])

    def test_user_services_start_binaries_from_the_configured_prefix(self) -> None:
        units = self.prefix / LIBDIR / "systemd" / "user"
        for name in ("omakade-sessiond", "omakade-guide-button"):
            lines = (units / f"{name}.service").read_text().splitlines()
            exec_lines = [line for line in lines if line.startswith("ExecStart=")]
            self.assertEqual(exec_lines, [f"ExecStart={BINDIR}/{name}"])

    def test_omastore_services_match_the_packaged_units(self) -> None:
        manifest = tomllib.loads((Path(SOURCE) / "omastore.toml").read_text())
        services = {service["unit"]: service for service in manifest["services"].values()}
        units = self.prefix / LIBDIR / "systemd" / "user"
        self.assertEqual(sorted(services), sorted(path.name for path in units.glob("*.service")))
        for unit, service in services.items():
            self.assertTrue((self.prefix / "bin" / Path(service["exec"]).name).is_file(), unit)
            self.assertEqual(service["exec"], "usr/bin/" + unit.removesuffix(".service"))
        # Settings turns the Home button on; installing must not.
        self.assertFalse(services["omakade-guide-button.service"]["enable"])
        self.assertFalse(services["omakade-guide-button.service"]["start"])

    def test_plugin_manifest_matches_the_package(self) -> None:
        plugin_dir = self.prefix / DATADIR / "omakade" / "omarchy-plugin"
        path = plugin_dir / "manifest.json"
        manifest = json.loads(path.read_text())
        self.assertEqual(manifest["id"], "omakade.guide")
        self.assertEqual(manifest["version"], VERSION)
        self.assertEqual(manifest["license"], "GPL-3.0-or-later")
        self.assertEqual(manifest["kinds"], ["overlay", "bar-widget"])
        self.assertEqual(manifest["entryPoints"], {"overlay": "Guide.qml", "barWidget": "BarWidget.qml"})
        for rel in ("Guide.qml", "BarWidget.qml", "LiveSystem.qml", "guide-files.py",
                    "components/AskBlock.qml", "components/AskView.qml",
                    "components/AchievementsView.qml", "components/NotesView.qml",
                    "components/SystemView.qml"):
            self.assertTrue((plugin_dir / rel).is_file(), rel)

    def test_installed_documentation_links_resolve(self) -> None:
        docs = self.prefix / DATADIR / "doc" / "omakade"
        pages = sorted(docs.rglob("*.md"))
        self.assertIn(docs / "docs" / "TROUBLESHOOTING.md", pages)
        broken = []
        for page in pages:
            for match in LINK.finditer(markdown_text(page)):
                link = next(group for group in match.groups() if group)
                if re.match(r"[a-z][a-z0-9+.-]*:", link):
                    continue
                target, _, anchor = link.partition("#")
                path = (page.parent / target) if target else page
                if not path.exists():
                    broken.append(f"{page.relative_to(docs)}: {link}")
                elif anchor and path.suffix == ".md" and anchor not in anchors(path):
                    broken.append(f"{page.relative_to(docs)}: {link} (no such heading)")
        self.assertEqual(broken, [])

    def test_package_ships_the_app_without_its_test_harness(self) -> None:
        binaries = self.prefix / "bin"
        self.assertEqual(sorted(path.name for path in binaries.iterdir()),
                         ["omakade", "omakade-guide-button", "omakade-guide-guard", "omakade-sessiond"])
        # The options only omakade-uitest reads. Qt keeps QStringLiteral text as UTF-16.
        app = (binaries / "omakade").read_bytes()

        def mentions(option: str) -> bool:
            return option.encode() in app or option.encode("utf-16-le") in app

        self.assertTrue(mentions("--smoke-test"))
        harness = ["--render-screenshot", "--render-size", "--render-overlay", "--render-game-info-file",
                   "--export-card", "--stats-fixture", "--repair-navigation-fixture",
                   "--restore-startup-test", "--gog-settings-test", "--linked-preference-test",
                   "--backup-editor-test", "--bulk-editor-test", "--saved-filter-test",
                   "--random-selection-test", "--launching-navigation-test", "--stale-selection-test",
                   "--game-mode-test", "--filter-back-test", "--artwork-editor-test",
                   "--manual-editor-test", "--couch-navigation-test", "--couch-navigation-contract",
                   "--couch-navigation-sweep", "--controller-navigation-test", "--startup-navigation-test",
                   "--startup-grid", "--startup-empty", "--startup-delayed", "--startup-controller",
                   "--console-portal-test", "--expand-scroll-test", "--details-direction-test",
                   "--owned-layout-test", "--uninstalled-layout-test", "--stress-test", "--stress-count",
                   "--benchmark", "--text-size"]
        self.assertEqual([option for option in harness if mentions(option)], [])

    def test_package_links_none_of_the_harness_code(self) -> None:
        # omakade builds the same with BUILD_TESTING off: only omakade-uitest and the tests
        # depend on it. So the omakade installed from this build is the one a package ships.
        self.assertTrue(NM, "the toolchain has no nm to list the binaries' symbols")

        def symbols(binary: Path) -> list[str]:
            listing = subprocess.run([NM, "--demangle", "--defined-only", str(binary)],
                                     check=True, capture_output=True, text=True).stdout
            return [line.split(maxsplit=2)[-1] for line in listing.splitlines() if line.strip()]

        def harness_code(names: list[str]) -> list[str]:
            markers = ("SelfTest::", "runCouchNavigation", "runStartupNavigationContract",
                       "deliverKeyboardTest", "verifyEditorTextFields", "clippedDetailAction")
            return [name for name in names if any(marker in name for marker in markers)]

        # The harness binary has the code, so an empty list for omakade means it really is gone.
        self.assertNotEqual(harness_code(symbols(Path(BUILD) / "omakade-uitest")), [])
        app = symbols(self.prefix / "bin" / "omakade")
        self.assertEqual(harness_code(app), [])

        # Nor any function or data defined in the src/selftest objects, whatever it is called.
        # main, compiler made names and clones, and the inline and template code both binaries
        # instantiate from Qt and the standard library are not harness code.
        objects = [path for path in HARNESS_OBJECTS.split("|") if path]
        self.assertNotEqual(objects, [], "no omakade-uitest objects to compare against")
        listing = subprocess.run([NM, "--demangle", "--defined-only", *objects],
                                 check=True, capture_output=True, text=True).stdout
        shared = re.compile(r"^(main|_GLOBAL__.*|C\.\d.*)$|\[clone ")
        harness = {fields[2] for fields in (line.split(maxsplit=2) for line in listing.splitlines())
                   if len(fields) == 3 and fields[1] in "TtDdBbRr" and not shared.search(fields[2])}
        self.assertNotEqual(harness, set())
        self.assertEqual(sorted(harness.intersection(app)), [])

    def test_background_binaries_keep_minimal_needed_libraries(self) -> None:
        self.assertTrue(OBJDUMP, "the toolchain has no objdump to inspect DT_NEEDED")

        def needed(binary: Path) -> list[str]:
            out = subprocess.run([OBJDUMP, "-p", str(binary)],
                                 check=True, capture_output=True, text=True).stdout
            return re.findall(r"^\s*NEEDED\s+(\S+)\s*$", out, re.MULTILINE)

        def is_base_runtime(lib: str) -> bool:
            return (
                lib in {"libstdc++.so.6", "libm.so.6", "libgcc_s.so.1", "libc.so.6",
                        "libpthread.so.0", "libdl.so.2", "librt.so.1", "libatomic.so.1"}
                or lib.startswith("ld-linux")
            )

        # Keep omakade-sessiond free of heavy GUI, compositor, input, archive, crypto and
        # secret-store libraries; Qt6Gui/Qt6Network remain only via GuideArt in omakade_guide_resident.
        sessiond_allowed = {
            "libQt6Core.so.6", "libQt6Gui.so.6", "libQt6Network.so.6",
            "libQt6Sql.so.6", "libQt6Concurrent.so.6",
        }
        button_allowed = {"libQt6Core.so.6", "libQt6Network.so.6"}
        guard_allowed = {
            "libQt6Core.so.6", "libQt6Gui.so.6", "libQt6Network.so.6",
            "libQt6Sql.so.6", "libQt6Concurrent.so.6",
        }

        expectations = {
            "omakade-sessiond": sessiond_allowed,
            "omakade-guide-button": button_allowed,
            "omakade-guide-guard": guard_allowed,
        }
        forbidden_tokens = ("Qt6Quick", "Qt6Qml", "LayerShellQt", "SDL3", "secret",
                            "zip", "zstd", "crypto", "ssl", "wayland", "X11")
        for name, allowed in expectations.items():
            libs = needed(self.prefix / "bin" / name)
            self.assertTrue(libs, f"{name} reported no DT_NEEDED entries")
            unexpected = [lib for lib in libs if not is_base_runtime(lib) and lib not in allowed]
            self.assertEqual(unexpected, [], f"{name} linked unexpected libraries: {unexpected}")
            forbidden = [lib for lib in libs if any(tok in lib for tok in forbidden_tokens)]
            self.assertEqual(forbidden, [], f"{name} linked forbidden libraries: {forbidden}")

    def test_installed_documentation_names_no_private_machines(self) -> None:
        docs = self.prefix / DATADIR / "doc" / "omakade"
        for page in docs.rglob("*.md"):
            self.assertNotRegex(page.read_text(), r"(?i)\bdevbox\b", str(page))

    def test_ask_verified_game_geometry_multi_monitor_and_overlap_guards(self) -> None:
        import importlib.util

        helper_path = self.prefix / DATADIR / "omakade" / "omarchy-plugin" / "guide-files.py"
        spec = importlib.util.spec_from_file_location("guide_files", helper_path)
        assert spec and spec.loader
        mod = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(mod)

        monitors = [
            {"id": 0, "name": "DP-1", "x": 0, "y": 0, "width": 1920, "height": 1080,
             "scale": 1.0, "transform": 0, "activeWorkspace": {"id": 1}},
            {"id": 1, "name": "DP-2", "x": 1920, "y": 0, "width": 1920, "height": 1080,
             "scale": 1.0, "transform": 1, "activeWorkspace": {"id": 2}},
            {"id": 2, "name": "eDP-1", "x": 0, "y": 1080, "width": 1920, "height": 1080,
             "scale": 1.7, "transform": 0, "activeWorkspace": {"id": 3}},
        ]
        game = {"address": "0xabc", "pid": 4242, "mapped": True, "hidden": False,
                "monitor": 0, "workspace": {"id": 1}, "at": [0, 0], "size": [1920, 1080]}
        other_clear = {"address": "0xdef", "pid": 9001, "mapped": True, "hidden": False,
                       "monitor": 1, "workspace": {"id": 2}, "at": [1920, 0], "size": [800, 600]}

        # Clean single-monitor fullscreen game passes.
        self.assertEqual(
            mod.verified_game_geometry_from_state("DP-1", "0xabc", 4242, game, monitors, [game, other_clear]),
            "0,0 1920x1080",
        )
        # Wrong owning PID (address reuse) is refused.
        self.assertIsNone(
            mod.verified_game_geometry_from_state("DP-1", "0xabc", 9999, game, monitors, [game, other_clear])
        )
        # Floating game straddling from DP-1 onto DP-2 is refused!
        straddling = dict(game, at=[1700, 100], size=[500, 400])
        self.assertIsNone(
            mod.verified_game_geometry_from_state("DP-1", "0xabc", 4242, straddling, monitors, [straddling, other_clear])
        )
        # Overlapping window on the same workspace is refused.
        overlapping = {"address": "0x999", "pid": 7777, "mapped": True, "hidden": False,
                       "monitor": 0, "workspace": {"id": 1}, "at": [100, 100], "size": [300, 200]}
        self.assertIsNone(
            mod.verified_game_geometry_from_state("DP-1", "0xabc", 4242, game, monitors, [game, overlapping])
        )
        # Overlapping window on a visible special workspace (scratchpad) is refused; hidden special
        # workspace (specialWorkspace id == 0) does not block capture.
        monitors_with_special = [
            dict(monitors[0], specialWorkspace={"id": -98, "name": "special:chat"}),
            monitors[1],
            monitors[2],
        ]
        special_overlay = {"address": "0xsp1", "pid": 8888, "mapped": True, "hidden": False,
                           "monitor": 0, "workspace": {"id": -98}, "at": [100, 100], "size": [400, 300]}
        self.assertIsNone(
            mod.verified_game_geometry_from_state(
                "DP-1", "0xabc", 4242, game, monitors_with_special, [game, special_overlay]
            )
        )
        self.assertEqual(
            mod.verified_game_geometry_from_state("DP-1", "0xabc", 4242, game, monitors, [game, special_overlay]),
            "0,0 1920x1080",
        )
        # Rotated 90-degree monitor (DP-2, 1080x1920 logical): contained passes, overflowing width fails.
        rotated_ok = {"address": "0xrot", "pid": 5000, "mapped": True, "hidden": False,
                      "monitor": 1, "workspace": {"id": 2}, "at": [1920, 0], "size": [1080, 1920]}
        rotated_wide = dict(rotated_ok, size=[1200, 1000])
        self.assertEqual(
            mod.verified_game_geometry_from_state("DP-2", "0xrot", 5000, rotated_ok, monitors, [rotated_ok]),
            "1920,0 1080x1920",
        )
        self.assertIsNone(
            mod.verified_game_geometry_from_state("DP-2", "0xrot", 5000, rotated_wide, monitors, [rotated_wide])
        )
        # Scaled 1.7x display (eDP-1, logical 1130x636): fullscreen fits, past edge refused.
        scaled_ok = {"address": "0xsca", "pid": 6000, "mapped": True, "hidden": False,
                     "monitor": 2, "workspace": {"id": 3}, "at": [0, 1080], "size": [1130, 636]}
        scaled_over = dict(scaled_ok, size=[1200, 636])
        self.assertEqual(
            mod.verified_game_geometry_from_state("eDP-1", "0xsca", 6000, scaled_ok, monitors, [scaled_ok]),
            "0,1080 1130x636",
        )
        self.assertIsNone(
            mod.verified_game_geometry_from_state("eDP-1", "0xsca", 6000, scaled_over, monitors, [scaled_over])
        )

        # Fullscreen game (fullscreen: 2) covers tiled background windows (e.g. Omakade/Steam) on
        # the same workspace, so Ask capture succeeds; pinned, floating, and visible special
        # workspace overlays (including Hyprland 0.57.2 special workspaces without numeric id)
        # still block capture.
        fs_game = {"address": "0xfs1", "pid": 4242, "mapped": True, "hidden": False,
                   "monitor": 0, "workspace": {"id": 1, "name": "1"}, "at": [0, 0], "size": [1920, 1080],
                   "floating": True, "fullscreen": 2, "pinned": False}
        bg_tiled = {"address": "0xbg1", "pid": 1111, "mapped": True, "hidden": False,
                    "monitor": 0, "workspace": {"id": 1, "name": "1"}, "at": [4, 27], "size": [1912, 1049],
                    "floating": False, "fullscreen": 0, "pinned": False}
        self.assertEqual(
            mod.verified_game_geometry_from_state("DP-1", "0xfs1", 4242, fs_game, monitors, [fs_game, bg_tiled]),
            "0,0 1920x1080",
        )
        # Focus on another monitor (DP-2) while DP-1 still shows the fullscreen game on its active
        # workspace still allows Ask capture on DP-1; focusing another app on DP-1 refuses.
        self.assertEqual(
            mod.verified_game_geometry_from_state("DP-1", "0xfs1", 4242, other_clear, monitors, [fs_game, bg_tiled, other_clear]),
            "0,0 1920x1080",
        )
        self.assertIsNone(
            mod.verified_game_geometry_from_state("DP-1", "0xfs1", 4242, bg_tiled, monitors, [fs_game, bg_tiled])
        )
        # Switching DP-1 to workspace 9 hides fs_game and refuses capture.
        monitors_other_ws = [dict(monitors[0], activeWorkspace={"id": 9, "name": "9"}), monitors[1], monitors[2]]
        self.assertIsNone(
            mod.verified_game_geometry_from_state("DP-1", "0xfs1", 4242, other_clear, monitors_other_ws, [fs_game, other_clear])
        )
        # Pinned or floating windows over a fullscreen game still refuse capture.
        pinned_over = dict(bg_tiled, address="0xpin", pinned=True)
        floating_over = dict(bg_tiled, address="0xflt", floating=True)
        self.assertIsNone(
            mod.verified_game_geometry_from_state("DP-1", "0xfs1", 4242, fs_game, monitors, [fs_game, pinned_over])
        )
        self.assertIsNone(
            mod.verified_game_geometry_from_state("DP-1", "0xfs1", 4242, fs_game, monitors, [fs_game, floating_over])
        )
        # Hyprland 0.57.2 special workspace format (name/address without numeric id) still blocks.
        monitors_named_special = [
            dict(monitors[0], specialWorkspace={"address": "special:chat", "type": "special", "name": "special:chat"}),
            monitors[1],
            monitors[2],
        ]
        named_special_win = {"address": "0xsp2", "pid": 8889, "mapped": True, "hidden": False,
                             "monitor": 0, "workspace": {"address": "special:chat", "type": "special", "name": "special:chat"},
                             "at": [100, 100], "size": [400, 300], "floating": False, "pinned": False}
        self.assertIsNone(
            mod.verified_game_geometry_from_state(
                "DP-1", "0xfs1", 4242, fs_game, monitors_named_special, [fs_game, named_special_win]
            )
        )

        # Race cases between activewindow snapshot and latest clients list must always fail closed:
        # 1. Game closed between activewindow and clients; only tiled app remains.
        self.assertIsNone(
            mod.verified_game_geometry_from_state("DP-1", "0xfs1", 4242, fs_game, monitors, [bg_tiled])
        )
        # 2. Game became hidden between activewindow and clients.
        hidden_game = dict(fs_game, hidden=True)
        self.assertIsNone(
            mod.verified_game_geometry_from_state("DP-1", "0xfs1", 4242, fs_game, monitors, [hidden_game, bg_tiled])
        )
        # 3. Game resized/exited fullscreen between activewindow and clients.
        shrunk_game = dict(fs_game, size=[400, 300], fullscreen=0)
        self.assertIsNone(
            mod.verified_game_geometry_from_state("DP-1", "0xfs1", 4242, fs_game, monitors, [shrunk_game, bg_tiled])
        )
        # 4. Another fullscreen application replaced the game on the same workspace.
        other_fs = dict(bg_tiled, address="0xotherfs", pid=5555, at=[0, 0], size=[1920, 1080], fullscreen=2)
        self.assertIsNone(
            mod.verified_game_geometry_from_state("DP-1", "0xfs1", 4242, fs_game, monitors, [fs_game, other_fs])
        )
        # 5. Monitor with missing/empty activeWorkspace fails closed.
        monitors_no_ws = [dict(monitors[0], activeWorkspace={}), monitors[1], monitors[2]]
        self.assertIsNone(
            mod.verified_game_geometry_from_state("DP-1", "0xfs1", 4242, fs_game, monitors_no_ws, [fs_game])
        )
        # 6. Ask capture scale caps longest window dimension at 1600px (portrait and 4K) while
        # preserving native 1.0 scale for windowed games <= 1600px.
        self.assertAlmostEqual(mod.ask_capture_scale("0,0 1080x1920", 1.0, 1600), 1600.0 / 1920.0)
        self.assertAlmostEqual(mod.ask_capture_scale("0,0 3840x2160", 1.0, 1600), 1600.0 / 3840.0)
        self.assertAlmostEqual(mod.ask_capture_scale("100,100 1280x720", 1.0, 1600), 1.0)

    def test_bar_menu_recent_games_and_safety(self) -> None:
        import importlib.util
        import sqlite3

        helper_path = self.prefix / DATADIR / "omakade" / "omarchy-plugin" / "guide-files.py"
        spec = importlib.util.spec_from_file_location("guide_files_bar", helper_path)
        assert spec and spec.loader
        mod = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(mod)

        with tempfile.TemporaryDirectory() as tmp:
            db_path = Path(tmp) / "library.sqlite3"
            con = sqlite3.connect(str(db_path))
            con.executescript("""
                CREATE TABLE games (app_id TEXT PRIMARY KEY, title TEXT, favorite INTEGER, hidden INTEGER);
                CREATE TABLE installations (app_id TEXT PRIMARY KEY, library_path TEXT, install_dir TEXT, last_played INTEGER);
                CREATE TABLE heroic_games (app_id TEXT, runner TEXT, name TEXT, directory TEXT, last_played INTEGER, favorite INTEGER, hidden INTEGER, installed INTEGER, observed_at INTEGER);
                CREATE TABLE lutris_games (id TEXT PRIMARY KEY, runner TEXT, name TEXT, directory TEXT, last_played INTEGER, favorite INTEGER, hidden INTEGER, observed_at INTEGER);
                CREATE TABLE battlenet_games (game_id TEXT PRIMARY KEY, runner TEXT, name TEXT, install_path TEXT, last_played INTEGER, favorite INTEGER, hidden INTEGER, observed_at INTEGER);
                CREATE TABLE pcsx2_games (game_id TEXT PRIMARY KEY, name TEXT, path TEXT, serial TEXT, last_played INTEGER, favorite INTEGER, hidden INTEGER, observed_at INTEGER);
                CREATE TABLE rpcs3_games (game_id TEXT PRIMARY KEY, name TEXT, path TEXT, title_id TEXT, installed INTEGER, favorite INTEGER, hidden INTEGER, observed_at INTEGER);
                CREATE TABLE dolphin_games (game_id TEXT PRIMARY KEY, name TEXT, path TEXT, platform TEXT, flatpak_app_id TEXT, favorite INTEGER, hidden INTEGER, observed_at INTEGER);
                CREATE TABLE manual_games (id TEXT PRIMARY KEY, entry TEXT, favorite INTEGER, hidden INTEGER, active INTEGER);
                CREATE TABLE minecraft_games (game_id TEXT PRIMARY KEY, record TEXT, favorite INTEGER, hidden INTEGER, observed_at INTEGER);
                CREATE TABLE play_sessions (id INTEGER PRIMARY KEY, game_path TEXT, source TEXT, started_at INTEGER, ended_at INTEGER);
                CREATE TABLE user_game_flags (source TEXT NOT NULL, runner TEXT NOT NULL, app_id TEXT NOT NULL, favorite INTEGER, hidden INTEGER, PRIMARY KEY(source, runner, app_id));
                CREATE TABLE launch_activity (source TEXT, runner TEXT, app_id TEXT, last_launched INTEGER);
                INSERT INTO games VALUES ('1284210', 'Guild Wars 2', 1, 0);
                INSERT INTO installations VALUES ('1284210', '/steam', 'Guild Wars 2', 1700000300);
                INSERT INTO games VALUES ('9999', 'Hidden Game', 0, 1);
                INSERT INTO installations VALUES ('9999', '/steam', 'Hidden', 1700000999);
                INSERT INTO games VALUES ('7777', 'Flag Hidden Steam', 0, 0);
                INSERT INTO installations VALUES ('7777', '/steam', 'FlagHidden', 1700000950);
                INSERT INTO user_game_flags VALUES ('Steam', '', '7777', NULL, 1);
                INSERT INTO games VALUES ('8888', 'Uninstalled Game', 0, 0);
                INSERT INTO heroic_games VALUES ('hades', 'legendary', 'Hades', '/games/hades', 1700000550, 0, 0, 1, 100);
                INSERT INTO heroic_games VALUES ('cyber', 'gog-direct', 'Cyberpunk 2077', '/games/cyber', 0, 1, 0, 1, 100);
                INSERT INTO heroic_games VALUES ('notinst', 'legendary', 'Not Installed', '/games/ni', 0, 0, 0, 0, 100);
                INSERT INTO lutris_games VALUES ('lut-1', 'wine', 'Lutris RPG', '/games/lut1', 1700000450, 0, 0, 100);
                INSERT INTO lutris_games VALUES ('70', 'wine', 'Never Played Lutris 70', '/games/lut70', 0, 0, 0, 100);
                INSERT INTO battlenet_games VALUES ('wow', 'proton', 'World of Warcraft', '/games/wow', 1700000420, 0, 0, 100);
                INSERT INTO pcsx2_games VALUES ('g1', 'Shadow of the Colossus', '/roms/sotc.chd', 'SCUS-97472', 1700000410, 0, 0, 100);
                INSERT INTO rpcs3_games VALUES ('rp1', 'Demon Souls', '/roms/ds', 'BLUS30443', 1, 0, 0, 100);
                INSERT INTO rpcs3_games VALUES ('rp2', 'Disc Game', '/roms/disc', 'BLES00001', 0, 0, 0, 100);
                INSERT INTO dolphin_games VALUES ('dol1', 'Wind Waker', '/roms/ww.rvz', 'GameCube', 'org.DolphinEmu.dolphin-emu', 0, 0, 100);
                INSERT INTO manual_games VALUES ('m-vis', '{"title": "Visible Manual"}', 0, 0, 1);
                INSERT INTO manual_games VALUES ('m-hid', '{"title": "Hidden Manual"}', 0, 1, 1);
                INSERT INTO manual_games VALUES ('m-del', '{"title": "Deleted Manual"}', 0, 0, 0);
                INSERT INTO manual_games VALUES ('bad\nkey', '{"title": "Bad Key"}', 0, 0, 1);
                INSERT INTO minecraft_games VALUES ('prism-main', '{"title": "Minecraft 1.21", "lastPlayed": 1700000600}', 0, 0, 100);
                INSERT INTO minecraft_games VALUES ('prism-bad', '{"title": "Corrupt Timestamp", "lastPlayed": "not-a-number"}', 0, 0, 100);
                INSERT INTO play_sessions VALUES (1, '/roms/ww.rvz', 'Dolphin', 1700000400, 1700000480);
                INSERT INTO play_sessions VALUES (2, '/steam/steamapps/common/Guild Wars 2', 'Steam', 1700000700, 1700000750);
                INSERT INTO play_sessions VALUES (3, '70', 'Steam', 1700000900, 1700000910);
                INSERT INTO launch_activity VALUES ('GOG', 'gog-direct', 'cyber', 1700000500);
                INSERT INTO launch_activity VALUES ('Heroic', 'legendary', 'hades', 1700000100);
                INSERT INTO launch_activity VALUES ('RPCS3', '', 'BLUS30443', 1700000405);
                INSERT INTO launch_activity VALUES ('RPCS3', '', 'BLES00001', 1700000300);
            """)
            con.commit()
            con.close()

            games, label = mod.bar_recent_games(db_path=db_path, limit=12)
            self.assertEqual(label, "RECENT GAMES")
            # Steam play_sessions (install path!) ranks GW2 first; Steam '70' never leaks into
            # Lutris '70'; corrupt lastPlayed string does not crash; hidden & inactive excluded.
            self.assertEqual(
                [(g["title"], g["source"], g["playKey"]) for g in games],
                [
                    ("Guild Wars 2", "Steam", "Steam::1284210"),
                    ("Minecraft 1.21", "Minecraft", "Minecraft::prism-main"),
                    ("Hades", "Heroic", "Heroic:legendary:hades"),
                    ("Cyberpunk 2077", "GOG", "GOG:gog-direct:cyber"),
                    ("Wind Waker", "Dolphin", "Dolphin:org.DolphinEmu.dolphin-emu:dol1"),
                    ("Lutris RPG", "Lutris", "Lutris::lut-1"),
                    ("World of Warcraft", "Battle.net", "Battle.net:proton:wow"),
                    ("Shadow of the Colossus", "PCSX2", "PCSX2:SCUS-97472:path:/roms/sotc.chd"),
                    ("Demon Souls", "RPCS3", "RPCS3::BLUS30443"),
                    ("Disc Game", "RPCS3", "RPCS3::BLES00001"),
                ],
            )

            # When no games have been played yet, falls back to QUICK LAUNCH (favorites first)
            # and still excludes hidden/deleted manual games and user_game_flags-hidden games.
            con = sqlite3.connect(str(db_path))
            con.execute("UPDATE installations SET last_played = 0")
            con.execute("UPDATE heroic_games SET last_played = 0")
            con.execute("UPDATE lutris_games SET last_played = 0")
            con.execute("UPDATE battlenet_games SET last_played = 0")
            con.execute("UPDATE pcsx2_games SET last_played = 0")
            con.execute("UPDATE minecraft_games SET record = '{\"title\": \"Minecraft 1.21\"}'")
            con.execute("DELETE FROM play_sessions")
            con.execute("DELETE FROM launch_activity")
            con.commit()
            con.close()
            games_q, label_q = mod.bar_recent_games(db_path=db_path, limit=20)
            self.assertEqual(label_q, "QUICK LAUNCH")
            titles_q = [g["title"] for g in games_q]
            self.assertEqual(titles_q[:2], ["Cyberpunk 2077", "Guild Wars 2"])
            self.assertIn("Visible Manual", titles_q)
            self.assertIn("Minecraft 1.21", titles_q)
            self.assertNotIn("Hidden Manual", titles_q)
            self.assertNotIn("Deleted Manual", titles_q)
            self.assertNotIn("Flag Hidden Steam", titles_q)

            # Symlinked library database must be refused.
            real_db = Path(tmp) / "elsewhere.sqlite3"
            db_path.rename(real_db)
            db_path.symlink_to(real_db)
            games_sym, _ = mod.bar_recent_games(db_path=db_path, limit=5)
            self.assertEqual(games_sym, [])


if __name__ == "__main__":
    unittest.main()
