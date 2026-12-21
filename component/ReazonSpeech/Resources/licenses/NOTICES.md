# Third-party notices

`reazonspeech-cli` is a statically linked C++17 executable. This directory
carries the license texts for the code that ends up inside that executable and
for the model the component is designed to run. The MIT license of this
component itself is in `LICENSE`.

| Component | Version / pin | License | Text |
| --- | --- | --- | --- |
| sherpa-onnx | pinned commit in `cli/CMakeLists.txt` | Apache-2.0 | `Apache-2.0.txt` |
| ONNX Runtime | as fetched by sherpa-onnx | MIT | `onnxruntime-MIT.txt` |
| kaldi-decoder, kaldi-hmm-gmm, kaldi-native-fbank, kaldi-native-io, kaldifst, openfst | as fetched by sherpa-onnx | Apache-2.0 | `Apache-2.0.txt` |
| simple-sentencepiece | as fetched by sherpa-onnx | Apache-2.0 | `Apache-2.0.txt` |
| Eigen | as fetched by sherpa-onnx | MPL-2.0 | `eigen-MPL-2.0.txt` |
| kissfft | as fetched by sherpa-onnx | BSD-3-Clause | `kissfft-BSD-3-Clause.txt` |
| utf8proc | as fetched by sherpa-onnx | MIT | `utf8proc-MIT.txt` |
| nlohmann/json | 3.12.0 | MIT | `nlohmann-json-MIT.txt` |
| CLI11 | 2.5.0 | BSD-3-Clause | `cli11-BSD-3-Clause.txt` |
| miniaudio | 0.11.21 | MIT No Attribution | `miniaudio-MIT-0.txt` |
| ReazonSpeech K2 v2 model | `reazon-research/reazonspeech-k2-v2` | Apache-2.0 | `Apache-2.0.txt` |

Notes:

* The model is **not** bundled. It is downloaded on first use by
  `models download` into the user's model cache, after the CLI verifies the
  pinned SHA256 of every file. The entry above records the license of the model
  the component targets.
* Pursuant to its license, Eigen is used unmodified through the
  header-only interfaces sherpa-onnx selects; no MPL-covered file is modified.
* macOS links Apple's `/usr/lib/libcurl.4.dylib` and system frameworks
  (CoreFoundation, CoreAudio, AudioToolbox, AudioUnit, AVFoundation, Foundation)
  from the operating system; they are not redistributed here. Windows uses
  `winhttp` and `winmm` from the operating system.
* Apple's and Microsoft's C/C++ runtimes are supplied by the operating system
  and the static runtime of the selected toolchain; no vendor runtime is
  redistributed apart from what those licenses permit.
