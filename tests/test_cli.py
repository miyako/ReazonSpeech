"""Contract tests for the reazonspeech-cli protocol surface.

These tests exercise the executable exactly as a host process would: argv in,
stdout/stderr/exit status out. Model-dependent behaviour (real inference) only
runs when REAZONSPEECH_TEST_MODEL points at an installed model directory, so the
suite stays useful on a machine without the ReazonSpeech weights.
"""

import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest
import wave


ROOT = Path(__file__).resolve().parents[1]
CONTRACT = ROOT / "tests" / "cli-contract.json"
EXECUTABLE_NAME = "reazonspeech-cli"
# CMake appends the platform suffix, so the built file is not the target name.
EXECUTABLE_FILE = EXECUTABLE_NAME + (".exe" if os.name == "nt" else "")
# Canonical version envelope; the release bump keeps this literal synchronized.
VERSION_ENVELOPE = '{"protocol":1,"version":"21.0.1"}'


def configured_language():
    config_path = ROOT / "template.json"
    if not config_path.is_file():
        return "cpp"
    return json.loads(config_path.read_text(encoding="utf-8")).get("language", "cpp")


def configured_version():
    config_path = ROOT / "template.json"
    if not config_path.is_file():
        raise RuntimeError("template.json is missing")
    return json.loads(config_path.read_text(encoding="utf-8"))["version"]


def locate_executable():
    override = os.environ.get("REAZONSPEECH_CLI")
    if override:
        path = Path(override)
        if not path.is_file():
            raise RuntimeError("REAZONSPEECH_CLI does not point at a file: " + override)
        return path
    for candidate in (
        ROOT / "cli" / "build" / "bin" / EXECUTABLE_FILE,
        ROOT / "cli" / "build" / "Release" / EXECUTABLE_FILE,
        ROOT / "build" / "local" / EXECUTABLE_FILE,
    ):
        if candidate.is_file():
            return candidate
    return None


class CLITestCase(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        selected = os.environ.get("TEST_CLI_LANGUAGE")
        if selected not in (None, "none", "cpp"):
            raise unittest.SkipTest("TEST_CLI_LANGUAGE selects " + selected)
        if selected == "none":
            raise unittest.SkipTest("CLI toolchains disabled by TEST_CLI_LANGUAGE=none")
        if configured_language() != "cpp":
            raise unittest.SkipTest(
                "template.json configures " + configured_language() + ", not cpp"
            )
        cls.version = configured_version()
        cls.executable = locate_executable()
        cls.scratch = None
        if cls.executable is None:
            if shutil.which("cmake") is None:
                raise unittest.SkipTest("cmake is required to build the CLI")
            cls.scratch = tempfile.TemporaryDirectory(prefix="reazonspeech cli build ")
            cls.addClassCleanup(cls.scratch.cleanup)
            cls.executable = cls._build(Path(cls.scratch.name))

    @classmethod
    def _build(cls, directory):
        build = directory / "build"
        configure = ["cmake", "-S", str(ROOT / "cli"), "-B", str(build),
                     "-DCMAKE_BUILD_TYPE=Release"]
        sherpa = os.environ.get("REAZONSPEECH_SHERPA_ONNX_DIR")
        if sherpa:
            configure.append("-DREAZONSPEECH_SHERPA_ONNX_DIR=" + sherpa)
        for command in (configure, ["cmake", "--build", str(build), "--config", "Release"]):
            result = subprocess.run(command, capture_output=True, timeout=2400)
            if result.returncode:
                raise RuntimeError(
                    "CLI build failed: " + " ".join(command) + "\n"
                    + result.stdout.decode("utf-8", errors="replace")
                    + result.stderr.decode("utf-8", errors="replace")
                )
        # A multi-config generator (Visual Studio) appends the configuration to
        # RUNTIME_OUTPUT_DIRECTORY, so bin/Release/<name> is the usual Windows
        # layout; search the build tree instead of guessing the suffix.
        candidates = (
            build / "bin" / EXECUTABLE_FILE,
            build / "Release" / EXECUTABLE_FILE,
            build / "bin" / "Release" / EXECUTABLE_FILE,
        )
        for candidate in candidates:
            if candidate.is_file():
                return candidate
        for candidate in sorted(build.rglob(EXECUTABLE_FILE)):
            if candidate.is_file():
                return candidate
        raise RuntimeError("the build did not produce " + EXECUTABLE_FILE)

    def run_cli(self, arguments, stdin="", env=None):
        return subprocess.run(
            [os.fspath(self.executable), *arguments],
            input=stdin.encode("utf-8"),
            capture_output=True,
            timeout=120,
            env=None if env is None else {**os.environ, **env},
        )

    def assert_error(self, arguments, exit_code, code, message):
        result = self.run_cli(arguments)
        self.assertEqual(result.returncode, exit_code, result.stderr.decode("utf-8", "replace"))
        self.assertEqual(result.stdout, b"")
        payload = json.loads(result.stderr.decode("utf-8"))
        self.assertEqual(payload["protocol"], 1)
        self.assertIs(payload["ok"], False)
        self.assertEqual(payload["error"]["code"], code)
        self.assertEqual(payload["error"]["message"], message)
        return payload


class ContractTests(CLITestCase):
    def test_contract_vectors(self):
        data = json.loads(CONTRACT.read_text(encoding="utf-8"))
        self.assertEqual(data["schema"], 1)
        self.assertTrue(data["cases"])
        for case in data["cases"]:
            with self.subTest(args=case["args"]):
                result = self.run_cli(case["args"], case.get("stdin", ""))
                self.assertEqual(result.returncode, case["exitCode"], result.stderr)
                for stream in ("stdout", "stderr"):
                    pattern = case.get(stream + "Pattern")
                    actual = result.stdout if stream == "stdout" else result.stderr
                    if pattern is not None:
                        self.assertIsNotNone(
                            re.fullmatch(pattern, actual.decode("utf-8")),
                            stream + " pattern mismatch: " + actual.decode("utf-8", "replace"),
                        )
                        continue
                    expected = case[stream]
                    if isinstance(expected, dict):
                        text = json.dumps(expected, ensure_ascii=False, separators=(",", ":"))
                        expected = (text.replace("$VERSION", self.version) + "\n").encode("utf-8")
                    else:
                        expected = expected.encode("utf-8")
                    self.assertEqual(actual, expected)


class InterfaceTests(CLITestCase):
    def test_version_is_machine_readable(self):
        result = self.run_cli(["--version"])
        self.assertEqual(result.returncode, 0)
        self.assertEqual(result.stderr, b"")
        self.assertEqual(result.stdout.decode("utf-8"), VERSION_ENVELOPE + "\n")
        self.assertEqual(json.loads(result.stdout.decode("utf-8")),
                         {"protocol": 1, "version": self.version})

    def test_help_lists_commands(self):
        result = self.run_cli(["--help"])
        self.assertEqual(result.returncode, 0)
        text = result.stdout.decode("utf-8")
        for command in ("devices", "permission", "backends", "models", "check",
                        "transcribe", "serve", "doctor"):
            self.assertIn(command, text)
        self.assertIn("Usage:", text)

    def test_invalid_arguments(self):
        self.assert_error(["transcribe"], 2, "INVALID_ARGUMENT",
                          "transcribe requires --input FILE.wav")
        self.assert_error(["frobnicate", "x"], 2, "INVALID_ARGUMENT",
                          "unknown command: frobnicate")
        self.assert_error(["transcribe", "--threads", "999", "--input", "a.wav"], 2,
                          "INVALID_ARGUMENT",
                          "option --threads must be between 0 and 256, got 999")
        self.assert_error(["serve", "--source", "tape"], 2, "INVALID_ARGUMENT",
                          "unsupported --source value: tape")
        self.assert_error(["transcribe", "--input", "a.wav", "--timestamps", "words"], 2,
                          "INVALID_CONFIGURATION",
                          "--timestamps words is not supported in protocol version 1")
        self.assert_error(["transcribe", "--input", "a.wav", "--strategy", "native-stream"], 2,
                          "INVALID_ARGUMENT",
                          "native-stream is not supported in protocol version 1")
        self.assert_error(["models"], 2, "INVALID_ARGUMENT",
                          "models requires a subcommand: list, info, validate, download, remove")

    def test_missing_input_file(self):
        payload = self.assert_error(
            ["transcribe", "--input", "tests/fixtures/absent.wav"], 4,
            "AUDIO_READ_FAILED", "input file not found: tests/fixtures/absent.wav",
        )
        self.assertEqual(payload["error"]["details"]["path"], "tests/fixtures/absent.wav")

    def test_japanese_paths(self):
        # Windows opened UTF-8 paths in the system code page, so a Japanese file
        # name, folder or user name was reported as missing.
        with tempfile.TemporaryDirectory(prefix="録音 ") as directory:
            audio = Path(directory) / "会議の音声.wav"
            audio.write_bytes(b"not audio")
            # The input is checked first: reaching the model lookup means the
            # file was found.
            result = self.run_cli(["transcribe", "--input", str(audio),
                                   "--model-id", "no-such-model"])
            payload = json.loads(result.stderr.decode("utf-8"))
            self.assertEqual(payload["error"]["code"], "MODEL_NOT_FOUND")

            model = Path(directory) / "モデル"
            model.mkdir()
            (model / "manifest.json").write_text("{}", encoding="utf-8")
            result = self.run_cli(["models", "info", "--model", str(model)])
            payload = json.loads(result.stderr.decode("utf-8"))
            self.assertEqual(payload["error"]["code"], "MANIFEST_INVALID")

            result = self.run_cli(["models", "list"], env={"REAZONSPEECH_CACHE_DIR": str(model)})
            self.assertEqual(result.returncode, 0, result.stderr.decode("utf-8", "replace"))
            payload = json.loads(result.stdout.decode("utf-8"))
            self.assertEqual(Path(payload["cacheDir"]).name, "モデル")

    def test_backends_reports_sherpa(self):
        result = self.run_cli(["backends"])
        self.assertEqual(result.returncode, 0)
        payload = json.loads(result.stdout.decode("utf-8"))
        self.assertEqual(payload["protocol"], 1)
        self.assertEqual(payload["engine"]["name"], "sherpa-onnx")
        self.assertRegex(payload["engine"]["version"], r"^\d+\.\d+\.\d+$")
        self.assertEqual([backend["name"] for backend in payload["backends"]], ["cpu"])

    def test_doctor_reports_environment(self):
        result = self.run_cli(["doctor"])
        self.assertEqual(result.returncode, 0)
        payload = json.loads(result.stdout.decode("utf-8"))
        self.assertEqual(payload["cliVersion"], self.version)
        self.assertIn(payload["platform"], ("macos", "windows", "linux"))
        self.assertIn(payload["architecture"], ("arm64", "x64"))
        self.assertIn("microphone", payload)
        self.assertIsInstance(payload["models"], list)

    def test_devices_reports_valid_json(self):
        result = self.run_cli(["devices"])
        self.assertIn(result.returncode, (0, 4))
        payload = json.loads(result.stdout.decode("utf-8"))
        self.assertEqual(payload["protocol"], 1)
        self.assertIsInstance(payload["devices"], list)
        for device in payload["devices"]:
            self.assertIsInstance(device["index"], int)
            self.assertIsInstance(device["name"], str)

    def test_models_list_is_registry_backed(self):
        result = self.run_cli(["models", "list"])
        self.assertEqual(result.returncode, 0)
        payload = json.loads(result.stdout.decode("utf-8"))
        ids = [model["id"] for model in payload["models"]]
        self.assertIn("reazonspeech-k2-v2-ja", ids)
        self.assertIn("silero-vad", [asset["id"] for asset in payload["assets"]])

    def test_models_info_requires_a_model(self):
        self.assert_error(["models", "info"], 2, "INVALID_ARGUMENT",
                          "exactly one of --model or --model-id is required")

    def test_models_info_unknown_id(self):
        self.assert_error(["models", "info", "--model-id", "no-such-model"], 3,
                          "MODEL_NOT_FOUND", "model is not installed: no-such-model")

    def test_serve_rejects_missing_file_input(self):
        result = self.run_cli(["serve", "--source", "file", "--input",
                               "tests/fixtures/absent.wav"], stdin="")
        self.assertEqual(result.returncode, 4)
        payload = json.loads(result.stderr.decode("utf-8"))
        self.assertEqual(payload["error"]["code"], "AUDIO_READ_FAILED")

    @unittest.skipUnless(os.name == "posix", "raw byte arguments require POSIX")
    def test_malformed_utf8_arguments(self):
        for value in (b"\x80", b"\xc0\xaf", b"\xed\xa0\x80", b"\xf5\x80\x80\x80"):
            with self.subTest(value=value):
                result = subprocess.run(
                    [os.fspath(self.executable), b"transcribe", b"--input", value],
                    capture_output=True,
                    timeout=60,
                )
                self.assertEqual(result.returncode, 2)
                payload = json.loads(result.stderr.decode("utf-8"))
                self.assertEqual(payload["error"]["code"], "INVALID_ARGUMENT")
                self.assertIn("UTF-8", payload["error"]["message"])


class ModelTests(CLITestCase):
    """Real inference checks; enabled by REAZONSPEECH_TEST_MODEL and -WAV."""

    @classmethod
    def setUpClass(cls):
        super().setUpClass()
        value = os.environ.get("REAZONSPEECH_TEST_MODEL")
        if not value:
            raise unittest.SkipTest("REAZONSPEECH_TEST_MODEL is not set")
        cls.model = Path(value)
        if not (cls.model / "manifest.json").is_file():
            raise unittest.SkipTest("REAZONSPEECH_TEST_MODEL has no manifest.json")
        wav = os.environ.get("REAZONSPEECH_TEST_WAV")
        if not wav:
            raise unittest.SkipTest("REAZONSPEECH_TEST_WAV is not set")
        cls.wav = Path(wav)
        if not cls.wav.is_file():
            raise unittest.SkipTest("REAZONSPEECH_TEST_WAV does not exist")

    def test_transcribe_text(self):
        result = self.run_cli(["transcribe", "--model", str(self.model),
                               "--input", str(self.wav), "--format", "text"])
        self.assertEqual(result.returncode, 0, result.stderr.decode("utf-8", "replace"))
        self.assertTrue(result.stdout.decode("utf-8").strip())

    def test_transcribe_json_document(self):
        result = self.run_cli(["transcribe", "--model", str(self.model),
                               "--input", str(self.wav), "--format", "json"])
        self.assertEqual(result.returncode, 0, result.stderr.decode("utf-8", "replace"))
        document = json.loads(result.stdout.decode("utf-8"))
        self.assertEqual(document["schema_version"], 1)
        self.assertEqual(document["model"]["id"], "reazonspeech-k2-v2-ja")
        self.assertIn("text", document["transcription"])
        self.assertGreater(document["audio"]["duration_ms"], 0)
        self.assertGreaterEqual(document["statistics"]["rtf"], 0)

    def test_transcribe_keeps_every_sentence(self):
        # The model returns a single utterance per decode: without splitting, only
        # the first copy of a repeated recording survives, and still exits 0.
        single = self.run_cli(["transcribe", "--model", str(self.model),
                               "--input", str(self.wav), "--format", "text"])
        ending = single.stdout.decode("utf-8").strip()[-5:]
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "repeated.wav"
            with wave.open(str(self.wav)) as source, wave.open(str(path), "wb") as target:
                target.setparams(source.getparams())
                target.writeframes(source.readframes(source.getnframes()) * 3)
            result = self.run_cli(["transcribe", "--model", str(self.model),
                                   "--input", str(path), "--format", "json"])
        self.assertEqual(result.returncode, 0, result.stderr.decode("utf-8", "replace"))
        document = json.loads(result.stdout.decode("utf-8"))
        self.assertEqual(document["transcription"]["text"].count(ending), 3)
        self.assertGreaterEqual(len(document["segments"]), 3)
        self.assertLessEqual(document["segments"][-1]["end_ms"],
                             document["audio"]["duration_ms"])

    def test_serve_emits_protocol_events(self):
        result = self.run_cli(["serve", "--model", str(self.model), "--source", "file",
                               "--input", str(self.wav)], stdin="")
        self.assertEqual(result.returncode, 0, result.stderr.decode("utf-8", "replace"))
        events = [json.loads(line) for line in result.stdout.decode("utf-8").splitlines() if line]
        kinds = [event["kind"] for event in events]
        self.assertEqual(kinds[0], "ready")
        self.assertIn("final", kinds)
        self.assertEqual(kinds[-1], "stopped")
        self.assertEqual(events[-1]["reason"], "eof")
        for index, event in enumerate(events, start=1):
            self.assertEqual(event["protocol"], 1)
            self.assertEqual(event["seq"], index)
            self.assertEqual(event["session"], events[0]["session"])
        self.assertTrue(any(event["text"].strip() for event in events if event["kind"] == "final"))

    def test_check_verifies_model(self):
        result = self.run_cli(["check", "--model", str(self.model)])
        self.assertEqual(result.returncode, 0, result.stderr.decode("utf-8", "replace"))
        payload = json.loads(result.stdout.decode("utf-8"))
        self.assertIs(payload["ok"], True)
        verified = [check for check in payload["checks"] if check["name"] in ("files", "engine")]
        self.assertEqual([check["status"] for check in verified], ["passed", "passed"])


if __name__ == "__main__":
    unittest.main()
