"""Release CLI assets must be self-contained, signed evidence-bound archives."""
import contextlib
import json
from pathlib import Path
import struct
import sys
import tempfile
import unittest
from unittest.mock import patch
import zipfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts"))
import cli_assets
import sign_release
import test_delivery
import verify_linkage


def synthetic_pe(imports=("KERNEL32.dll",), machine=0x8664, certificate=b""):
    """Build the smallest PE image that carries an import table and a signature.

    One section holds the import descriptors and their DLL names. An optional
    certificate table is appended exactly like a real signer does.
    """
    section_rva, section_raw, section_size = 0x1000, 0x200, 0x200
    names_rva = section_rva + 0x100
    section = bytearray(section_size)
    names = b""
    for index, name in enumerate(imports):
        encoded = name.encode("ascii") + b"\0"
        struct.pack_into("<IIIII", section, index * 20, 0, 0, 0,
                         names_rva + len(names), 0)
        names += encoded
    section[0x100:0x100 + len(names)] = names

    header = bytearray(section_raw)
    header[:2] = b"MZ"
    struct.pack_into("<I", header, 0x3C, 0x40)
    header[0x40:0x44] = b"PE\0\0"
    struct.pack_into("<HH", header, 0x44, machine, 1)
    struct.pack_into("<H", header, 0x54, 0xF0)  # SizeOfOptionalHeader
    optional = 0x58
    struct.pack_into("<H", header, optional, 0x20B)
    struct.pack_into("<I", header, optional + 108, 16)  # NumberOfRvaAndSizes
    struct.pack_into("<II", header, optional + 112 + 8, section_rva, len(imports) * 20 + 20)
    section_table = optional + 0xF0
    struct.pack_into("<IIII", header, section_table + 8,
                     section_size, section_rva, section_size, section_raw)

    image = header + section
    if certificate:
        struct.pack_into("<II", image, optional + 112 + 32, len(image), len(certificate))
    return bytes(image) + certificate


class WindowsImportTests(unittest.TestCase):
    def test_import_table_names_are_read_back(self):
        binary = synthetic_pe(("KERNEL32.dll", "WINHTTP.dll"))
        directory = tempfile.TemporaryDirectory(prefix=".cli-assets-test-")
        self.addCleanup(directory.cleanup)
        path = Path(directory.name) / "reazonspeech-cli.exe"
        path.write_bytes(binary)
        names, machine = verify_linkage.windows_imports(path)
        self.assertEqual(names, ["KERNEL32.dll", "WINHTTP.dll"])
        self.assertEqual(machine, 0x8664)
        report = verify_linkage.verify(path, "windows-x64")
        self.assertTrue(report["ok"])
        self.assertEqual(report["machine"], "x64")

    def test_universal_otool_headers_are_not_dependencies(self):
        listing = """reazonspeech-cli (architecture x86_64):
	/usr/lib/libSystem.B.dylib (compatibility version 1.0.0, current version 1351.0.0)
	/System/Library/Frameworks/CoreFoundation.framework/Versions/A/CoreFoundation (compatibility version 150.0.0, current version 2602.0.0)
reazonspeech-cli (architecture arm64):
	/usr/lib/libSystem.B.dylib (compatibility version 1.0.0, current version 1351.0.0)
	/System/Library/Frameworks/CoreFoundation.framework/Versions/A/CoreFoundation (compatibility version 150.0.0, current version 2602.0.0)
"""
        self.assertEqual(
            verify_linkage.parse_otool(listing),
            ["/System/Library/Frameworks/CoreFoundation.framework/Versions/A/CoreFoundation",
             "/usr/lib/libSystem.B.dylib"])
        with_header_only = "cli (architecture arm64):\n/opt/homebrew/lib/libomp.dylib (compatibility version 5.0.0, current version 5.0.0)\n"
        offenders = [path for path in verify_linkage.parse_otool(with_header_only)
                     if not verify_linkage.macos_allowed(path)]
        self.assertEqual(offenders, ["/opt/homebrew/lib/libomp.dylib"])

    def test_redistributable_and_unknown_dlls_are_rejected(self):
        directory = tempfile.TemporaryDirectory(prefix=".cli-assets-test-")
        self.addCleanup(directory.cleanup)
        for imported in ("VCRUNTIME140.dll", "onnxruntime.dll", "mystery.dat"):
            path = Path(directory.name) / "reazonspeech-cli.exe"
            path.write_bytes(synthetic_pe(("KERNEL32.dll", imported)))
            with self.assertRaisesRegex(ValueError, "non-system Windows dependencies"):
                verify_linkage.verify(path, "windows-x64")

    def test_os_api_sets_and_dxgi_are_not_redistributables(self):
        directory = tempfile.TemporaryDirectory(prefix=".cli-assets-test-")
        self.addCleanup(directory.cleanup)
        path = Path(directory.name) / "reazonspeech-cli.exe"
        path.write_bytes(synthetic_pe(("KERNEL32.dll", "DXGI.dll",
                                       "api-ms-win-core-path-l1-1-0.dll")))
        self.assertTrue(verify_linkage.verify(path, "windows-x64")["ok"])
        path.write_bytes(synthetic_pe(("KERNEL32.dll", "api-ms-win-crt-runtime-l1-1-0.dll")))
        self.assertTrue(verify_linkage.verify(path, "windows-x64")["ok"])

    def test_architecture_must_match_the_requested_target(self):
        directory = tempfile.TemporaryDirectory(prefix=".cli-assets-test-")
        self.addCleanup(directory.cleanup)
        path = Path(directory.name) / "reazonspeech-cli.exe"
        path.write_bytes(synthetic_pe(machine=0xAA64))
        self.assertEqual(verify_linkage.verify(path, "windows-arm64")["machine"], "arm64")
        with self.assertRaisesRegex(ValueError, "does not match target"):
            verify_linkage.verify(path, "windows-x64")


class AuthenticodeTests(unittest.TestCase):
    def test_unsigned_executable_is_not_accepted(self):
        directory = tempfile.TemporaryDirectory(prefix=".cli-assets-test-")
        self.addCleanup(directory.cleanup)
        path = Path(directory.name) / "reazonspeech-cli.exe"
        path.write_bytes(synthetic_pe())
        with self.assertRaisesRegex(ValueError, "not Authenticode signed"):
            cli_assets.require_authenticode(path)

    def test_certificate_table_is_reported(self):
        directory = tempfile.TemporaryDirectory(prefix=".cli-assets-test-")
        self.addCleanup(directory.cleanup)
        path = Path(directory.name) / "reazonspeech-cli.exe"
        certificate = struct.pack("<IHH", 16, 0x200, 2) + b"\0" * 8
        path.write_bytes(synthetic_pe(certificate=certificate))
        self.assertEqual(cli_assets.require_authenticode(path)["certificateTableBytes"], 16)


class MacOSDependencyTests(unittest.TestCase):
    def test_system_paths_are_accepted(self):
        for path in ("/usr/lib/libSystem.B.dylib", "/usr/lib/libc++.1.dylib",
                     "/System/Library/Frameworks/CoreAudio.framework/Versions/A/CoreAudio",
                     "/System/Library/Frameworks/AVFoundation.framework/Versions/A/AVFoundation"):
            self.assertTrue(verify_linkage.macos_allowed(path), path)

    def test_bundled_or_unexpected_libraries_are_rejected(self):
        for path in ("@rpath/libonnxruntime.1.17.0.dylib",
                     "@loader_path/libsherpa-onnx-c-api.dylib",
                     "/opt/homebrew/lib/libcurl.4.dylib",
                     "/System/Library/Frameworks/WebKit.framework/Versions/A/WebKit"):
            self.assertFalse(verify_linkage.macos_allowed(path), path)


class MacOSPackagingTests(unittest.TestCase):
    """Drive the signed path with the real notarize() and only the tools faked."""

    class Commands:
        def __init__(self, status):
            self.status = status
            self.calls = []

        def run(self, label, args, timeout=120, *, cwd=None):
            args = [str(arg) for arg in args]
            self.calls.append(args)
            if "stapler" in args:
                raise sign_release.SigningError("Stapler is incapable of working with ZIP archive files.")
            if args[1:3] == ["notarytool", "submit"]:
                return json.dumps({"id": "12345678-1234-1234-1234-123456789abc",
                                   "status": self.status}), ""
            return json.dumps({"issues": []}), ""

    def package(self, status):
        fixture = test_delivery.DeliveryTests("test_matrix_only_selected_language")
        fixture.setUp()
        self.addCleanup(fixture.doCleanups)
        root = fixture.root
        cli = cli_assets.load_config(root, initialized=True)["cli"]
        for target in ("macos-x64", "macos-arm64"):
            (root / "build" / target).mkdir(parents=True, exist_ok=True)
            (root / "build" / target / cli).write_bytes(b"slice")
        commands = self.Commands(status)
        secrets = {name: "synthetic-" + name for name in sign_release.SECRET_NAMES}

        @contextlib.contextmanager
        def environment(*_):
            yield commands, "A" * 40, "keychain", secrets

        def lipo(args, **_):
            if "-create" in args:
                Path(args[-1]).write_bytes(b"universal")

        with patch.object(cli_assets, "signing_environment", environment), \
                patch.object(cli_assets, "require_tested"), \
                patch.object(cli_assets, "commit", return_value="a" * 40), \
                patch.object(cli_assets.subprocess, "run", side_effect=lipo), \
                patch.object(cli_assets.verify_linkage, "verify", return_value={"ok": True}), \
                patch.object(sign_release, "signature"):
            return commands, cli_assets.package_macos(root, apple_signing=True)

    def test_signed_zip_is_notarized_but_never_stapled(self):
        commands, entry = self.package("Accepted")
        self.assertTrue(entry["executable"]["signed"])
        self.assertTrue(entry["executable"]["notarized"])
        submitted = [call for call in commands.calls if call[1:3] == ["notarytool", "submit"]]
        self.assertEqual(len(submitted), 1)
        self.assertTrue(submitted[0][3].endswith(".zip"))
        self.assertFalse([call for call in commands.calls if "stapler" in call])

    def test_rejected_notarization_still_fails(self):
        with self.assertRaisesRegex(ValueError, "status is not Accepted"):
            self.package("Invalid")


class ArchiveTests(unittest.TestCase):
    def test_executable_mode_survives_archiving(self):
        directory = tempfile.TemporaryDirectory(prefix=".cli-assets-test-")
        self.addCleanup(directory.cleanup)
        root = Path(directory.name)
        executable = root / "reazonspeech-cli"
        executable.write_bytes(b"#!/bin/sh\n")
        archive = cli_assets.zip_executable(root / "asset.zip", executable)
        with zipfile.ZipFile(archive) as bundle:
            info = bundle.getinfo("reazonspeech-cli")
            self.assertEqual(info.external_attr >> 16, 0o100755)
            self.assertEqual(bundle.read("reazonspeech-cli"), b"#!/bin/sh\n")

    def test_assets_without_evidence_are_rejected(self):
        fixture = test_delivery.DeliveryTests("test_matrix_only_selected_language")
        fixture.setUp()
        self.addCleanup(fixture.doCleanups)
        assets = fixture.root / "build/cli-assets"
        assets.mkdir(parents=True, exist_ok=True)
        (assets / "stray.zip").write_bytes(b"stray")
        with self.assertRaisesRegex(ValueError, "does not hold exactly the release assets"):
            cli_assets.verify_assets(fixture.root, "a" * 40, require_signing=False)

    def test_unsigned_assets_are_rejected_for_release(self):
        fixture = test_delivery.DeliveryTests("test_matrix_only_selected_language")
        fixture.setUp()
        self.addCleanup(fixture.doCleanups)
        root = fixture.root
        assets = root / "build/cli-assets"
        assets.mkdir(parents=True)
        config = cli_assets.load_config(root, initialized=True)
        for name in cli_assets.expected_assets(config):
            (assets / name).write_bytes(b"archive")
            (assets / (name + ".json")).write_text(json.dumps({
                "schema": 1, "commit": "a" * 40, "name": name, "target": "windows-x64",
                "path": "build/cli-assets/" + name, "bytes": 7,
                "sha256": cli_assets.sha256(assets / name),
                "executable": {"name": "example-cli.exe", "bytes": 1, "sha256": "b" * 64,
                               "signed": False, "linkage": {"ok": True}}}))
        with patch.object(cli_assets, "commit", return_value="a" * 40):
            with self.assertRaisesRegex(ValueError, "is not signed"):
                cli_assets.verify_assets(root, "a" * 40, require_signing=True)


if __name__ == "__main__":
    unittest.main()
