# Licensing

DICE's own code is under the GNU General Public License v3.0 only ([LICENSE](LICENSE)). The code it includes from
others keeps its own licence, which the GPL allows:

| What | Where | Licence |
| --- | --- | --- |
| The FM-1 platform: hardware layer, WiFi, build, web installer | `base/` (a git submodule) | MPL-2.0, see `base/LICENSING.md` |
| The HTTPS connection, adapted from fm1-radio's `net/radio_net.c` by way of COSMOS | `probe/net.c` | MPL-2.0 |
| COSMOS PROBE's screens and WiFi pages (by the COSMOS contributors, GPL-3.0-or-later there) | `probe/app.c`, `probe/app.h` | GPL-3.0-only here |
| The stand-in for emcc for the browser build (by the COSMOS contributors, GPL-3.0-or-later there) | `tools/wasm/emcc` | GPL-3.0-only here |
| BearSSL, with fm1-radio's yields to WiFi's tasks in `src/ec/ec_p256_m31.c` and `src/inner.h` | `third_party/bearssl/` | MIT (`LICENSE.txt`) |
| Terminus font | `base/assets/fonts/` | SIL OFL 1.1 |

Read from the JieLi AC79 SDK at build time, not in this tree: JieLi's WiFi libraries and lwIP (Apache-2.0 and BSD),
from <https://gitee.com/Jieli-Tech/fw-AC79_AIoT_SDK>.

## Sounds

DICE PROBE downloads files of [sample-pi](https://github.com/alex-esc/sample-pi) (Sonic Pi's samples, CC0) to time
them; none are in this tree.
