#!/usr/bin/env python3
"""Package, sign and publish the standalone ReazonSpeech CLI release assets.

The component release publishes the 4D component ZIP. The command line tool is
released separately, because developers who only want speech to text in a shell
should not download a component:

    reazon-cli-macos-universal.zip   signed with Developer ID, notarized
    reazon-cli-windows-x64.zip       Authenticode signed by the central signer
    reazon-cli-windows-arm64.zip     Authenticode signed by the central signer

Every asset is produced from the same native build manifests as the component, so
a CLI ZIP and the component can never disagree about their source revision.

Usage:
    python3 scripts/cli_assets.py package-macos --root .
    python3 scripts/cli_assets.py package-windows --root . --target windows-x64
    python3 scripts/cli_assets.py verify --root .
    python3 scripts/cli_assets.py publish --root . --repository OWNER/NAME --sha SHA
"""

import argparse
from contextlib import contextmanager
import json
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import zipfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts"))

from build_provenance import commit, sha256, verify  # noqa: E402
from ci_config import CLI_ASSET_NAMES, load_config  # noqa: E402
import verify_linkage  # noqa: E402


SCHEMA = 1
MACOS_ASSET = "macos-universal"
WINDOWS_TARGETS = ("windows-x64", "windows-arm64")


def assets_directory(root):
    return Path(root).resolve() / "build" / "cli-assets"


def manifest_path(root):
    return assets_directory(root) / "manifest.json"


def evidence_path(root, name):
    return assets_directory(root) / (name + ".json")


def write_evidence(root, name, entry):
    path = evidence_path(root, name)
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(entry, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    return path


def record_asset(root, name, target, archive, executable, extra):
    entry = {
        "schema": SCHEMA,
        "commit": commit(Path(root)),
        "name": name,
        "target": target,
        "path": Path(archive).resolve().relative_to(Path(root).resolve()).as_posix(),
        "bytes": Path(archive).stat().st_size,
        "sha256": sha256(archive),
        "executable": {
            "name": executable.name,
            "bytes": executable.stat().st_size,
            "sha256": sha256(executable),
            **extra,
        },
    }
    write_evidence(root, name, entry)
    return entry


def zip_executable(archive, executable, mode=0o755):
    """Write a ZIP that preserves the executable bit on extraction."""
    archive = Path(archive)
    archive.parent.mkdir(parents=True, exist_ok=True)
    archive.unlink(missing_ok=True)
    info = zipfile.ZipInfo(Path(executable).name, date_time=(1980, 1, 1, 0, 0, 0))
    info.external_attr = (0o100000 | mode) << 16
    info.compress_type = zipfile.ZIP_DEFLATED
    with zipfile.ZipFile(archive, "w") as bundle:
        bundle.writestr(info, Path(executable).read_bytes())
    return archive


def require_tested(root, target, binary):
    """Reject an executable whose manifest does not record native execution."""
    status = verify(Path(root), target, binary)
    if status.get("execution") != "passed":
        raise ValueError("CLI asset requires a natively executed build: " + target)
    return status


def require_regular(path):
    if not Path(path).is_file() or any(item.is_symlink() for item in (Path(path), *Path(path).parents)):
        raise ValueError("required regular file is missing: " + str(path))


def windows_signature(data):
    """Return the Authenticode certificate table size recorded in the PE header."""
    if data[:2] != b"MZ":
        raise ValueError("not a PE image")
    pe_offset = struct.unpack_from("<I", data, 0x3C)[0]
    if data[pe_offset:pe_offset + 4] != b"PE\0\0":
        raise ValueError("not a PE image")
    optional = pe_offset + 24
    magic = struct.unpack_from("<H", data, optional)[0]
    directories = optional + (112 if magic == 0x20B else 96)
    security_offset, security_size = struct.unpack_from("<II", data, directories + 32)
    return security_offset, security_size


def require_authenticode(path):
    data = Path(path).read_bytes()
    offset, size = windows_signature(data)
    if not offset or not size:
        raise ValueError("Windows executable is not Authenticode signed: " + str(path))
    if offset + size > len(data):
        raise ValueError("PE certificate table is outside the file")
    return {"certificateTableBytes": size}


def macos_policy_required(root):
    from sign_release import release_policies
    apple, _ = release_policies(root)
    return apple


@contextmanager
def signing_environment(root, enabled):
    """Yield (commands, identity, keychain, secrets) for Developer ID signing."""
    if not enabled:
        yield None
        return
    from sign_release import (Commands, Keychain, SigningError, certificate_bytes,
                              credentials, private_workspace)
    secrets = credentials(os.environ)
    scratch_parent = Path(root).resolve() / "build"
    scratch_parent.mkdir(parents=True, exist_ok=True)
    with private_workspace(scratch_parent) as scratch:
        commands = Commands(os.environ, secrets)
        keychain = Keychain(commands, scratch, secrets)
        try:
            keychain.prepare(certificate_bytes(secrets))
            yield commands, keychain.identity(), keychain.path, secrets
        finally:
            keychain.cleanup()


def package_macos(root, *, apple_signing=None, notarize=True):
    root = Path(root).resolve()
    config = load_config(root, initialized=True)
    required = macos_policy_required(root) if apple_signing is None else apple_signing
    cli = config["cli"]
    slices = [root / "build" / target / cli for target in ("macos-x64", "macos-arm64")]
    for path in slices:
        require_regular(path)
    require_tested(root, "macos-x64", slices[0])
    require_tested(root, "macos-arm64", slices[1])
    staging = assets_directory(root) / "macos"
    if staging.exists():
        shutil.rmtree(staging)
    staging.mkdir(parents=True)
    binary = staging / cli
    subprocess.run(["lipo", "-create", *(str(path) for path in slices),
                    "-output", str(binary)], check=True, timeout=300)
    for architecture in ("x86_64", "arm64"):
        # One architecture per invocation; lipo rejects a combined argument list.
        subprocess.run(["lipo", str(binary), "-verify_arch", architecture],
                       check=True, timeout=60)
    linkage = verify_linkage.verify(binary, MACOS_ASSET)
    signed = False
    notarized = False
    archive = assets_directory(root) / CLI_ASSET_NAMES[MACOS_ASSET]
    with signing_environment(root, required) as environment:
        if environment is not None:
            from sign_release import notarize as submit_notarization
            from sign_release import sign_file, signature
            commands, identity, keychain, secrets = environment
            sign_file(commands, binary, identity, keychain, cli)
            signature(commands, binary, secrets["NOTARYTOOL_TEAM_ID"].strip(), runtime=True)
            signed = True
        zip_executable(archive, binary)
        if environment is not None and notarize:
            # A ZIP cannot be stapled; acceptance is still required.
            submit_notarization(commands, archive, secrets, staple=False)
            notarized = True
    entry = record_asset(root, CLI_ASSET_NAMES[MACOS_ASSET], MACOS_ASSET, archive, binary,
                         {"architectures": ["x86_64", "arm64"], "signed": signed,
                          "notarized": notarized, "linkage": linkage})
    return entry


def package_windows(root, target):
    if target not in WINDOWS_TARGETS:
        raise ValueError("unsupported Windows CLI target: " + target)
    root = Path(root).resolve()
    config = load_config(root, initialized=True)
    binary = root / "build" / target / (config["cli"] + ".exe")
    require_regular(binary)
    require_tested(root, target, binary)
    linkage = verify_linkage.verify(binary, target)
    signature = require_authenticode(binary)
    archive = assets_directory(root) / CLI_ASSET_NAMES[target]
    zip_executable(archive, binary, mode=0o755)
    return record_asset(root, CLI_ASSET_NAMES[target], target, archive, binary,
                        {"architectures": [linkage["machine"]], "signed": True,
                         "notarized": False, "signature": signature, "linkage": linkage})


def expected_assets(config):
    return sorted([CLI_ASSET_NAMES[MACOS_ASSET],
                   *(CLI_ASSET_NAMES[target] for target in WINDOWS_TARGETS)])


def verify_assets(root, revision, *, require_signing=True):
    """Verify the packaged assets and their per-asset evidence in one directory."""
    root = Path(root).resolve()
    config = load_config(root, initialized=True)
    directory = assets_directory(root)
    if not directory.is_dir() or directory.is_symlink():
        raise ValueError("CLI asset directory is missing")
    present = sorted(path.name for path in directory.iterdir() if path.is_file())
    expected = expected_assets(config)
    if present != sorted([*expected, *(name + ".json" for name in expected)]):
        raise ValueError("CLI asset directory does not hold exactly the release assets")
    entries = []
    for name in expected:
        entry = json.loads(evidence_path(root, name).read_text(encoding="utf-8"))
        if entry.get("schema") != SCHEMA or entry.get("name") != name:
            raise ValueError("CLI asset evidence is invalid: " + name)
        if entry.get("commit") != revision or commit(root) != revision:
            raise ValueError("CLI assets must come from the exact release revision")
        path = root / entry["path"]
        require_regular(path)
        if path.stat().st_size != entry["bytes"] or sha256(path) != entry["sha256"]:
            raise ValueError("CLI asset bytes do not match its evidence: " + name)
        executable = entry.get("executable") or {}
        if not re.fullmatch(r"[0-9a-f]{64}", str(executable.get("sha256", ""))):
            raise ValueError("CLI asset executable digest is missing: " + name)
        if not (executable.get("linkage") or {}).get("ok"):
            raise ValueError("CLI asset linkage was not verified: " + name)
        if require_signing and not executable.get("signed"):
            raise ValueError("CLI asset is not signed: " + name)
        if require_signing and entry.get("target") == MACOS_ASSET and not executable.get("notarized"):
            raise ValueError("macOS CLI asset was not notarized")
        entries.append(entry)
    return entries


def attach(root, repository, revision, tag, *, dry_run=False):
    """Upload the packaged CLI assets to the already accepted component release."""
    root = Path(root).resolve()
    config = load_config(root, initialized=True, repository=repository)
    if tag != config["version"]:
        raise ValueError("CLI assets must be attached to the component release tag")
    entries = verify_assets(root, revision, require_signing=True)
    assets = [root / entry["path"] for entry in entries]
    if dry_run:
        return {"tag": tag, "assets": [path.name for path in assets]}
    existing = subprocess.run(["gh", "release", "view", tag, "--json", "tagName"],
                              capture_output=True, text=True)
    if existing.returncode != 0:
        raise ValueError("component release must exist before CLI assets are attached")
    subprocess.run(["gh", "release", "upload", tag, *(str(path) for path in assets)],
                   check=True, timeout=900)
    return {"tag": tag, "assets": [path.name for path in assets]}


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--root", type=Path, default=ROOT)
    commands = parser.add_subparsers(dest="command", required=True)

    macos = commands.add_parser("package-macos",
                                help="lipo, sign, notarize and zip the universal CLI")
    macos.add_argument("--unsigned", action="store_true",
                       help="explicit unsigned local packaging (never a release input)")
    macos.add_argument("--skip-notarization", action="store_true")

    windows = commands.add_parser("package-windows", help="zip a signed Windows CLI executable")
    windows.add_argument("--target", required=True, choices=WINDOWS_TARGETS)

    verification = commands.add_parser("verify", help="verify the packaged CLI assets")
    verification.add_argument("--sha")
    verification.add_argument("--allow-unsigned", action="store_true")

    publication = commands.add_parser("attach", help="upload CLI assets to the released tag")
    publication.add_argument("--repository", required=True)
    publication.add_argument("--sha", required=True)
    publication.add_argument("--tag", required=True)
    publication.add_argument("--dry-run", action="store_true")
    args = parser.parse_args(argv)
    try:
        if args.command == "package-macos":
            print(json.dumps(package_macos(
                args.root, apple_signing=(False if args.unsigned else None),
                notarize=not args.skip_notarization), indent=2))
        elif args.command == "package-windows":
            print(json.dumps(package_windows(args.root, args.target), indent=2))
        elif args.command == "verify":
            revision = args.sha or os.environ.get("RELEASE_SHA") or commit(Path(args.root).resolve())
            if not re.fullmatch(r"[0-9a-f]{40}", revision):
                raise ValueError("verification requires the exact release revision")
            entries = verify_assets(args.root, revision,
                                    require_signing=not args.allow_unsigned)
            print(json.dumps([entry["name"] for entry in entries], indent=2))
        else:
            if not re.fullmatch(r"[0-9a-f]{40}", args.sha):
                raise ValueError("publication requires the exact release revision")
            print(json.dumps(attach(args.root, args.repository, args.sha, args.tag,
                                    dry_run=args.dry_run), indent=2))
    except (ValueError, OSError, KeyError, subprocess.SubprocessError) as error:
        parser.exit(2, f"CLI asset failure: {error}\n")


if __name__ == "__main__":
    main()
