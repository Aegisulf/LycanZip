# Third-party components

## 7-Zip (Igor Pavlov)

- Use: the compression / extraction engine. Used by **dynamic linking** of `7z.dll` (loaded at run time); at build time only its C++ interface headers are referenced (`third_party/7zip`, downloaded by `scripts/fetch-7zip.ps1`, not under version control).
- Pinned source version now: 26.06 (SHA256 is verified in the script). During development `7z.dll` is the locally installed version (25.01 in the tests now); a release ships the `7z.dll` of the same version, together with the 7-Zip license texts.
- License: GNU LGPL, plus the unRAR license restriction - the RAR unpacking code **must not** be used to rebuild the RAR compression algorithm. LycanZip provides RAR extraction only.
- Source: https://www.7-zip.org/ / https://github.com/ip7z/7zip

> Note: before a release, make sure the LGPL and unRAR notices that ship with it are complete (see `DOC/License.txt` and `DOC/unRarLicense.txt` of 7-Zip).

## par2cmdline-turbo (Anime Tosho, based on par2cmdline)

- Use: PAR2 recovery data (create, verify and repair `.par2` files). The official Windows x64 build is shipped as `par2.exe` next to LycanZip and run as a **separate program**; LycanZip neither links nor contains its code.
- Pinned version: 1.5.0 (`scripts/fetch-par2.ps1` downloads it and verifies the SHA256 of the build and of the source archive).
- License: GNU GPL version 2 or later (`licenses/par2cmdline-turbo-COPYING.txt` in every package).
- Source: https://github.com/animetosho/par2cmdline-turbo. The source archive of the shipped version (`par2cmdline-turbo-1.5.0.tar.xz`) is also attached to the GitHub release of each LycanZip version.

## Zstandard (Meta Platforms, Inc. and affiliates)

- Use: reading and writing `.zst`, `.tar.zst` and `.tzst`. The official `libzstd` C sources are compiled into the program (`third_party/zstd`, downloaded by `scripts/fetch-zstd.ps1`, not under version control).
- Pinned version: 1.5.7 (SHA256 is verified in the script).
- License: BSD 3-Clause (used under this one of its two licenses; the other is GPLv2). See `LICENSE` in the Zstandard sources.
- Source: https://github.com/facebook/zstd

## BLAKE3 (Jack O'Connor, Samuel Neves and the BLAKE3 team)

- Use: the BLAKE3 hash values. The official C implementation is compiled into the program (`third_party/blake3`, downloaded by `scripts/fetch-blake3.ps1` from the `blake3` crate on crates.io, whose `c/` folder is the same as the one of the release tag on GitHub; not under version control).
- Pinned version: 1.8.9 (SHA256 is verified in the script).
- License: public domain under CC0 1.0 (used under this one); also available under Apache 2.0 or Apache 2.0 with LLVM exceptions.
- Source: https://github.com/BLAKE3-team/BLAKE3

## Microsoft Visual C++ runtime

The zip packages and the installer contain the Visual C++ runtime DLLs (vcruntime140.dll, msvcp140.dll and related files) from Visual Studio, which Microsoft allows to be shipped with a program (app-local deployment), so that nothing has to be installed first on a clean Windows.
