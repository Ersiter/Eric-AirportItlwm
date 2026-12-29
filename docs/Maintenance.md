# Driver maintenance · 驱动维护

## Platform selection · 平台选型

Choose the row by system version before choosing the adapter. A range ends at the next major version. Sequoia 15.0 and 15.1 have no matching build.

先按系统小版本选包，再核对网卡。每行只适用于标明的大版本。Sequoia 15.0 和 15.1 没有对应包。

| macOS | Darwin | Xcode target | Extra ABI flag · 额外参数 | Vtable check · 虚表校验 |
|---|---|---|---|---|
| 14.0–14.3 | 23.0–3 | AirportItlwm-Sonoma14.0 | — | No phase · 未接入 |
| 14.4+ | 23.4+ | AirportItlwm-Sonoma14.4 | — | 23J631, inherited drift allowed · 允许继承项差异 |
| 15.2–15.3 | 24.2–3 | AirportItlwm-Sequoia | ITL_SEQUOIA_24D_ABI | SKIP · 缺 24D 基线 |
| 15.4+ | 24.4+ | AirportItlwm-Sequoia | — | 24H326 |
| 26.0–26.3 | 25.0–3 | AirportItlwm-Tahoe | ITL_TAHOE_25D2140 | 25E246 + 25D2140 slot changes · 按已知差异还原 |
| 26.4+ | 25.4+ | AirportItlwm-Tahoe | — | 25E246 |
| 27.x | 27.x | AirportItlwm-GoldenGate | — | 26B131 |

[Runtime checks](../AirportItlwm/AirportItlwmV2.cpp) use the Darwin version. The [ABI verifier](../scripts/verify_abi_vtable.py) checks controller, infrastructure and AWDL tables, plus SoftAP on 26 and 27. For early Tahoe, [vtcheck](../scripts/abi/vtcheck.py) adjusts the reference only. Five controller slots precede the interface hooks and two multicast slots are absent. A manual baseline override uses the supplied layout as is. [Golden Gate components](../AirportItlwm/WCL/GoldenGate.md) have separate requirements.

运行时按 Darwin 版本判断。自动校验覆盖控制器、主网络和 AWDL，26 和 27 还要求 SoftAP。旧 Tahoe 仅调整参照表，在接口方法前插入五个控制器槽位，并移除两个组播槽位。手动覆盖基线时直接使用指定布局。Golden Gate 组件另有版本限制。

| Result · 结果 | Meaning · 含义 |
|---|---|
| PASS | Required comparisons matched · 必检项匹配 |
| FAIL | Comparison failed · 比对失败 |
| SKIP | No mapped baseline · 未执行比对 |
| INCOMPLETE | Missing input or required table · 输入或必检表不完整 |

## Hardware paths · 硬件路径

Use the [firmware interface reference](firmware/README.md) to match an image to its command versions, capabilities and resource limits. The [explorer](https://ersiter.github.io/Eric-AirportItlwm/firmware/) links command IDs to driver locations.

先用[固件接口参考](firmware/README.md)核对镜像的命令版本、能力位和资源上限，再从[检索页](https://ersiter.github.io/Eric-AirportItlwm/firmware/)按编号查找驱动中的调用位置。

These are registration conditions. Record the adapter, firmware, system build, loaded commit and observed result separately for hardware acceptance.

下表列出注册条件。实测记录另列网卡、固件、系统 Build、实际加载的提交及操作结果。

| HAL | AWDL | RX block acknowledgement · 接收 BA | SoftAP (26/27) |
|---|---|---|---|
| [IWN](../itlwm/hal_iwn/ItlIwn.cpp) | PAN SKU + PAN/P2P firmware, shared channel 6 · 共享信道 6 | No AWDL callback · 无回调 | No · 不支持 |
| [IWM](../itlwm/hal_iwm/mac80211.cpp) | P2P + DQA | MQ RX | [DQA](../itlwm/hal_iwm/ItlIwm.hpp) |
| [IWX Legacy](../itlwm/hal_iwx/ItlIwxAWDLLegacy.cpp) | AX listener · AX 监听 | iwx_awdl_legacy_ba_enabled | [IWX SAP](../itlwm/hal_iwx/ItlIwxSap.cpp) |
| [IWX MLD](../itlwm/hal_iwx/ItlIwxAWDLMld.cpp) | BSS_STA / IBSS / concurrent GO, ROC | MLD | [IWX SAP](../itlwm/hal_iwx/ItlIwxSap.cpp) |

On macOS 26 and 27, the Skywalk supported-channel query and hotspot startup use the same [channel selector](../include/HAL/ItlSapChannel.hpp). Keep AP permission separate from active scanning. Test with a second device because an idle `ap1` can already appear on the Mac. See [Internet Sharing](Intel-Wi-Fi-7.md#internet-sharing) for channel restrictions and the IWM and IWX beacon formats.

在 macOS 26 和 27 上，Skywalk 查询支持的信道与启动热点共用[选频逻辑](../include/HAL/ItlSapChannel.hpp)。分别判断开热点和主动扫描的许可。Mac 上的 `ap1` 空闲时也可能存在，需用另一台设备检查热点是否可见。信道限制及 IWM、IWX 的信标格式见[互联网共享](Intel-Wi-Fi-7.md#internet-sharing)。

## IWX ownership · IWX 职责

| State · 状态 | Owner and handoff · 所属模块及交接点 |
|---|---|
| Attach and restart · 挂载与重启 | [ItlIwx](../itlwm/hal_iwx/ItlIwx.cpp) coordinates init, stop and recovery · 协调初始化、停止与恢复 |
| Hardware · 硬件 | [Device](../itlwm/hal_iwx/ItlIwxDevice.cpp) selects PCI and radio configuration · 设备匹配 → [Firmware](../itlwm/hal_iwx/ItlIwxFirmware.cpp) loads images and installs callbacks · 加载固件并注册回调 |
| I/O | [Transport](../itlwm/hal_iwx/ItlIwxTransport.cpp) owns DMA rings · 管理 DMA 环。 [Command](../itlwm/hal_iwx/ItlIwxCommand.cpp) submits commands · 提交命令。 [Interrupt](../itlwm/hal_iwx/ItlIwxInterrupt.cpp) dispatches completions · 分发完成通知 |
| STA | [Scan](../itlwm/hal_iwx/ItlIwxScan.cpp) 扫描与中止 → [Association](../itlwm/hal_iwx/ItlIwxAssociation.cpp) 连接、密钥与断开 → [Power](../itlwm/hal_iwx/ItlIwxPower.cpp) 节能与 WoWLAN |
| Data · 数据 | [Tx](../itlwm/hal_iwx/ItlIwxTx.cpp) 队列及回收 · [Rx](../itlwm/hal_iwx/ItlIwxRx.cpp) 收包与重排 · [Rates](../itlwm/hal_iwx/ItlIwxRates.cpp) 速率与反馈 |

[AWDL interface](../AirportItlwm/AirportItlwmAWDLInterface.cpp) owns the five controller work-loop timers. Stopping cancels the timeline. Teardown also detaches and releases event sources, including after partial registration. [IWX AWDL](../itlwm/hal_iwx/ItlIwxAWDL.cpp) routes radio requests. Legacy owns protection ADD/REMOVE and delayed END handling. [Legacy policy](../include/HAL/ItlAWDLLegacyPolicy.hpp) distinguishes the host window from the shorter firmware duration. MLD uses its standing listener and separate ROC. FIX62 retired the extra P2P discovery link after GO transmission stalled.

AWDL 接口管理控制器工作循环上的五个定时器。停止时间线时取消计时，销毁或注册中途失败时再移除并释放事件源。IWX 公共层分发射频请求。Legacy 负责保护会话的增删与迟到的 END，窗口策略区分主机预算和扣除启动延迟后的固件时长。MLD 使用常驻监听与独立 ROC。额外的 P2P 发现链路曾导致 GO 发送停滞，FIX62 已停用。

### AWDL channel selection · AWDL 选频

When the channel and firmware permit both roles on 44 or 149, MLD prefers a virtual station. `-itlawdlibssfirst` reverses that preference. A concurrent GO requires its own authorization. Check `AWDLQueues` for the role actually in use. The [listener rules](Intel-Wi-Fi-7.md#choosing-a-standing-listener) also explain the indoor declaration for channel 44.

在信道 44 或 149 上，若信道和固件允许两种角色，MLD 默认优先使用虚拟站点。添加 `-itlawdlibssfirst` 可改为优先使用 IBSS。并发 GO 另需授权。实际角色以 `AWDLQueues` 为准。信道 44 的室内声明见[监听规则](Intel-Wi-Fi-7.md#choosing-a-standing-listener)。

The interface keeps the [macOS plan and real-time peer registrations](../include/HAL/ItlAWDLNativePlan.hpp) separate from the three-bit social map. The [IWX policy](../include/HAL/ItlAWDLHome.hpp) compares the selected peer’s visits with the native preference. Keep infrastructure slots 6, 7, 14 and 15 out of the vote. Check the physical primary, the listener channel and the shared flag separately. [Channel and PHY transitions](Intel-Wi-Fi-7.md#discovery-data-and-the-station-phy) describes the hardware checks.

上层分别维护 [macOS 计划与实时会话登记](../include/HAL/ItlAWDLNativePlan.hpp) 和三位社交信道图。[IWX 策略](../include/HAL/ItlAWDLHome.hpp) 比较选中对端访问的信道与本机偏好，排除主网保留槽 6、7、14、15。检查时分开读取主网主信道、监听信道和共享状态。硬件门槛见[信道与 PHY 切换](Intel-Wi-Fi-7.md#discovery-data-and-the-station-phy)。

On IWX, channel 6 is reserved for discovery and management. A missing 5 GHz candidate cannot promote it to a data link. IWM also treats independent discovery and auxiliary visits on 6 as management only. Its existing associated home and IWN PAN remain distinct. Check `AWDLGoTxState` for the MLD data queue’s window budget.

IWX 的信道 6 仅用于发现和管理，无可用 5 GHz 候选时等待新计划。IWM 独立发现和辅助访问 6 时也不承载数据。IWM 已关联的同信道模式与 IWN PAN 仍按原硬件条件运行。MLD 队列的剩余时间限制见 `AWDLGoTxState`。

## README and website · README 与网站

Edit [the six translations and shared links](../scripts/site/strings.py) for wording, credits and references. [The generator](../scripts/site/build.py) defines the shared tables and the Markdown and HTML layouts. Run the command below from the repository root and review both READMEs and all six pages together. The `-S` option keeps Chinese line wrapping independent of optional packages installed locally.

文案、致谢和参考链接在[六种语言的词条](../scripts/site/strings.py)中维护。共用表格、Markdown 和 HTML 布局由[生成器](../scripts/site/build.py)维护。在仓库根目录执行以下命令，再一起核对两份 README 和六种语言的网页。使用 `-S` 可避免本机可选依赖改变中文断行。

```sh
python3 -S scripts/site/build.py
git diff --check
```

## Changes across branches · 跨分支维护

Keep shared fixes separate from feature changes. Check whether the same defect exists on main and move the isolated fix first. For source moves, compare target membership and method bodies before changing behavior. Before distributing a build, check the working tree, loaded version and ABI result. A commit label alone cannot identify local edits.

公共修复单独提交。核对主线是否也有该缺陷，优先回迁独立修复。搬迁源码时先核对目标归属与函数体，再单独调整行为。分发前检查工作树、版本和 ABI 结果，现场以实际加载版本为准。仅凭提交标记无法辨别本地未提交的改动。

<a id="compiler-diagnostics"></a>
## Compiler diagnostics · 编译告警

Compare the same platform, configuration and compiler. Check the affected files in an incremental build. Use a fresh output directory when comparing overall counts. Resolve new diagnostics before committing. If a generated file or a required ABI check still warns, record the file, reason and verification result.

在相同平台、配置和编译器下比较。小改动检查受影响文件，比较总数时使用新的构建目录。提交前处理新增告警。生成文件或必要的 ABI 断言仍有告警时，记录位置、原因和验证结果。

| Review · 审查项 | Rule · 处理规则 |
|---|---|
| Width · 位宽 | Trace the input range to the register or protocol field. Convert only at a proven boundary. 核实输入范围和目标字段位宽，禁止批量强制转换。 |
| Ownership · 资源归属 | Check error handling and cleanup before removing a variable. 先查返回值、释放路径与条件编译，禁止批量加 `[[maybe_unused]]` 或用 `(void)` 丢弃错误。 |
| ABI | Preserve wire layouts, virtual slots and offset checks. 保留硬件结构体布局、虚表和偏移检查，不通过修改 SDK 或全局关闭告警来清零。 |
| Verification · 验证 | Prefer the existing build, diff and relevant real samples. 优先复用编译、差异和现场样本。简单修复不写大段测试，必要的临时检查在仓库外完成后清理，不提交脚本或样本。 |

The WCL controller checks the expansion pointers at `0xc0` and `0x118` on Tahoe and Golden Gate. Clang warns about `offsetof` on polymorphic classes. A size check alone would miss a field moving within the object. Xcode generates the KEXT entry point declarations in `AirportItlwm_info.c`.

Tahoe 和 Golden Gate 在 WCL 控制器中检查两个扩展指针的位置。Clang 对多态类的 `offsetof` 报警。只检查总大小会漏掉对象内部的字段移动。另有 Xcode 自动生成的 `AirportItlwm_info.c` 入口声明告警。
