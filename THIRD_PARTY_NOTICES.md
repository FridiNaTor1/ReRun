# What others have made

- **Kenney Input Prompts** 1.5A (www.kenney.nl), CC0 1.0: the pictures of buttons, keys and pads in `engine/prompts/sheets`. Packed into sheets as in SafeHouse and FSWLauncher: cells of 144 x 144 from
  (16, 16), seven in a row, the picture 112 x 112; `pad-*.png` are single pads from the front. Licence: `licenses/kenney-input-prompts/License.txt`.
- **Cel Damage HD**, the pictures of its trophies in `game/shell/achievements` (TROP000 to TROP015 of NPWR06239_00, unchanged but for their names). They are not free: they belong to the owners of Cel Damage,
  who have given no licence for them and have nothing to do with this project. All of them can be replaced in that folder: a picture is found by its name.
- **Cel Damage for Xbox and for GameCube**, the table `game/pita/gamecube_changes.bin`: where the data of the two versions differ, so that a copy for GameCube plays like the others. A program of ours has worked it
  out from both discs: names, the order of things, the last digits of rounded numbers, the size of a few absent pieces, and the positions of the 25 joints of five drivers that the GameCube version lacks. No picture, no sound,
  no shape and no whole file of the game. What is in it comes from the Xbox version and belongs to the owners of Cel Damage; it is not free and not under this project's licence.

- **Game lettering** in `game/data/fonts` uses subsets of Noto Sans Bold 2.015 and Noto Sans CJK Bold 2.004 (Japanese and Korean) under the SIL Open Font License 1.1. Copyright and licence in `licenses/fonts/Noto-OFL.txt`.
- **Fonts of the launcher** in `launcher/assets/fonts`, unchanged: `loud.ttf` is Luckiest Guy by Astigmatic (Apache 2.0), `plain.ttf` Baloo 2 ExtraBold by Ek Type, `east.ttf` Dela Gothic One by
  artakana, `korean.ttf` Jua by Woowa Brothers (all three SIL Open Font License 1.1). Licences: `licenses/fonts`.
- **SDL** 2 by Sam Lantinga and others (zlib licence, www.libsdl.org), inside the packages. Licence there: `licenses/SDL2.txt`.
- **OpenSSL**'s libcrypto by the OpenSSL Project Authors (Apache 2.0, www.openssl.org), linked into the game for Online games: 3.0 from Ubuntu 22.04 in the Linux package, 3.5.5 with only what is needed (`tools/release/openssl.sh`) in those for Windows, Android and macOS. Licence: `licenses/OpenSSL.txt`.
- **stb_truetype** 1.26 by Sean Barrett in `third_party/stb` (MIT or public domain), with the small changes that Dear ImGui made to it. Licence: `licenses/stb/License.txt`.
- **Zstandard** 1.5.7 by Meta Platforms and others in `third_party/zstd` (BSD licence, www.zstd.net), unchanged: only its decoder in one file, for GameCube discs in .rvz files. Licence: `licenses/zstd/License.txt`.

Cel Damage, its name, its logo (`launcher/assets/logo.png`, in the launcher and on the title page of the game) the 16 pictures of the achievements, which are those of Cel Damage HD, and the numbers in `game/pita/gamecube_changes.bin` belong to their owners, who have nothing to do with this project. They are not free and not under this project's licence.

PlayStation, Xbox, Nintendo Switch and Steam, their names and symbols belong to their owners, who have nothing to do with this project.


## Ogg and Vorbis

The packages include libogg 1.3.5 and libvorbis 1.3.7 for HD audio.
The following conditions apply to both.

```
Copyright (c) 2002, Xiph.org Foundation
Copyright (c) 2002-2020 Xiph.org Foundation

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions
are met:

- Redistributions of source code must retain the above copyright
notice, this list of conditions and the following disclaimer.

- Redistributions in binary form must reproduce the above copyright
notice, this list of conditions and the following disclaimer in the
documentation and/or other materials provided with the distribution.

- Neither the name of the Xiph.org Foundation nor the names of its
contributors may be used to endorse or promote products derived from
this software without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
``AS IS'' AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
A PARTICULAR PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL THE FOUNDATION
OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
(INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
```
