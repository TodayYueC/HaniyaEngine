# 声音（M4-E）

可选包 `@haniya/audio-streaming`：长音乐边播边解码、3D 声音、房间混响与总线效果。用法见包内 `README.md`（英文，`haniya describe packages` 给出路径）。游戏没有导入它时，发行版不带它；`ctx.playSound` 仍由引擎自带，两者共用总线。

## 音轨

- `audio.track(路径)` 等于 `gen.track(asset.data(路径, { input: true }))`：构建时完整解码一遍，算出长度、响度（BS.1770）、峰值与 MP3 的跳转表，游戏只带压缩后的文件。文件损坏在构建时报错。
- 支持 WAV、Ogg Vorbis、Opus、MP3、FLAC，任意长度，可从任意位置开始。流式播放与整段解码的波形一致（误差不超过一个 16 位刻度；MP3 与 Opus 从中间开始时差异略大，听不出来）。
- 循环区间来自 `loop` 设置，或文件自带的标记：WAV 的 `smpl`，Ogg 注释中的 `LOOPSTART` 与 `LOOPLENGTH` 或 `LOOPEND`。`ctx.playSound` 与 `asset.sound` 同样遵守文件里的标记。

## 时间

- 游戏线程按固定步记录每个声音播放到哪里，是唯一的依据：`audio.time`、`Ended` 与存档都取自它，因此各电脑、回放与联机结果一致。声音线程只跟随，差距超过 50 毫秒时用千分之二的变速追上。
- 同一步开始的声音逐样本对齐；`wait` 与 `after` 精确到一个样本，与步长无关。
- 没有声卡、声卡中途拔出时游戏照常进行；引擎每 2 秒重新寻找一次输出。

## 空间

- 距离：`natural` 为反比，在 `far` 之前平滑归零；另有 `linear` 与 `none`。空气与遮挡用低通表现。
- 方向：音箱用等功率声像；耳机模式加上两耳时间差（Woodworth 公式）与头部遮挡，不使用录制的 HRTF 数据，因此分不清正上方与正下方。
- 多普勒由位置变化得出；超过声速的移动视为瞬移，不产生变调。
- 同时发声数量可设（`voices`，默认 64），最响的优先，其余只计时。

## 总线与效果

处理顺序：声音 → 各总线的效果 → 引擎的总线音量 → `master` 的效果 → 主限幅器。换一组效果时用 30 毫秒交叉淡化；同样的一组只平滑改变数值。

## 为此补的通用接口

- 扩展 ABI 7：`register_mixer`（扩展参与混音）、`ctx->sound` 与 `ctx->hold`（读取声音并在其他线程继续持有），见 [Extensions.md](Extensions.md)。
- `asset.data` 读任意文件，`ctx.readText` 读文字；`asset.*(路径, { input: true })` 表示文件只是原料，发行版与内存中都没有它，见 [Import.md](Import.md)。
- 引擎导入 Opus；声卡断开后自动重连。

## 验证

`V2Audio`（测量录下的波形）、`Opus`、`Mixer`、`AudioOutput`、`SoundFormats`。其中包含用 `player` 以真实时间播放 200 个声源加长音乐，核对没有断流。

**未测**：真实声卡上的拔插（测试用 SDL 的虚拟设备模拟）；人耳对耳机定位的主观评价。**没有做**：多于两个扬声器的环绕输出，登记在 [D-009](../Decisions/D-009-CapabilityFirst.md)。
