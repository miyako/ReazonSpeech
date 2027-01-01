"""Version surfaces of this initialized destination.

The generic bump/preflight fixtures need a disposable template checkout, so they
skip once the destination is initialized. This module keeps the parts that still
matter here: every registered version surface is synchronized, a bump rewrites
all of them, and a hardcoded version vector is rejected instead of surviving.
"""

import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts"))
import bump_release


def current_version():
    return json.loads((ROOT / "template.json").read_text(encoding="utf-8"))["version"]


def following_version(mode="patch"):
    # Derived, never a literal: a bump must not break the tests of the next Build.
    major, minor, patch = map(int, current_version().split("."))
    return {"patch": f"{major}.{minor}.{patch + 1}",
            "minor": f"{major}.{minor + 1}.0",
            "major": f"{major + 1}.0.0"}[mode]


class VersionSurfaceTests(unittest.TestCase):
    def test_surfaces_are_synchronized(self):
        config, updates = bump_release.plan(ROOT, current_version())
        self.assertEqual(updates, {})
        self.assertEqual(config["version"], current_version())
        self.assertTrue(config["initialized"])

    def test_patch_plan_rewrites_every_surface(self):
        config, updates = bump_release.plan(ROOT, following_version())
        expected = {
            "template.json",
            "package.json",
            "Info.plist",
            "cli/main.cpp",
            "tests/test_cli.py",
            "tests/host/Project/Sources/Methods/Smoke.4dm",
            "tests/host/contract.json",
            "README.md",
        }
        self.assertTrue(expected.issubset(set(updates)), sorted(updates))
        for relative, text in updates.items():
            self.assertNotIn('"version": "' + current_version() + '"', text, relative)
        # Contract vectors carry the $VERSION placeholder, not a hardcoded literal.
        self.assertIn('"$VERSION"', json.dumps(
            json.loads((ROOT / "tests" / "cli-contract.json").read_text(encoding="utf-8"))
        ))

    def test_next_version_modes(self):
        for mode in ("patch", "minor", "major"):
            with self.subTest(mode=mode):
                self.assertEqual(bump_release.next_version(ROOT, mode, tags=[])["version"],
                                 following_version(mode))

    def test_unregistered_version_literal_is_rejected(self):
        with tempfile.TemporaryDirectory(prefix="version surface ") as name:
            root = Path(name)
            for relative in ("template.json", "package.json", "Info.plist", "README.md", "cli",
                             "component", "tests", ".github",
                             "workflow-contract.json", "release-policy.json"):
                source = ROOT / relative
                if source.is_dir():
                    shutil.copytree(source, root / relative)
                else:
                    shutil.copy2(source, root / relative)
            subprocess.run(["git", "init", "-q", str(root)], check=True)
            subprocess.run(["git", "-C", str(root), "remote", "add", "origin",
                            "https://github.com/miyako/ReazonSpeech.git"], check=True)
            # An exact literal that no registered surface rewrites would survive
            # the bump and fail every native CLI job of the next Build.
            cli_test = root / "tests" / "test_cli.py"
            cli_test.write_text(
                cli_test.read_text(encoding="utf-8")
                + '\nPINNED_VERSION = "' + current_version() + '"\n',
                encoding="utf-8",
            )
            with self.assertRaises(ValueError) as raised:
                bump_release.plan(root, following_version())
            self.assertIn("stale component version literal", str(raised.exception))

    def test_contract_version_placeholder_is_a_rewritable_surface(self):
        _, updates = bump_release.plan(ROOT, following_version())
        section = self._future_contract(updates)
        self.assertNotIn('"version": "' + current_version() + '"', section)
        self.assertIn('"version": "$VERSION"', section)

    def _future_contract(self, updates):
        # The contract keeps its $VERSION placeholder; a repository that hardcodes
        # the version instead is rewritten by the same registered surface.
        path = ROOT / "tests" / "cli-contract.json"
        return updates.get(str(path), path.read_text(encoding="utf-8"))


if __name__ == "__main__":
    unittest.main()
