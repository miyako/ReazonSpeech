#!/usr/bin/env python3
"""Verify that a released CLI executable only depends on OS-provided runtime.

The ReazonSpeech CLI statically links sherpa-onnx, ONNX Runtime, the C++
runtime on Windows (/MT) and every other third-party dependency. What may
remain are libraries the operating system itself provides: /usr/lib and
/System/Library on macOS, and the Windows system DLLs (kernel32, winhttp, ...).

Anything else - a bundled dylib, MSVCP140.dll, VCRUNTIME140.dll,
onnxruntime.dll, sherpa-onnx-c-api.dll, zlib1.dll - means the executable would
need files shipped beside it and must fail the release.

Usage:
    python3 scripts/verify_linkage.py --target macos-arm64
    python3 scripts/verify_linkage.py --binary path/to/executable --json
"""

import argparse
import json
from pathlib import Path
import struct
import subprocess
import sys


ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts"))

MACOS_SYSTEM_PREFIXES = (
    "/usr/lib/",
    "/System/Library/",
    "/System/iOSSupport/usr/lib/",
)
# /System/Library/Frameworks is checked against an explicit allowlist instead.
# Frameworks the CLI links deliberately; 4D hosts on the same OS ship them too.
MACOS_ALLOWED_FRAMEWORKS = {
    "CoreFoundation.framework",
    "CoreAudio.framework",
    "AudioToolbox.framework",
    "AudioUnit.framework",
    "AVFoundation.framework",
    "Foundation.framework",
    "CoreServices.framework",
    "IOKit.framework",
    "Security.framework",
    "SystemConfiguration.framework",
}

WINDOWS_SYSTEM_DLLS = {
    "advapi32.dll",
    "bcrypt.dll",
    "combase.dll",
    "crypt32.dll",
    "dbghelp.dll",
    "gdi32.dll",
    "iphlpapi.dll",
    "kernel32.dll",
    "mf.dll",
    "mfplat.dll",
    "mfreadwrite.dll",
    "mfuuid.dll",
    "mpr.dll",
    "msvcrt.dll",
    "ntdll.dll",
    "ole32.dll",
    "oleaut32.dll",
    "powrprof.dll",
    "propsys.dll",
    "rpcrt4.dll",
    "secur32.dll",
    "setupapi.dll",
    "shell32.dll",
    "shlwapi.dll",
    "user32.dll",
    "userenv.dll",
    "uuid.dll",
    "winhttp.dll",
    "winmm.dll",
    "winspool.drv",
    "ws2_32.dll",
    # DXGI: pulled in by the Windows graphics stack the loader resolves.
    "dxgi.dll",
}

# API sets are OS-provided contracts resolved by the loader, not files to ship.
# No redistributable name (msvcp/vcruntime/ucrtbase) matches this prefix.
WINDOWS_API_SET_PREFIX = "api-ms-win-"

# Even a "system-looking" name must not smuggle a redistributable dependency.
FORBIDDEN_FRAGMENTS = (
    "msvcp",
    "vcruntime",
    "vcruntime140",
    "ucrtbase",
    "concrt",
    "onnxruntime",
    "sherpa",
    "libcurl",
    "libcrypto",
    "libssl",
    "zlib",
    "espeak",
    "piper",
    "libc++",
)


def failure(message):
    raise ValueError(message)


def configure_name(target):
    return "verify_linkage_" + target


def parse_otool(listing):
    """Return the dylib paths in `otool -L` output.

    A universal binary repeats the file name as an `<path> (architecture
    <arch>):` header before each slice's dependencies, and the header of the
    second slice is a path-shaped line. Treating it as a dependency made an
    assembled universal CLI look like it linked a non-system library.
    """
    dependencies = []
    for line in listing.splitlines():
        line = line.strip()
        if not line or line.endswith(":") and "(architecture " in line:
            continue
        path = line.split(" (compatibility")[0].strip()
        if path.endswith(":"):
            continue
        if path:
            dependencies.append(path)
    return sorted(set(dependencies))


def macos_dependencies(binary):
    result = subprocess.run(["otool", "-L", str(binary)], capture_output=True, text=True)
    if result.returncode != 0:
        failure("otool -L failed: " + result.stderr.strip())
    return parse_otool(result.stdout)


def macos_allowed(path):
    if path.startswith("/System/Library/Frameworks/"):
        # Frameworks must be declared: an unexpected one still means the release
        # depends on more than this list intends.
        return any(part in MACOS_ALLOWED_FRAMEWORKS for part in path.split("/"))
    return path.startswith(MACOS_SYSTEM_PREFIXES)


def windows_imports(binary):
    """Read the PE import directory and return the referenced DLL names."""
    data = Path(binary).read_bytes()
    if data[:2] != b"MZ":
        failure("not a PE image: missing MZ header")
    pe_offset = struct.unpack_from("<I", data, 0x3C)[0]
    if data[pe_offset:pe_offset + 4] != b"PE\0\0":
        failure("not a PE image: missing PE signature")
    coff = pe_offset + 4
    machine, section_count = struct.unpack_from("<HH", data, coff)
    optional_size = struct.unpack_from("<H", data, coff + 16)[0]
    optional = coff + 20
    magic = struct.unpack_from("<H", data, optional)[0]
    if magic == 0x20B:
        directories = optional + 112
    elif magic == 0x10B:
        directories = optional + 96
    else:
        failure(f"unsupported PE optional header magic: {magic:#x}")
    import_rva, import_size = struct.unpack_from("<II", data, directories + 8)
    deliveries = []
    if import_rva:
        deliveries.append(import_rva)
    section_table = optional + optional_size
    sections = []
    for index in range(section_count):
        offset = section_table + index * 40
        virtual_size, virtual_address, raw_size, raw_offset = struct.unpack_from(
            "<IIII", data, offset + 8)
        sections.append((virtual_address, max(virtual_size, raw_size), raw_offset))

    def translate(rva):
        for virtual_address, size, raw_offset in sections:
            if virtual_address <= rva < virtual_address + size:
                return raw_offset + (rva - virtual_address)
        failure(f"RVA {rva:#x} is outside every section")

    names = []
    for table in deliveries:
        offset = translate(table)
        while True:
            entry = data[offset:offset + 20]
            if len(entry) < 20 or entry == b"\0" * 20:
                break
            name_rva = struct.unpack_from("<I", entry, 12)[0]
            if name_rva:
                name_offset = translate(name_rva)
                end = data.index(b"\0", name_offset)
                names.append(data[name_offset:end].decode("ascii", "replace"))
            offset += 20
    return sorted({name for name in names}), machine


def verify(binary, target=None):
    binary = Path(binary).resolve()
    if not binary.is_file():
        failure("missing executable: " + str(binary))
    name = binary.name.lower()
    is_windows = name.endswith(".exe")
    report = {"binary": str(binary), "bytes": binary.stat().st_size}
    if target:
        report["target"] = target
    if is_windows:
        dependencies, machine = windows_imports(binary)
        report["platform"] = "windows"
        report["machine"] = {0x8664: "x64", 0xAA64: "arm64"}.get(machine, hex(machine))
        if target and target.startswith("windows-") and report["machine"] != target.split("-")[1]:
            failure(f"PE machine {report['machine']} does not match target {target}")
        offenders = []
        for dependency in dependencies:
            lowered = dependency.lower()
            if any(fragment in lowered for fragment in FORBIDDEN_FRAGMENTS):
                offenders.append(dependency)
            elif lowered not in WINDOWS_SYSTEM_DLLS and not lowered.startswith(WINDOWS_API_SET_PREFIX):
                offenders.append(dependency)
        report["dependencies"] = dependencies
        report["unexpected"] = offenders
        report["ok"] = not offenders
        if offenders:
            failure("non-system Windows dependencies: " + ", ".join(offenders))
        return report
    dependencies = macos_dependencies(binary)
    offenders = [path for path in dependencies if not macos_allowed(path)]
    report["platform"] = "macos"
    report["dependencies"] = dependencies
    report["unexpected"] = offenders
    report["ok"] = not offenders
    if offenders:
        failure("non-system macOS dependencies: " + ", ".join(offenders))
    return report


def default_binary(target, cli):
    suffix = ".exe" if target.startswith("windows-") else ""
    return ROOT / "build" / target / (cli + suffix)


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--target", choices=["macos-x64", "macos-arm64", "macos-universal",
                                             "windows-x64", "windows-arm64"])
    parser.add_argument("--binary", type=Path)
    parser.add_argument("--cli", default=None)
    parser.add_argument("--json", action="store_true", help="emit the report as JSON")
    args = parser.parse_args()
    try:
        binary = args.binary
        if binary is None:
            if not args.target:
                failure("--target or --binary is required")
            cli = args.cli
            if cli is None:
                from ci_config import load_config
                cli = load_config(ROOT, initialized=True)["cli"]
            binary = default_binary(args.target, cli)
        report = verify(binary, args.target)
    except (ValueError, OSError) as error:
        print(json.dumps({"ok": False, "error": str(error)}, ensure_ascii=False))
        parser.exit(1, f"linkage verification failed: {error}\n")
    print(json.dumps(report, indent=2, ensure_ascii=False))
    if not args.json and not report["ok"]:
        parser.exit(1, "linkage verification failed\n")


if __name__ == "__main__":
    main()
