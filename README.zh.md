# Knifty Harmonies

[English](README.md) | 中文

<p>
  <a href="https://github.com/fannshinnmiinndexi-hub/knifty-harmonies/releases/latest"><img alt="版本 1.2.0" src="https://img.shields.io/badge/version-1.2.0-d97757?style=flat-square"></a>
  <img alt="VST3，Windows x64" src="https://img.shields.io/badge/VST3-Windows%20x64-3b82c4?style=flat-square">
  <img alt="可在浏览器中演奏" src="https://img.shields.io/badge/browser-one%20HTML%20file-3a9f6b?style=flat-square">
  <img alt="不含任何录音" src="https://img.shields.io/badge/royalties-none-3a9f6b?style=flat-square">
  <a href="https://claude.com/claude-code"><img alt="用 Claude Code 构建" src="https://img.shields.io/badge/built%20with-Claude%20Code-d97757?style=flat-square"></a>
  <a href="LICENSE"><img alt="MIT 许可" src="https://img.shields.io/badge/license-MIT-7a7870?style=flat-square"></a>
</p>

唱一条旋律，按住的音就会用你自己的声音唱回来。一个和声器兼声码器，浏览器和 Cubase 都能用，共用同一个引擎。姊妹项目：[Knifty Guitar](https://github.com/fannshinnmiinndexi-hub/knifty-guitar) 和 [Knifty Drums](https://github.com/fannshinnmiinndexi-hub/knifty-drums)。

<img alt="页面：钢琴上按住 A、C、E、A，四首伴奏，Harmonies、Vocoder、Both 三种模式，九个预设（选中 First take）和各个推子" src="docs/images/page.png" width="640">

## 试听

点击即可在浏览器中播放。先是一段干声清唱，再是同一段人声加上 **First take** 预设，和弦为 Am、F、C、G，90 BPM，由页面渲染。

| | |
|---|---|
| 人声干声 | [voice-dry.mp3](https://raw.githubusercontent.com/fannshinnmiinndexi-hub/knifty-harmonies/main/docs/audio/voice-dry.mp3) |
| 加上 Knifty Harmonies | [harmonies-first-take.mp3](https://raw.githubusercontent.com/fannshinnmiinndexi-hub/knifty-harmonies/main/docs/audio/harmonies-first-take.mp3) |

人声来自 Mr_Yesterday 的 "Solstice"（[ccmixter.org](https://ccmixter.org/files/Mr_Yesterday/56995)），[CC BY 3.0](https://creativecommons.org/licenses/by/3.0/)，从 2.5 秒处截取。两个文件都把峰值压到 -1 dB，其他没有任何改动。

## 原理

它先找出人声的音高，再一次切出一个声门脉冲（长两个周期的颗粒），然后按每个按住的音的频率重放这些颗粒。颗粒保留了口腔的形状，重放频率决定音高。所以和弦唱出来的是你的元音和辅音，而不是合成器的声音。

- **Harmonies：**把你的声音复制到按住的音上。**Vocoder：**用你的口型塑造合成器的声音。**Both：**两者叠加。
- **预设**一次设定所有参数：First take、Cathedral、Giants and children、Alien swarm、Monster、Robot、Robot choir、Both worlds、Whisper cloud。推子：Harmonies 和 Your own voice（两者的音量）、Formant（口腔大小）、Width、Detune、Reverb、Rough、Scatter、Wobble。**Freeze** 会一直唱最后一个音。

## 在浏览器中

双击 `index.html`。选择 **Microphone**（请戴耳机）或 **Open a recording**，然后按住音：可以用页面上的钢琴、琴键上标的字母（Z 和 X 切换八度）或 MIDI 键盘。**Hold notes** 会保持一个和弦，直到再次点击。四首伴奏会替你弹和弦进行。

## 在 Cubase 中

从[最新版本](https://github.com/fannshinnmiinndexi-hub/knifty-harmonies/releases/latest)下载 `KniftyHarmonies-v1.2.0-win64.zip`。解压后把 `KniftyHarmonies.vst3` 放进 `%LOCALAPPDATA%\Programs\Common\VST3`（不需要管理员权限）或 `C:\Program Files\Common Files\VST3`，再把 `Presets` 里的文件放进 `Documents\VST3 Presets\Knifty\Knifty Harmonies`。然后：

1. 把人声放在一条音频轨上，在这条轨上插入 **Knifty Harmonies**（厂商 Knifty，类别 Pitch Shift）。
2. 新建一条 MIDI 轨，把它的输出设为 Knifty Harmonies。
3. 在 MIDI 轨上弹奏或录入和弦，按住的音就会唱出人声。

想马上听效果，可以用 `examples/`：人声放在音频轨，`harmonies-example.mid` 放在 MIDI 轨。插件的窗口就是这个页面本身，它和页面声音的差异比信号低 110 dB 以上。如何构建插件、它和页面有什么不同：见 [`vst3/README.md`](vst3/README.md)（英文）。

## 文件

- `index.html`：页面和它的引擎 `Harmonizer` 类，都在这一个文件里
- `vst3/`：插件。`source/harmonizer.h` 是把同一个 `Harmonizer` 逐行移植到 C++ 的版本，并与 JS 版逐个采样比对过；`source/page_out.h` 是 Chrome 的混响和压缩环节；`test/` 是检查
- `examples/`：一段人声、一个 MIDI 文件和用法
- `docs/`：上面的图片和音频

## 许可

代码使用 MIT 许可，见 `LICENSE`。插件里不含任何录音：它只是塑造你给它的声音，所以用它做的音乐归你所有，无需支付任何费用。示例人声是 Mr_Yesterday 的 "Solstice"，CC BY 3.0：如果你转发这个文件，或发布用它做的作品，请注明上面的署名。

来自他人的部分：`vst3/source/page_out.h` 里的压缩器和混响归一化移植自 Blink（Chromium），BSD 许可，文件内附有其声明。构建时还用到 Steinberg 的 VST3 SDK（MIT）和微软的 WebView2 SDK（BSD），两者不包含在本仓库中。VST 是 Steinberg Media Technologies GmbH 的注册商标。
