# OpenDesk 从 A16 HEVC 到 MiniRTC 的直出实验

2026-12-24 · CrossDesk `914672819053e10e35967f89292ab66713eff50b` · MiniRTC `8f9e9651f634db18090217db4cd6aa0cd88ff17d`

**可复用客机已经编码好的 HEVC。** 目前验证到 MiniRTC 分包、独立重组和本地解码。未启动真实会话，未测公网、音频、操控、锁屏或显示器呈现。这里的 90 FPS 是测试时间线和设置值，不能当作吞吐量。

建议把 OpenDesk 被控端的媒体和会话部分放在独立 Linux Hub。客机保留经授权的显示帧源、缓冲区租用和 A16 NVENC，Hub 只收压缩帧，控制端使用原生 Windows 客户端，再验证 Android。首轮保持虚拟桌面 2560×1440，单会话，SDR。无需为本实验重新采集桌面，也没有运行 Sunshine 或 Moonlight。

```text
VirtIO 发布完成 → 客机 A16 NVENC → 已认证的内部链路 → OpenDesk Hub
                                                       ↓
控制端 ← MiniRTC 原生媒体传输 ← 整形和重传 ← EncodedFrame
  └── 接收反馈 → Hub 归并关键帧请求和媒体预算 → 客机编码器
```

## 实验结果

输入是已有的合成图样本，共 300 个访问单元，其中 3 个 IDR 各带 VPS、SPS、PPS。样本 SHA-256 为 `683f52cbf801471f45f5c2855b39461695f8dcb5647f1a7f20c615885895ab9a`。样本、RTP 文件、设备信息和认证材料不进入仓库。

| 分包设置 | RTP 包数 | 最大单帧包数 | 去除新增 AUD 后码流一致 | 与输入解码后逐像素一致 |
| --- | ---: | ---: | ---: | ---: |
| 禁用聚合，负载上限 1150 B | 3402 | 551 | 300/300 | 300/300 |
| 启用 AP 和发送时间扩展，负载上限 1100 B | 3520 | 573 | 300/300 | 300/300 |

两组同时改变了负载上限和扩展，无法由包数差推断聚合的独立效果。两次都使用 MiniRTC 原始 `EncodedFrame`、时间戳生成器、分包器工厂和 `RtpPacketToSend`，仅日志依赖换成测试输出。Python 独立重组单 NAL、聚合包和分片，核对序号、帧尾和 RTP 时间戳回绕，再用 OpenCV 比较解码图像。未运行原生接收器、排队、FEC、RTX、SRTP 或 ICE。

**丢帧与恢复。** 在进入分包器之前删除第 2 帧，测试程序丢弃第 3 至 120 帧，等到第 121 帧才恢复，共转发 181 帧。另有 7 组异常输入被拒绝。这里模拟的是完整编码帧缺失，未模拟链路丢包和重传。样本的 IDR 周期为 120 帧，现用编码程序每 180 帧主动请求一次 IDR。不能用该样本推算线上恢复时长。

最大 IDR 为 626,913 B，低于 MiniRTC 每帧 4096 包的限制。若发送严格限于 18 Mbps，仅媒体数据就需要约 279 ms。要在 200 ms 内恢复，严格限速时单帧理论上限只有 450,000 B，且尚未扣除反馈、编码、其余流量、网络和解码耗时。真实峰值需测 Pacer 的瞬时速率和实际 IDR 大小，先测再定预算。

**帧率对照。** 基线与实验各检查 13 个输入，包括旧档位、相邻非法档和 15 FPS 预览。`trial90` 只把两份头文件复制到构建目录并加入 90，`baseline` 和 `hevc_probe` 始终使用原版。两份真实源文件均保持原样。

| 请求 90 FPS | `ValidVideoSettings` | `IsLiveVideoFrameRate` | `NormalizeVideoFrameRate` |
| --- | --- | --- | ---: |
| 上游 | 拒绝 | 拒绝 | 60 |
| 实验 | 接受 | 接受 | 90 |

## 接入点和风险

1. **能力协商先于取帧。** [MiniRtcConnection](../../deps/submodules/minirtc/src/pc/minirtc_connection.cpp) 会检查发送方的本地硬编能力。Hub 无本地编码卡时，应按已注册且健康的外部 HEVC 源报告发送能力，保留接收方解码检查。仅为已经认证并获准观看的会话启动编码。若未协商 HEVC，停止此路径并明确反馈。自有直出模式不静默启动系统录屏或其他编码器。
2. **单独提供编码帧入口。** [桌面采集回调](../../apps/desktop/src/gui/features/devices/session_device_manager.cpp) 和 [MiniRtcSendVideoFrameToPeer](../../deps/submodules/minirtc/src/api/minirtc.h) 使用原始视频帧。[控制端 EncodedVideo](../../libs/controller/src/encoded_video.cpp) 提供 H.264 接收处理。新增按对端、显示流和会话代次绑定的编码帧入口，沿 PeerConnection、MiniRtcConnection、IceTransport 送至 [IceTransportController::OnVideoEncoded](../../deps/submodules/minirtc/src/transport/ice_transport_controller.cpp)。复用现有暂停、代次、引用链失效、准入和拥塞控制。当前探针单独调用分包器，仅供离线验证。
3. **时序与恢复。** 现有输入为两个大端 `uint32` 字段（字节数、帧号），随后是一个 Annex B 访问单元，限制 2 MiB。下一版需要协商源时间戳、显示发布序号、编码完成时间、尺寸和会话代次。用客机单调时间相对首帧的增量映射到 Hub 时钟，避免把 TCP 到达抖动当作采集时间。收到 FIR、重连或整帧断号时合并请求，向客机请求带参数集的 IDR，并在确认有效 IDR 后恢复增量帧。外部路径必须消耗 `FullIntraRequest` 的状态，不能依赖只在原始帧编码时调用的 `ForceIdr()`。
4. **码率联动。** `UpdateVideoBitrateAllocation` 在没有本地 `codec` 时跳过更新。外部源需要订阅扣除保护流量后的媒体预算，把应用结果反馈回控制器，避免将请求值记录成实测值。现有编码端接受 12 至 18 Mbps 的整数档，先验证 18→12→18 及实际字节数，低于下限需明确处理。记录发送队列时间、首帧、最大单帧、恢复时间和独立源帧率。
5. **客户端。** [桌面选择器](../../apps/desktop/src/gui/ui/stream_window.slint) 的列表与 [协议表](../../libs/wire/include/video_frame_rates.h) 按索引对应。不能只插入一边。用单独能力标识协商 90，旧端保留现有选项，避免误将旧版 120 对应到 90。[预览协议](../../libs/wire/include/preview_subscription.h) 中交互模式的 `fps=60` 是模式标识，实际请求在 `frame_rate`。Android 还需同步 `RemoteVideoSettings.java`、`MainActivity.java` 和 `SessionControls.java`。先检测 MediaCodec 的 HEVC 解码和设备刷新率，MiniRTC Android 的 HEVC 分支没有软件回退。

## 下一轮验收

先用合成输入连接本地 Windows 原生客户端，核对协商为 H.265 且没有再编码。记录发出、收到、解码、呈现和独立源帧数，分别做参考帧缺失、主动刷新、暂停恢复及连接切换。通过后再安排独立测试会话接实际客机。内网做基准，公网区分直连、TURN/UDP 和 TURN/TCP，核对真实选路、入站包率、队列 P95/P99 与首个可显示关键帧。跨网不能用 TCP 吞吐替代 UDP 包率验收。最后验证授权、退出后停止编码、键鼠释放、声音同步与 Android 手机和平板。

## 复现

在仓库根目录，使用 CMake、C++17、Python、NumPy 和带 HEVC 解码的 OpenCV。下列命令适用于已配好 Visual Studio 的 Windows 环境。测试输出在临时目录内，用完即清理。输入只使用合成素材。

```powershell
git submodule update --init -- deps/submodules/minirtc
cmake -S experiments/direct-hevc -B build/direct-hevc -A x64
cmake --build build/direct-hevc --config Release --parallel 4
ctest --test-dir build/direct-hevc -C Release -V
python experiments/direct-hevc/verify.py build/direct-hevc/Release/hevc_probe.exe ..\Hub115\protocol\fixture.bin
```
