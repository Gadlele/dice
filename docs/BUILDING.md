# Building

The JieLi toolchain runs on Linux x86-64. On a Mac, fm1-base's build runs its tools in Docker (`base/README.md`).

## Once

```
git clone --recursive https://github.com/Gadlele/dice.git
cd dice
base/tools/get_toolchain.sh                      # JieLi's Linux toolchain, into ~/.jieli/toolchain
git clone --depth 1 --filter=blob:none --sparse --branch AC79NN_SDK_V1.2.1_2023-12-13 \
    https://gitee.com/Jieli-Tech/fw-AC79_AIoT_SDK.git ~/fw-AC79_AIoT_SDK
cd ~/fw-AC79_AIoT_SDK && git sparse-checkout set --no-cone include_lib apps/common/include apps/common/config \
    apps/common/ble/include apps/demo/demo_ble/include cpu/wl82/liba cpu/wl82/tools lib/net/lwip_2_1_3
pip3 install pillow mido python-rtmidi
```

The toolchain's download goes through pkgman.jieliapp.com and jl-update.oss-cn-shenzhen.aliyuncs.com, the SDK
through gitee.com.

## Build

```
./build.sh dice                      # dice/build/dice.fwsc, identity FM-1_7300
./build.sh probe                     # "probe/build/dice probe.fwsc", identity FM-1_7400
./build.sh dice --host               # the host simulator: dice/build/host/dice_host SCRIPT OUTDIR; its sounds from
                                     # a folder of sample-pi's drums/one-shots (DICE_SAMPLES, default samples/)
./build.sh probe --host              # the host simulator: "probe/build/host/dice probe_host" SCRIPT OUTDIR
```

## In the browser

The firmware itself on a simulated FM-1, compiled to WebAssembly (fm1-base's emulator). `tools/wasm/emcc` stands in
for Emscripten with the system's clang and wasi-libc (Ubuntu: `apt install clang lld wasi-libc
libclang-rt-18-dev-wasm32`):

```
PATH=$PWD/tools/wasm:$PATH ./build.sh dice --web      # dice/build/emu/: index.html, app.wasm, worklet.js
PATH=$PWD/tools/wasm:$PATH ./build.sh probe --web     # probe/build/emu/
```

There WiFi joins a made-up network. DICE's downloads go through the page (`dice/web/emu/app.js`, with
`app_worklet.js` passing the bytes in): from GitHub as on the FM-1, and the same conv.c makes the sounds. A page that
cannot reach GitHub (a sandboxed one) takes the files from a copy beside it, made by

```
tools/emu_copy.py PATH/TO/sample-pi/drums/one-shots dice/build/emu    # dice/build/emu/copy/: the FLACs in JSON
```

and the screen says "a copy: no GitHub here". DICE PROBE plays a run out with made-up numbers, which its screen says.

## Tests

```
cc -O1 -o conv_test tests/conv_test.c && ./conv_test -n 17640 PATH/TO/sample-pi/drums/one-shots/*/*.flac
```

conv.c on every file, fed in pieces as the network would: a sound, its length, its peak.

## Install

```
python3 base/tools/fm1_install.py dice/build/dice.fwsc
```

Then install your usual firmware again the usual way.

## A release and its site

```
./build.sh dice --release 0.1                         # dice/build/dice-0.1.fwsc, identity FM-1_73000100
./build.sh probe --release 0.1                        # "probe/build/dice probe-0.1.fwsc", FM-1_74000100
PATH=$PWD/tools/wasm:$PATH ./build.sh dice --web      # the emulator, for try/
tools/make_pages.py dice/build/dice-0.1.fwsc "probe/build/dice probe-0.1.fwsc" 0.1 \
    PATH/TO/sample-pi/drums/one-shots OUT              # the site: push OUT as the gh-pages branch
```

GitHub Pages serves the gh-pages branch once the repository is public and Settings › Pages › Build and deployment
says "Deploy from a branch", gh-pages, / (root): https://gadlele.github.io/dice/ (install/, probe/install/, try/).
